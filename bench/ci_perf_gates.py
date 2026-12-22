#!/usr/bin/env python3
"""Performance gates for CI: scaling, parser overhead and memory of a release build.

CI runners differ in speed, so no gate compares absolute times. Two gates compare
two medians measured alternately in the same process; the third reads the peak
memory of one process. All of them run offline, without any model:

  dedupe-scaling  text_dedupe_clusters over identifier columns only (strict mode,
                  retrieval := 'exact') on N and 2N rows. The number of candidate pairs
                  per row is constant, so the time should double; quadratic work
                  quadruples it.
  peg-overhead    204 EXPLAIN statements of standard SQL in one session, with the
                  default grammar and with active_grammar_extensions = ['tabular']
                  (DuckDB 2.0+; skipped on 1.5 unless --require-peg is given).
  peak-rss        text_dedupe_clusters on 8,000 wide rows, then text_match_records on
                  wide pairs, under memory_limit = '256MB'. The peak resident memory of
                  the process shows memory that DuckDB's buffer manager does not account
                  for.

Usage:
    python3 bench/ci_perf_gates.py [--duckdb-bin PATH] [--ext-path PATH] [--out PATH]
    python3 bench/ci_perf_gates.py --self-test

The limits come from the expected complexity and from local measurements (strict
dedupe of 20,000 rows: 366 MB). They are not calibrated on GitHub's runners: check
the --out numbers of the first runs before tightening them.

Needs a DuckDB CLI and the loadable extension (default: build/release). Linux and
macOS only (os.wait4). Exit codes: 0 all gates passed or skipped, 1 a gate failed,
2 a binary is missing.
"""
from __future__ import annotations

import argparse
import json
import os
import re
import statistics
import subprocess
import sys
import tempfile
import time
from dataclasses import asdict, dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MIB = 1024 * 1024
# Medians below this are measured as if they took this long: a ratio of two very
# short times is noise.
RATIO_FLOOR_SECONDS = 0.05
THREADS = 2
MEMORY_LIMIT = "256MB"
TIMESTAMP_RE = re.compile(r"^TS:([^:\s]+):(\d+)$", re.MULTILINE)
VALUE_RE = re.compile(r"^VALUE:([^:\s]+):(.*)$", re.MULTILINE)


class GateError(Exception):
    """The workload of a gate did not run or returned a wrong result."""


@dataclass
class Child:
    returncode: int
    stdout: str
    stderr: str
    peak_rss_bytes: int
    timed_out: bool


@dataclass
class GateResult:
    name: str
    status: str  # PASS, FAIL or SKIP
    message: str
    metrics: dict = field(default_factory=dict)


# ── Measuring ────────────────────────────────────────────────────────────────


def maxrss_to_bytes(value: int, platform: str = sys.platform) -> int:
    """ru_maxrss is in bytes on macOS and in KiB on Linux."""
    return value if platform == "darwin" else value * 1024


def run_child(command: list[str], stdin_text: str, workdir: Path, timeout: float) -> Child:
    """Run one process; os.wait4 returns the peak RSS of exactly this process."""
    env = dict(os.environ, HOME=str(workdir), DATAZOO_DISABLE_TELEMETRY="1")
    env.pop("AI_AGENT", None)  # DuckDB 2.0 agent mode changes the CLI output
    stdin_path, stdout_path, stderr_path = (workdir / name for name in ("stdin.sql", "stdout", "stderr"))
    stdin_path.write_text(stdin_text, encoding="utf-8")
    with stdin_path.open("rb") as stdin, stdout_path.open("wb") as stdout, stderr_path.open("wb") as stderr:
        process = subprocess.Popen(command, stdin=stdin, stdout=stdout, stderr=stderr, cwd=workdir, env=env)
        deadline = time.monotonic() + timeout
        timed_out = False
        while True:
            pid, status, usage = os.wait4(process.pid, os.WNOHANG)
            if pid:
                break
            if not timed_out and time.monotonic() > deadline:
                timed_out = True
                process.kill()
            time.sleep(0.02)
    process.returncode = os.waitstatus_to_exitcode(status)  # already reaped above
    return Child(
        process.returncode,
        stdout_path.read_text(encoding="utf-8", errors="replace"),
        stderr_path.read_text(encoding="utf-8", errors="replace"),
        maxrss_to_bytes(usage.ru_maxrss),
        timed_out,
    )


def durations(stdout: str) -> dict[str, list[float]]:
    """Seconds between each pair of TS lines with the same label."""
    result: dict[str, list[float]] = {}
    open_marks: dict[str, int] = {}
    for label, micros in TIMESTAMP_RE.findall(stdout):
        if label in open_marks:
            result.setdefault(label, []).append((int(micros) - open_marks.pop(label)) / 1e6)
        else:
            open_marks[label] = int(micros)
    if open_marks:
        raise GateError(f"unfinished measurement: {sorted(open_marks)}")
    return result


def values(stdout: str) -> dict[str, str]:
    return dict(VALUE_RE.findall(stdout))


def ratio(baseline: list[float], measured: list[float], floor: float = RATIO_FLOOR_SECONDS) -> float:
    """median(measured) / median(baseline), with short baselines raised to *floor*."""
    return statistics.median(measured) / max(statistics.median(baseline), floor)


# ── SQL (one statement per line, so the CLI parses each after the one before) ─


def mark(label: str) -> str:
    # now() is the start of the statement's own transaction
    return f"SELECT 'TS:{label}:' || epoch_us(now())::VARCHAR;"


def timed(label: str, statements: list[str]) -> list[str]:
    return [mark(label), *statements, mark(label)]


def sql_list(names: list[str]) -> str:
    return "[" + ", ".join(f"'{name}'" for name in names) + "]"


def identifier_kinds(names: list[str]) -> str:
    return "MAP {" + ", ".join(f"'{name}': 'identifier'" for name in names) + "}"


def dedupe_scaling_sql(rows: int, runs: int) -> list[str]:
    """Accounts in groups of 10 per code, two rows per reference, 8 blocks.

    Every identifier group has a constant size, so candidate pairs grow linearly.
    The blocks grow with the table: quadratic work inside a block is visible.
    """
    columns = ["account_code", "reference"]
    sql = []
    for label, count in (("n", rows), ("2n", 2 * rows)):
        sql.append(
            f"CREATE TABLE accounts_{label} AS SELECT i::BIGINT AS id, 'ACC-' || (i // 10)::VARCHAR AS account_code, "
            f"'REF-' || (i // 2)::VARCHAR AS reference, 'R' || ((i // 10) % 8)::VARCHAR AS region FROM range({count}) t(i);"
        )

    def query(label: str) -> str:
        return (
            f"SELECT 'VALUE:{label}:' || count(*)::VARCHAR || '/' || sum(candidate_count)::BIGINT::VARCHAR "
            f"FROM text_dedupe_clusters('accounts_{label}', 'id', {sql_list(columns)}, "
            f"kinds := {identifier_kinds(columns)}, block_by := ['region'], threshold := 0.93, retrieval := 'exact');"
        )

    sql += [query("n"), query("2n")]  # warm-up
    for _ in range(runs):
        sql += timed("n", [query("n")]) + timed("2n", [query("2n")])
    return sql


def standard_queries() -> list[str]:
    """204 statements that are parsed and planned, but not executed."""
    templates = [
        "SELECT id, name FROM customers WHERE id = {i};",
        "SELECT count(*), sum(amount), avg(amount) FROM orders WHERE customer_id > {i} AND amount BETWEEN 10 AND 90;",
        "SELECT c.region, count(*) AS n FROM customers c JOIN orders o ON o.customer_id = c.id GROUP BY c.region HAVING count(*) > {i} ORDER BY n DESC, c.region;",
        "WITH big AS (SELECT customer_id, sum(amount) AS total FROM orders GROUP BY customer_id) SELECT c.name, b.total FROM big b JOIN customers c ON c.id = b.customer_id WHERE b.total > {i} ORDER BY b.total DESC LIMIT 5;",
        "SELECT CASE WHEN amount < {i} THEN 'small' WHEN amount < 50 THEN 'medium' ELSE 'large' END AS bucket, count(*) FROM orders GROUP BY 1 ORDER BY 1;",
        "SELECT id, row_number() OVER (PARTITION BY region ORDER BY id DESC) AS rn FROM customers QUALIFY rn <= {i} + 1;",
        "SELECT * FROM customers WHERE id IN (SELECT customer_id FROM orders WHERE amount > 9{i}) AND NOT EXISTS (SELECT 1 FROM orders o WHERE o.customer_id = customers.id AND o.amount < 1);",
        "SELECT region, name FROM customers WHERE id < {i} UNION ALL SELECT region, name FROM customers WHERE id > 95 ORDER BY 1, 2;",
        "SELECT coalesce(nullif(trim(name), ''), 'n/a') || '-' || {i}::VARCHAR AS label, upper(region) FROM customers LIMIT 3;",
        "SELECT date_trunc('month', DATE '2026-01-01' + (id::INTEGER)) AS m, count(*) FROM orders GROUP BY m ORDER BY m LIMIT {i} + 1;",
        "SELECT c.id, o.amount FROM customers AS c LEFT JOIN orders AS o ON (o.customer_id = c.id AND o.amount > 5{i}) WHERE c.region <> 'R1' ORDER BY c.id, o.amount LIMIT 10;",
        "SELECT list_transform([1, 2, {i}], lambda x: x * 2) AS doubled, {{'a': {i}, 'b': 'text'}} AS s, [{i}, 4, 5][1] AS first_value;",
    ]
    return ["EXPLAIN " + template.format(i=i) for i in range(17) for template in templates]


def peg_sql(runs: int) -> list[str]:
    queries = standard_queries()
    sql = [
        "CREATE TABLE customers AS SELECT i AS id, 'Customer ' || i::VARCHAR AS name, 'R' || (i % 4)::VARCHAR AS region FROM range(100) t(i);",
        "CREATE TABLE orders AS SELECT i AS id, i % 100 AS customer_id, ((i * 37) % 100)::DOUBLE AS amount FROM range(500) t(i);",
    ]
    for run in range(runs + 1):
        for label, setting in (
            ("default", "RESET active_grammar_extensions;"),
            ("tabular", "SET active_grammar_extensions = ['tabular'];"),
        ):
            sql.append(setting)
            if label == "tabular":
                # proves that the grammar is active, and builds it before the clock starts
                sql.append("SELECT 'VALUE:peg:active' WHERE TABULAR VALIDATE EMAIL 'a@b.com';")
            else:
                sql.append(queries[0])
            # the first round only warms up
            sql += timed(label, queries) if run else queries
    return sql


DEDUPE_WIDE_ROWS = 8000
MATCH_WIDE_ROWS = 2000


def wide_sql() -> list[str]:
    """About 48 MB in 12 wide columns (36,000 candidate pairs), then 32 MB of wide pairs."""
    fields = [f"f{n}" for n in range(12)]
    projection = ", ".join(f"repeat(md5((i // 10)::VARCHAR || '-{name}'), 16) AS {name}" for name in fields)
    left, right = [f"l{n}" for n in range(8)], [f"r{n}" for n in range(8)]
    pairs = ", ".join(
        f"repeat(md5(i::VARCHAR || '-{n}'), 32) AS {side}{n}" for side in ("l", "r") for n in range(8)
    )
    return [
        f"SET memory_limit = '{MEMORY_LIMIT}';",
        f"CREATE TABLE wide AS SELECT i::BIGINT AS id, {projection} FROM range({DEDUPE_WIDE_ROWS}) t(i);",
        f"SELECT 'VALUE:dedupe:' || count(*)::VARCHAR || '/' || max(cluster_size)::VARCHAR FROM "
        f"text_dedupe_clusters('wide', 'id', {sql_list(fields)}, kinds := {identifier_kinds(fields)}, threshold := 0.93, retrieval := 'exact');",
        "DROP TABLE wide;",
        f"CREATE TABLE wide_pairs AS SELECT i::BIGINT AS id, {pairs} FROM range({MATCH_WIDE_ROWS}) t(i);",
        f"SELECT 'VALUE:match:' || count(*)::VARCHAR || '/' || (count(*) FILTER (WHERE record_status = 'ok'))::VARCHAR FROM "
        f"text_match_records('wide_pairs', 'id', {sql_list(left)}, {sql_list(right)}, kinds := {identifier_kinds(left)});",
    ]


# ── Gates ────────────────────────────────────────────────────────────────────


class Cli:
    def __init__(self, duckdb: Path, extension: Path, timeout: float):
        self.duckdb = duckdb
        self.extension = extension
        self.timeout = timeout
        self.agent_args: list[str] | None = None

    def base_command(self) -> list[str]:
        # 2.0 shortens its output for coding agents without -no-agent; 1.5 rejects the flag
        if self.agent_args is None:
            probe = subprocess.run([str(self.duckdb), "-no-agent", "-c", "SELECT 1"], capture_output=True)
            self.agent_args = ["-no-agent"] if probe.returncode == 0 else []
        return [str(self.duckdb), "-unsigned", *self.agent_args]

    def run(self, statements: list[str]) -> Child:
        with tempfile.TemporaryDirectory(prefix="ci_perf_gates_") as tmp:
            prelude = [
                "SET autoinstall_known_extensions = false;",
                "LOAD '{}';".format(str(self.extension).replace("'", "''")),
                "SET anofox_tab_trace_level = 'warn';",
                "SET anofox_tab_text_auto_download = false;",
                f"SET threads = {THREADS};",
                "SET temp_directory = 'spill';",
            ]
            command = [*self.base_command(), "-bail", "-noheader", "-list", ":memory:"]
            child = run_child(command, "\n".join([*prelude, *statements, ""]), Path(tmp), self.timeout)
        if child.timed_out:
            raise GateError(f"the workload did not finish within {self.timeout:.0f} s")
        if child.returncode != 0:
            tail = "\n".join((child.stderr.strip() or child.stdout.strip()).splitlines()[-10:])
            raise GateError(f"the CLI exited with code {child.returncode}:\n{tail}")
        return child


def evaluate_ratio(name: str, times: dict[str, list[float]], base: str, other: str, limit: float) -> GateResult:
    value = ratio(times[base], times[other])
    medians = {label: statistics.median(times[label]) for label in (base, other)}
    message = (
        f"{other} / {base} = {medians[other]:.3f} s / {medians[base]:.3f} s, "
        f"ratio {value:.2f}, limit {limit:.2f}"
    )
    metrics = {"ratio": value, "limit": limit, "median_seconds": medians, "seconds": times}
    return GateResult(name, "PASS" if value <= limit else "FAIL", message, metrics)


def evaluate_rss(peak_bytes: int, idle_bytes: int, limit_mb: float) -> GateResult:
    peak_mb, idle_mb = peak_bytes / MIB, idle_bytes / MIB
    message = (
        f"peak {peak_mb:.0f} MiB with memory_limit = {MEMORY_LIMIT}, limit {limit_mb:.0f} MiB "
        f"(process with the extension loaded: {idle_mb:.0f} MiB)"
    )
    metrics = {"peak_rss_mb": peak_mb, "idle_rss_mb": idle_mb, "limit_mb": limit_mb}
    return GateResult("peak-rss", "PASS" if peak_mb <= limit_mb else "FAIL", message, metrics)


def check_dedupe_values(found: dict[str, str], rows: int) -> None:
    """All rows came back, and 2N rows really are twice the work of N rows."""
    counts = {}
    for label, expected in (("n", rows), ("2n", 2 * rows)):
        returned, _, candidates = found.get(label, "").partition("/")
        if returned != str(expected) or not candidates.isdigit() or int(candidates) == 0:
            raise GateError(f"accounts_{label}: expected {expected} rows with candidates, got '{found.get(label)}'")
        counts[label] = int(candidates)
    if counts["2n"] != 2 * counts["n"]:
        raise GateError(f"the candidates did not double: {counts}")


def gate_dedupe_scaling(cli: Cli, args: argparse.Namespace) -> GateResult:
    child = cli.run(dedupe_scaling_sql(args.dedupe_n, args.runs))
    check_dedupe_values(values(child.stdout), args.dedupe_n)
    return evaluate_ratio("dedupe-scaling", durations(child.stdout), "n", "2n", args.max_dedupe_ratio)


def duckdb_major(version: str) -> int:
    match = re.match(r"v?(\d+)\.", version)
    if not match:
        raise GateError(f"cannot read the DuckDB version '{version}'")
    return int(match[1])


def gate_peg_overhead(cli: Cli, args: argparse.Namespace, version: str) -> GateResult:
    if duckdb_major(version) < 2:
        status = "FAIL" if args.require_peg else "SKIP"
        return GateResult("peg-overhead", status, f"the TABULAR grammar needs DuckDB 2.0+, this is {version}")
    child = cli.run(peg_sql(args.runs))
    if values(child.stdout).get("peg") != "active":
        raise GateError("the TABULAR grammar was not active")
    return evaluate_ratio("peg-overhead", durations(child.stdout), "default", "tabular", args.max_peg_ratio)


def gate_peak_rss(cli: Cli, args: argparse.Namespace) -> GateResult:
    idle = cli.run(["SELECT 1;"])
    child = cli.run(wide_sql())
    expected = {"dedupe": f"{DEDUPE_WIDE_ROWS}/10", "match": f"{MATCH_WIDE_ROWS}/{MATCH_WIDE_ROWS}"}
    if values(child.stdout) != expected:
        raise GateError(f"expected {expected}, got {values(child.stdout)}")
    return evaluate_rss(child.peak_rss_bytes, idle.peak_rss_bytes, args.max_rss_mb)


def result_table(results: list[GateResult]) -> str:
    """One line per gate: status, measured value and limit (`-` when nothing was measured)."""
    lines = [f"{'gate':<16}{'status':<8}{'measured':>12}{'limit':>12}"]
    for result in results:
        metrics = result.metrics
        if "ratio" in metrics:
            measured, limit = f"{metrics['ratio']:.2f}x", f"{metrics['limit']:.2f}x"
        elif "peak_rss_mb" in metrics:
            measured, limit = f"{metrics['peak_rss_mb']:.0f} MiB", f"{metrics['limit_mb']:.0f} MiB"
        else:
            measured = limit = "-"
        lines.append(f"{result.name:<16}{result.status:<8}{measured:>12}{limit:>12}")
    return "\n".join(lines)


def run_gates(cli: Cli, args: argparse.Namespace) -> tuple[str, list[GateResult]]:
    version = values(cli.run(["SELECT 'VALUE:version:' || version();"]).stdout).get("version", "")
    gates = [
        ("dedupe-scaling", lambda: gate_dedupe_scaling(cli, args)),
        ("peg-overhead", lambda: gate_peg_overhead(cli, args, version)),
        ("peak-rss", lambda: gate_peak_rss(cli, args)),
    ]
    results = []
    for name, gate in gates:
        try:
            result = gate()
        except GateError as error:
            result = GateResult(name, "FAIL", str(error))
        print(f"[{result.status}] {result.name}: {result.message}", flush=True)
        results.append(result)
    return version, results


# ── Self-test (no DuckDB needed) ─────────────────────────────────────────────


def self_test() -> int:
    def raises(function, *arguments) -> bool:
        try:
            function(*arguments)
        except GateError:
            return True
        return False

    assert maxrss_to_bytes(2048, "linux") == 2 * MIB
    assert maxrss_to_bytes(2 * MIB, "darwin") == 2 * MIB

    # one slow outlier does not move the median; short baselines use the floor
    assert ratio([1.0, 1.0, 9.0], [2.0, 2.0, 2.0]) == 2.0
    assert abs(ratio([0.001], [0.01]) - 0.01 / RATIO_FLOOR_SECONDS) < 1e-12

    output = "x\nTS:n:1000000\nVALUE:n:10/9\nTS:n:1500000\nTS:2n:2000000\nTS:2n:3000000\nTS:n:4000000\nTS:n:4250000\n"
    assert durations(output) == {"n": [0.5, 0.25], "2n": [1.0]}
    assert values(output) == {"n": "10/9"}
    assert raises(durations, "TS:n:1\n")

    linear = evaluate_ratio("g", {"n": [1.0], "2n": [2.1]}, "n", "2n", 3.2)
    quadratic = evaluate_ratio("g", {"n": [1.0], "2n": [4.0]}, "n", "2n", 3.2)
    assert (linear.status, quadratic.status) == ("PASS", "FAIL")
    assert "ratio 4.00, limit 3.20" in quadratic.message, quadratic.message
    assert evaluate_rss(768 * MIB, 90 * MIB, 768).status == "PASS"
    assert evaluate_rss(769 * MIB, 90 * MIB, 768).status == "FAIL"

    table = result_table([linear, evaluate_rss(400 * MIB, 90 * MIB, 768), GateResult("peg-overhead", "SKIP", "old")])
    assert [line.split() for line in table.splitlines()[1:]] == [
        ["g", "PASS", "2.10x", "3.20x"],
        ["peak-rss", "PASS", "400", "MiB", "768", "MiB"],
        ["peg-overhead", "SKIP", "-", "-"],
    ], table
    options = parse_args(["--duckdb-bin", "d", "--ext-path", "e", "--out", "o", "--trials", "4", "--max-rss-mb", "9"])
    assert (options.duckdb, options.extension, options.json_out) == (Path("d"), Path("e"), Path("o"))
    assert (options.runs, options.max_rss_mb) == (4, 9)

    check_dedupe_values({"n": "10/90", "2n": "20/180"}, 10)
    assert raises(check_dedupe_values, {"n": "10/90"}, 10)
    assert raises(check_dedupe_values, {"n": "10/0", "2n": "20/0"}, 10)
    assert raises(check_dedupe_values, {"n": "10/90", "2n": "20/400"}, 10)

    assert duckdb_major("v2.0.1") == 2 and duckdb_major("v1.5.6") == 1
    assert raises(duckdb_major, "unknown")
    assert len(standard_queries()) == 204
    for sql in (dedupe_scaling_sql(100, 3), peg_sql(3), wide_sql()):
        assert all(statement.endswith(";") and "\n" not in statement for statement in sql)
    marks = [line for line in dedupe_scaling_sql(100, 3) if line.startswith("SELECT 'TS:")]
    assert len(marks) == 2 * 2 * 3, marks

    # a failing workload is a failed gate, not a crash, and does not stop the others
    class BrokenCli(Cli):
        def run(self, statements: list[str]) -> Child:
            if "version()" in statements[0]:
                return Child(0, "VALUE:version:v2.0.1\n", "", 0, False)
            raise GateError("boom")

    broken, defaults = BrokenCli(Path("duckdb"), Path("extension"), 1), parse_args([])
    print("self-test: the next three FAIL lines are expected")
    _, results = run_gates(broken, defaults)
    assert [(r.status, r.message) for r in results] == [("FAIL", "boom")] * 3
    assert gate_peg_overhead(broken, defaults, "v1.5.6").status == "SKIP"
    assert gate_peg_overhead(broken, parse_args(["--require-peg"]), "v1.5.6").status == "FAIL"

    # exit code, output, peak memory and timeout of a real process
    with tempfile.TemporaryDirectory(prefix="ci_perf_gates_") as tmp:
        script = "import sys; block = b'x' * (96 << 20); print(sys.stdin.read()); sys.exit(3)"
        child = run_child([sys.executable, "-c", script], "SELECT 1;", Path(tmp), 60)
        assert (child.returncode, child.stdout.strip(), child.timed_out) == (3, "SELECT 1;", False), child
        assert 96 * MIB <= child.peak_rss_bytes < 1024 * MIB, child.peak_rss_bytes
        assert run_child([sys.executable, "-c", "import time; time.sleep(60)"], "", Path(tmp), 0.2).timed_out

    print("ci_perf_gates: self-test passed")
    return 0


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    release = ROOT / "build" / "release"
    parser.add_argument("--duckdb-bin", "--duckdb", dest="duckdb", type=Path, default=release / "duckdb", help="DuckDB CLI")
    parser.add_argument(
        "--ext-path",
        "--extension",
        dest="extension",
        type=Path,
        default=release / "extension" / "anofox_tabular" / "anofox_tabular.duckdb_extension",
        help="loadable extension built for this CLI version",
    )
    parser.add_argument("--out", "--json-out", dest="json_out", type=Path, help="write all measurements to this file")
    parser.add_argument("--trials", "--runs", dest="runs", type=int, default=3, help="measured runs per median (default: %(default)s)")
    parser.add_argument("--dedupe-n", type=int, default=4000, help="N, a multiple of 80 (default: %(default)s)")
    parser.add_argument("--max-dedupe-ratio", type=float, default=3.2, help="limit of t(2N)/t(N) (default: %(default)s)")
    parser.add_argument("--max-peg-ratio", type=float, default=3.0, help="limit of t(tabular)/t(default) (default: %(default)s)")
    parser.add_argument("--max-rss-mb", type=float, default=768, help="peak RSS limit in MiB (default: %(default)s)")
    parser.add_argument("--require-peg", action="store_true", help="fail instead of skipping peg-overhead before DuckDB 2.0")
    parser.add_argument("--timeout", type=float, default=900, help="seconds per process (default: %(default)s)")
    parser.add_argument("--self-test", action="store_true", help="test this script without DuckDB")
    args = parser.parse_args(argv)
    if args.runs < 1 or args.dedupe_n < 80 or args.dedupe_n % 80:
        parser.error("--trials must be at least 1 and --dedupe-n a multiple of 80")
    return args


def main() -> int:
    args = parse_args(sys.argv[1:])
    if args.self_test:
        return self_test()
    duckdb, extension = args.duckdb.resolve(), args.extension.resolve()
    for path, what in ((duckdb, "DuckDB CLI"), (extension, "extension")):
        if not path.is_file():
            print(f"ERROR: {what} not found at {path}", file=sys.stderr)
            return 2
    try:
        version, results = run_gates(Cli(duckdb, extension, args.timeout), args)
    except GateError as error:
        print(f"ERROR: the extension does not load: {error}", file=sys.stderr)
        return 1
    passed = all(result.status != "FAIL" for result in results)
    if args.json_out:
        report = {"duckdb": version, "threads": THREADS, "passed": passed, "gates": [asdict(r) for r in results]}
        args.json_out.parent.mkdir(parents=True, exist_ok=True)
        args.json_out.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print("\n" + result_table(results))
    print(f"ci_perf_gates: {'passed' if passed else 'FAILED'} (DuckDB {version})")
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
