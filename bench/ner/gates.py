"""Compare schema-v1 benchmark results; all F1 values are fractions, not percent."""
import argparse
import json
import math
from pathlib import Path


def compare(baseline, candidate, platform_mode="same", reference=None, correctness_only=False):
    if reference is None:
        raise ValueError("Reference fp32 JSON is required; supply --reference")
    if platform_mode not in ("same", "cross"):
        raise ValueError("Unknown platform mode")
    if correctness_only and platform_mode != "cross":
        raise ValueError("Correctness-only requires cross platform mode")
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

    def gate(path, direction, factor=1, margin=0, report_only=False, correctness=False):
        b, c = number(baseline, path), number(candidate, path)
        r = number(reference, path) if correctness else None
        limit = max(b, r) + margin if correctness else b * factor + margin
        passed = c >= limit if direction == ">=" else c <= limit
        rows.append(dict(metric=path, baseline=b, candidate=c, limit=limit,
                         **({"reference": r} if correctness else {}),
                         rule="report" if report_only else direction,
                         **{"pass": report_only or passed}))

    for key in (("schema_version", "model") if correctness_only else ("schema_version", "model", "protocol")):
        if any(key not in data for data in (baseline, candidate, reference)) or not baseline[key] == candidate[key] == reference[key]:
            raise ValueError(f"Incomparable {key}; rerun using the same model and protocol")
    if baseline["schema_version"] != 1:
        raise ValueError("Unsupported schema version")
    if reference.get("backend_label") != "pytorch-fp32":
        raise ValueError("Reference must be an original pytorch-fp32 run")
    if correctness_only:
        # CI measures one accuracy pass, not the Linux performance protocol.
        # Require identical scoring inputs; never compare a subset to full F1.
        for key in ("version", "quick", "corpus_sha256", "corpus_types", "min_confidence", "offsets"):
            protocols = [data.get("protocol", {}) for data in (baseline, candidate, reference)]
            if any(not isinstance(p, dict) or key not in p for p in protocols) or not protocols[0][key] == protocols[1][key] == protocols[2][key]:
                raise ValueError(f"Incomparable protocol.{key}")
    gate("accuracy.overall.f1", ">=", margin=-.001, correctness=True)
    if correctness_only:
        return rows
    # Evidence is keyed by the exact compressed prediction hash, and bound to
    # the reference hash so scores cannot silently survive a reference refresh.
    def fidelity(data):
        try:
            evidence = reference["agreements"][data["raw_predictions"]["sha256"]]
            if evidence["reference_sha256"] != reference["raw_predictions"]["sha256"]:
                raise ValueError("Stale fidelity agreement: reference prediction hash differs")
            return number(evidence, "overall.f1")
        except (KeyError, TypeError) as exc:
            raise ValueError("Missing fidelity agreement for prediction hash; rerun reference_fp32.py") from exc

    b, c = fidelity(baseline), fidelity(candidate)
    rows.append(dict(metric="fidelity.overall.f1", baseline=b, candidate=c, limit=b,
                     rule=">=", **{"pass": c >= b}))
    if platform_mode == "cross":
        gate("resources.peak_rss_bytes", "<=", factor=1.10)
        for mode in ("one", "all"):
            gate(f"performance.{mode}.texts_per_second", ">=", report_only=True)
        return rows
    try:
        languages = baseline["accuracy"]["per_language"]
        if not languages.keys() == candidate["accuracy"]["per_language"].keys() == reference["accuracy"]["per_language"].keys():
            raise ValueError("Incomparable language sets")
        for language in sorted(languages):
            gate(f"accuracy.per_language.{language}.f1", ">=", margin=-.01, correctness=True)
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
    parser.add_argument("--reference", type=Path, help="Required original fp32 accuracy and hash-bound fidelity evidence")
    parser.add_argument("--platform-mode", choices=("same", "cross"), default="same")
    parser.add_argument("--correctness-only", action="store_true", help="Cross-platform CI: overall F1 only, no performance/fidelity claim")
    args = parser.parse_args()
    try:
        rows = compare(json.loads(args.baseline.read_text(encoding="utf-8")),
                       json.loads(args.candidate.read_text(encoding="utf-8")), args.platform_mode,
                       reference=json.loads(args.reference.read_text(encoding="utf-8")) if args.reference else None,
                       correctness_only=args.correctness_only)
    except (ValueError, OSError) as exc:
        parser.exit(2, f"Invalid comparison: {exc}\n")
    print(f"{'metric':49} {'baseline':>12} {'fp32':>12} {'candidate':>12} {'limit':>12} {'rule':>7} status")
    for row in rows:
        status = "REPORT" if row["rule"] == "report" else "PASS" if row["pass"] else "FAIL"
        ref = f"{row['reference']:.6g}" if "reference" in row else "-"
        print(f"{row['metric']:49} {row['baseline']:12.6g} {ref:>12} {row['candidate']:12.6g} "
              f"{row['limit']:12.6g} {row['rule']:>7} {status}")
    return int(any(not row["pass"] for row in rows))


if __name__ == "__main__":
    raise SystemExit(main())
