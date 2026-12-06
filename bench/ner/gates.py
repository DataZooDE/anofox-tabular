"""Compare schema-v1 benchmark results; all F1 values are fractions, not percent."""
import argparse
import json
import math
from pathlib import Path


def compare(baseline, candidate, platform_mode="same"):
    rows = []

    def number(data, path):
        try:
            value = data
            for key in path.split("."):
                value = value[key]
            if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value) or value < 0:
                raise ValueError(f"Invalid metric: {path}")
            if path.endswith(".f1") and value > 1:
                raise ValueError(f"F1 outside [0,1]: {path}")
            return value
        except (KeyError, TypeError) as exc:
            raise ValueError(f"Missing metric: {path}") from exc

    def gate(path, direction, factor=1, margin=0, report_only=False):
        b, c = number(baseline, path), number(candidate, path)
        limit = b * factor + margin
        passed = c >= limit if direction == ">=" else c <= limit
        rows.append(dict(metric=path, baseline=b, candidate=c, limit=limit,
                         rule="report" if report_only else direction,
                         **{"pass": report_only or passed}))

    for key in ("schema_version", "model", "protocol"):
        if key not in baseline or key not in candidate or baseline[key] != candidate[key]:
            raise ValueError(f"Incomparable {key}; rerun using the same model and protocol")
    if baseline["schema_version"] != 1:
        raise ValueError("Unsupported schema version")
    gate("accuracy.overall.f1", ">=")
    if platform_mode == "cross":
        gate("resources.peak_rss_bytes", "<=", factor=1.10)
        for mode in ("one", "all"):
            gate(f"performance.{mode}.texts_per_second", ">=", report_only=True)
        return rows
    if platform_mode != "same":
        raise ValueError("Unknown platform mode")
    try:
        languages = baseline["accuracy"]["per_language"]
        if languages.keys() != candidate["accuracy"]["per_language"].keys():
            raise ValueError("Incomparable language sets")
        for language in sorted(languages):
            gate(f"accuracy.per_language.{language}.f1", ">=", margin=-.01)
        for mode in ("one", "all"):
            if baseline["performance"][mode]["threads"] != candidate["performance"][mode]["threads"]:
                raise ValueError("Incomparable thread counts")
            gate(f"performance.{mode}.texts_per_second", ">=")
            gate(f"performance.{mode}.p50_ms", "<=")
    except (KeyError, TypeError) as exc:
        raise ValueError("Missing accuracy/performance metadata") from exc
    for path in ("pii.seconds", "cold.seconds", "resources.peak_rss_bytes", "resources.runtime_bytes"):
        gate(path, "<=")
    for metric in ("download_bytes", "disk_bytes"):
        gate(f"resources.{metric}", "<=", factor=1.05)
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", required=True, type=Path)
    parser.add_argument("--candidate", required=True, type=Path)
    parser.add_argument("--platform-mode", choices=("same", "cross"), default="same")
    args = parser.parse_args()
    try:
        rows = compare(json.loads(args.baseline.read_text()), json.loads(args.candidate.read_text()), args.platform_mode)
    except (ValueError, OSError) as exc:
        parser.exit(2, f"Invalid comparison: {exc}\n")
    print(f"{'metric':49} {'baseline':>12} {'candidate':>12} {'limit':>12} {'rule':>7} status")
    for row in rows:
        status = "REPORT" if row["rule"] == "report" else "PASS" if row["pass"] else "FAIL"
        print(f"{row['metric']:49} {row['baseline']:12.6g} {row['candidate']:12.6g} "
              f"{row['limit']:12.6g} {row['rule']:>7} {status}")
    return int(any(not row["pass"] for row in rows))


if __name__ == "__main__":
    raise SystemExit(main())
