#!/usr/bin/env python3
"""Post-build smoke test: does the shipped artifact actually load and work?

Source-build tests alone cannot prove that the shipped artifact loads in a
stock DuckDB client. Test that exact file, including the registered NER backend.

This downloads the OFFICIAL DuckDB CLI for the exact target version, installs
the artifact into it, loads it, and calls a real function -- which is what a
user does, and the only thing that proves the artifact works on this platform.

Usage:
    python3 scripts/smoke_test.py <extension_path> <duckdb_version> <arch>
    python3 scripts/smoke_test.py --download-cli <duckdb_version> <arch> <dest_dir>

    arch is the DuckDB arch name used by the build matrix, e.g. linux_amd64.
    --download-cli only downloads the CLI, to <dest_dir>/duckdb (duckdb.exe on
    Windows), for other checks that need a stock client.
"""

from __future__ import annotations

import os
import platform
import subprocess
import sys
import tarfile
import tempfile
import urllib.error
import urllib.request
import zipfile

# ── Per-repo configuration ───────────────────────────────────────────────────
# The values that change between repositories.
EXTENSION_NAME = "anofox_tabular"

# A function that must exist and be callable with no network, no credentials
# and no external service. Loading proves the shared object resolves; it does
# not prove the registered functions work, because symbols can resolve lazily
# and only fail when actually called. Verified against a real build of this
# extension before being committed. It must return true.
SMOKE_QUERY = "SELECT anofox_tab_email_validate('a@b.com') IS NOT NULL AS ok;"

# DuckDB 2.0 only: the TABULAR grammar, turned on in both supported ways.
# TABULAR VALIDATE EMAIL lowers to anofox_tab_email_is_valid(), a BOOLEAN (regex
# mode by default, so no DNS lookup).
DIALECT_SETTINGS = (
    "SET active_grammar_extensions = ['tabular'];",
    "SET current_dialect = 'tabular';",
)
DIALECT_QUERIES = (
    "SELECT TABULAR VALIDATE EMAIL 'a@b.com';",
    "SELECT TABULAR VALIDATE EMAIL 'not-an-email';",
)
DIALECT_RESULT = ["true", "false"]

# Platforms whose artifact contains the postal module (libpostal). A build
# without it still loads, so its absence has to be checked explicitly.
POSTAL_ARCHS = ("linux_amd64",)
POSTAL_QUERY = (
    "SELECT count(*) >= 1 FROM duckdb_functions() "
    "WHERE function_name = 'anofox_tab_postal_status';"
)
# ─────────────────────────────────────────────────────────────────────────────

# CLI release assets per arch, in the order tried: DuckDB up to 1.5 publishes
# zip archives, DuckDB 2.0 tar.gz archives with different names.
ARCH_TO_CLI_ASSETS: dict[str, tuple[str, ...]] = {
    "linux_amd64": ("duckdb_cli-linux-amd64.zip", "duckdb-cli-linux-amd64.tar.gz"),
    "linux_arm64": ("duckdb_cli-linux-aarch64.zip", "duckdb-cli-linux-arm64.tar.gz"),
    "linux_amd64_musl": ("duckdb_cli-linux-amd64.zip", "duckdb-cli-linux-amd64-musl.tar.gz"),
    "osx_amd64": ("duckdb_cli-osx-universal.zip", "duckdb-cli-osx-universal.tar.gz"),
    "osx_arm64": ("duckdb_cli-osx-universal.zip", "duckdb-cli-osx-universal.tar.gz"),
    "windows_amd64": ("duckdb_cli-windows-amd64.zip", "duckdb-cli-windows-amd64.tar.gz"),
}


def _download_cli_archive(version: str, arch: str, dest_dir: str) -> str:
    """Download the first CLI asset of *arch* that the release has; return its path."""
    assets = ARCH_TO_CLI_ASSETS.get(arch)
    if assets is None:
        raise SystemExit(
            f"Unsupported arch '{arch}'. Supported: {sorted(ARCH_TO_CLI_ASSETS)}"
        )
    tried = []
    for asset in assets:
        url = f"https://github.com/duckdb/duckdb/releases/download/{version}/{asset}"
        archive = os.path.join(dest_dir, asset)
        try:
            urllib.request.urlretrieve(url, archive)
        except urllib.error.HTTPError as exc:
            if exc.code != 404:
                raise
            tried.append(url)
            continue
        print(f"Downloaded official DuckDB {version} CLI ({arch}):\n  {url}")
        return archive
    raise SystemExit(
        f"No DuckDB {version} CLI release asset for {arch}; tried:\n  " + "\n  ".join(tried)
    )


def _download_duckdb_cli(version: str, arch: str, dest_dir: str) -> str:
    archive = _download_cli_archive(version, arch, dest_dir)
    if archive.endswith(".zip"):
        with zipfile.ZipFile(archive, "r") as zf:
            zf.extractall(dest_dir)
            contents = zf.namelist()
    else:
        with tarfile.open(archive, "r:gz") as tf:
            if hasattr(tarfile, "data_filter"):
                tf.extractall(dest_dir, filter="data")
            else:
                tf.extractall(dest_dir)
            contents = tf.getnames()

    bin_name = "duckdb.exe" if platform.system() == "Windows" else "duckdb"
    binary = os.path.join(dest_dir, bin_name)
    if not os.path.isfile(binary):
        raise SystemExit(
            f"DuckDB binary not found after extraction: {binary}\n"
            f"Archive contents: {contents}"
        )

    if platform.system() != "Windows":
        os.chmod(binary, 0o755)
    return binary


def _run_sql(
    duckdb_bin: str, sql: str, home: str, *, via_stdin: bool = False
) -> subprocess.CompletedProcess:
    """Run *sql* in the CLI. With via_stdin the CLI parses statement by statement,
    which SQL in the TABULAR dialect needs: the SET before it must have run."""
    # An isolated HOME keeps the developer's real ~/.duckdb untouched, and
    # -unsigned is required because a locally built artifact is not signed.
    env = dict(os.environ)
    env["HOME"] = home
    env["USERPROFILE"] = home
    env["DATAZOO_DISABLE_TELEMETRY"] = "1"
    # DuckDB 2.0 agent mode changes CLI output when inherited from a coding agent.
    env.pop("AI_AGENT", None)
    command = [duckdb_bin, "-unsigned", "-noheader", "-list"]
    return subprocess.run(
        # -bail: with stdin input, only this makes a failed statement the exit code
        [*command, "-bail", ":memory:"] if via_stdin else [*command, "-c", sql],
        input=sql if via_stdin else None,
        capture_output=True,
        text=True,
        env=env,
        timeout=300,
    )


def _fail(message: str, proc: subprocess.CompletedProcess | None = None) -> None:
    out = ""
    if proc is not None:
        out = f"\n  exit code : {proc.returncode}\n"
        if proc.stdout:
            out += f"  stdout    : {proc.stdout.strip()}\n"
        if proc.stderr:
            out += f"  stderr    : {proc.stderr.strip()}\n"
    raise SystemExit(f"Smoke test FAILED: {message}{out}")


def run_smoke_test(extension_path: str, duckdb_version: str, arch: str) -> None:
    if not os.path.isfile(extension_path):
        raise SystemExit(f"Smoke test FAILED: artifact not found: {extension_path}")

    # Forward slashes work in DuckDB SQL on every platform, Windows included.
    ext = extension_path.replace("\\", "/")

    with tempfile.TemporaryDirectory() as tmpdir:
        duckdb_bin = _download_duckdb_cli(duckdb_version, arch, tmpdir)
        home = os.path.join(tmpdir, "home")
        os.makedirs(home, exist_ok=True)

        print(
            f"\nSmoke test\n"
            f"  extension : {extension_path}\n"
            f"  duckdb    : {duckdb_version} ({arch})\n"
        )

        def install() -> None:
            # Catches a truncated or wrong-platform artifact.
            proc = _run_sql(duckdb_bin, f"INSTALL '{ext}';", home)
            if proc.returncode != 0:
                _fail("the artifact is not installable on this platform", proc)

        def load() -> None:
            # Load, and confirm DuckDB itself agrees it loaded.
            proc = _run_sql(
                duckdb_bin,
                f"LOAD {EXTENSION_NAME};\n"
                f"SELECT loaded FROM duckdb_extensions() "
                f"WHERE extension_name = '{EXTENSION_NAME}';",
                home,
            )
            if proc.returncode != 0:
                _fail(f"{EXTENSION_NAME} did not load", proc)
            if "true" not in (proc.stdout or "").lower():
                _fail(
                    f"{EXTENSION_NAME} does not report loaded=true. An artifact that "
                    f"builds green but will not instantiate is exactly what this "
                    f"test exists to catch",
                    proc,
                )

        def call_function() -> None:
            # Loading alone does not prove the registered functions work.
            print(f"      {SMOKE_QUERY}")
            proc = _run_sql(duckdb_bin, f"LOAD {EXTENSION_NAME};\n{SMOKE_QUERY}", home)
            if proc.returncode != 0:
                _fail("the smoke query failed", proc)
            if (proc.stdout or "").strip().lower() != "true":
                _fail("the smoke query did not return true", proc)

        def check_ner_backend() -> None:
            # Every shipped platform must contain ggml. Status is metadata-only;
            # explicitly disable downloads and never call detection in distribution.
            proc = _run_sql(
                duckdb_bin,
                f"LOAD {EXTENSION_NAME};\n"
                "SET anofox_tab_text_auto_download = false;\n"
                "SELECT backend FROM anofox_ner_status();",
                home,
            )
            if proc.returncode != 0 or proc.stdout.strip() != "ggml":
                _fail("expected NER backend 'ggml'", proc)

        def check_dialect() -> None:
            for setting in DIALECT_SETTINGS:
                sql = "\n".join((f"LOAD {EXTENSION_NAME};", setting, *DIALECT_QUERIES, ""))
                proc = _run_sql(duckdb_bin, sql, home, via_stdin=True)
                if proc.returncode != 0:
                    _fail(f"the TABULAR dialect does not work after {setting}", proc)
                if (proc.stdout or "").lower().split() != DIALECT_RESULT:
                    _fail(f"expected {DIALECT_RESULT} from the TABULAR queries after {setting}", proc)

        def check_postal() -> None:
            proc = _run_sql(duckdb_bin, f"LOAD {EXTENSION_NAME};\n{POSTAL_QUERY}", home)
            if proc.returncode != 0 or (proc.stdout or "").strip().lower() != "true":
                _fail("the postal module is missing: this artifact was built without libpostal", proc)

        steps = [
            ("Installing the artifact into a stock CLI", install),
            ("Loading and checking duckdb_extensions()", load),
            ("Calling a real function", call_function),
            ("Checking ggml NER backend without downloading a model", check_ner_backend),
        ]
        if duckdb_version.startswith("v2."):
            steps.append(("Checking the TABULAR SQL dialect (DuckDB 2.0)", check_dialect))
        if arch in POSTAL_ARCHS:
            steps.append(("Checking that the postal module is registered", check_postal))

        for number, (title, step) in enumerate(steps, start=1):
            print(f"[{number}/{len(steps)}] {title}", flush=True)
            step()

    print(f"\nSmoke test PASSED ({EXTENSION_NAME} on {arch})")


if __name__ == "__main__":
    if len(sys.argv) == 5 and sys.argv[1] == "--download-cli":
        os.makedirs(sys.argv[4], exist_ok=True)
        print(_download_duckdb_cli(sys.argv[2], sys.argv[3], sys.argv[4]))
        raise SystemExit(0)
    if len(sys.argv) != 4:
        raise SystemExit(
            f"Usage: {sys.argv[0]} <extension_path> <duckdb_version> <arch>\n"
            f"       {sys.argv[0]} --download-cli <duckdb_version> <arch> <dest_dir>"
        )
    run_smoke_test(
        extension_path=sys.argv[1],
        duckdb_version=sys.argv[2],
        arch=sys.argv[3],
    )
