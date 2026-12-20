#!/usr/bin/env python3
"""Run one text-model or E2E SQLLogicTest in a fresh process.

Modeled on scripts/run_ner_sql_test.py: handles native Windows executable/path
conventions, probes DuckDB 2.0's --keep-home flag (rejected by v1.5.6), and
fails explicitly if the test was skipped.
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
SKIP_RE = re.compile(
    r"(require anofox_tabular|total skipped [1-9]|[1-9][0-9]* skipped|No tests ran|No test cases matched)"
)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", default="release", choices=("release", "debug", "reldebug"))
    parser.add_argument(
        "--e2e",
        action="store_true",
        help="Set TEXT_MODELS_AVAILABLE=1 instead of ANOFOX_TEXT_EMBED_MODELS_READY=1",
    )
    parser.add_argument(
        "--env",
        action="append",
        default=[],
        metavar="KEY=VALUE",
        help="Extra environment variable for the child unittest process",
    )
    parser.add_argument("--unittest", type=Path, default=None, help="Override unittest binary path")
    parser.add_argument("test", help="Repository-relative path to a .test file")
    args = parser.parse_args()

    suffix = ".exe" if os.name == "nt" else ""
    binary = args.unittest if args.unittest is not None else ROOT / f"build/{args.build}/test/unittest{suffix}"
    if not binary.is_file():
        print(f"Missing unittest binary: {binary}", file=sys.stderr)
        return 2

    test_rel = Path(args.test).as_posix()
    print(f"Running {test_rel} ({args.build})", flush=True)

    env = dict(os.environ, DATAZOO_DISABLE_TELEMETRY="1")
    env.pop("AI_AGENT", None)
    if args.e2e:
        env["TEXT_MODELS_AVAILABLE"] = "1"
    else:
        env["ANOFOX_TEXT_EMBED_MODELS_READY"] = "1"
    for item in args.env:
        if "=" not in item:
            print(f"Invalid --env entry (expected KEY=VALUE): {item}", file=sys.stderr)
            return 2
        key, value = item.split("=", 1)
        env[key] = value

    command = [str(binary), "--test-dir", str(ROOT)]
    # DuckDB 2.0 replaces HOME/USERPROFILE by default; 1.5 preserves them and
    # rejects --keep-home. Probe the CLI flag rather than guessing the version.
    probe = subprocess.run(
        [*command, "--keep-home", "--help"],
        text=True,
        encoding="utf-8",
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        env=env,
        cwd=ROOT,
    )
    if probe.returncode == 0:
        command.append("--keep-home")
    elif "Unrecognised token: --keep-home" not in probe.stdout:
        print(f"Cannot inspect unittest options: {probe.stdout}", file=sys.stderr)
        return 2

    result = subprocess.run(
        [*command, test_rel],
        text=True,
        encoding="utf-8",
        errors="replace",
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        env=env,
        cwd=ROOT,
    )
    print(result.stdout, end="")
    if SKIP_RE.search(result.stdout):
        print("Text SQL test was skipped; check extension loading, model cache, and test guards", file=sys.stderr)
        return 1
    return result.returncode


if __name__ == "__main__":
    raise SystemExit(main())
