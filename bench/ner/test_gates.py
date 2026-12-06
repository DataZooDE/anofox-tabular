import copy
import json
import subprocess
import sys
from pathlib import Path

import pytest

from gates import compare


def result():
    return {
        "raw_predictions": {"sha256": "predictions"},
        "schema_version": 1, "model": "bert-multi", "protocol": {"corpus_sha256": "abc", "quick": False},
        "accuracy": {"overall": {"f1": 0.8}, "per_language": {"en": {"f1": 0.8}, "de": {"f1": 0.7}}},
        "performance": {mode: {"threads": n, "texts_per_second": 100, "p50_ms": 10}
                        for mode, n in [("one", 1), ("all", 8)]},
        "pii": {"seconds": 10}, "cold": {"seconds": 1},
        "resources": {"peak_rss_bytes": 1000, "download_bytes": 100, "disk_bytes": 100, "runtime_bytes": 100},
    }


def test_identical_passes():
    assert all(r["pass"] for r in compare(result(), result(), reference=reference()))


@pytest.mark.parametrize("path,value", [
    ("accuracy.overall.f1", .7989), ("accuracy.per_language.en.f1", .789),
    ("accuracy.per_language.de.f1", .689),
    ("performance.one.texts_per_second", 99), ("performance.all.texts_per_second", 99),
    ("performance.one.p50_ms", 11), ("performance.all.p50_ms", 11),
    ("pii.seconds", 11), ("cold.seconds", 2),
    ("resources.peak_rss_bytes", 1001), ("resources.download_bytes", 106),
    ("resources.disk_bytes", 106), ("resources.runtime_bytes", 101),
])
def test_each_gate_fails(path, value):
    candidate = result()
    target = candidate
    keys = path.split(".")
    for key in keys[:-1]:
        target = target[key]
    target[keys[-1]] = value
    failures = [r for r in compare(result(), candidate, reference=reference()) if not r["pass"]]
    assert len(failures) == 1
    assert failures[0]["metric"] == path


def test_tolerance_boundaries():
    candidate = result()
    candidate["accuracy"]["overall"]["f1"] = .799
    candidate["accuracy"]["per_language"]["en"]["f1"] = .79
    candidate["resources"].update(download_bytes=105, disk_bytes=105)
    assert all(r["pass"] for r in compare(result(), candidate, reference=reference()))


def test_cross_exempts_language_and_performance():
    candidate = result()
    candidate["performance"]["all"]["texts_per_second"] = 1
    candidate["pii"]["seconds"] = 100
    candidate["accuracy"]["per_language"]["en"]["f1"] = 0
    candidate["resources"].update(peak_rss_bytes=1100, disk_bytes=999)
    assert all(r["pass"] for r in compare(result(), candidate, "cross", reference=reference()))
    candidate["resources"]["peak_rss_bytes"] = 1101
    assert not all(r["pass"] for r in compare(result(), candidate, "cross", reference=reference()))
    candidate = result()
    candidate["accuracy"]["overall"]["f1"] = .79
    assert not all(r["pass"] for r in compare(result(), candidate, "cross", reference=reference()))


@pytest.mark.parametrize("mutation", ["missing", "nan", "infinity", "model", "protocol", "threads", "language"])
def test_incomparable_or_invalid_rejected(mutation):
    candidate = copy.deepcopy(result())
    if mutation == "missing":
        del candidate["resources"]["disk_bytes"]
    elif mutation in ("nan", "infinity"):
        candidate["accuracy"]["overall"]["f1"] = float("nan" if mutation == "nan" else "inf")
    elif mutation in ("model", "protocol"):
        candidate[mutation] = "different"
    elif mutation == "threads":
        candidate["performance"]["all"]["threads"] = 2
    else:
        del candidate["accuracy"]["per_language"]["de"]
    with pytest.raises(ValueError):
        compare(result(), candidate, reference=reference())


def test_cli_red_candidate(tmp_path):
    baseline = tmp_path / "baseline.json"
    candidate = tmp_path / "candidate.json"
    baseline.write_text(json.dumps(result()))
    worse = result()
    worse["accuracy"]["overall"]["f1"] = .1
    candidate.write_text(json.dumps(worse))
    ref = tmp_path / "reference.json"
    ref.write_text(json.dumps(reference()))
    run = subprocess.run([sys.executable, str(Path(__file__).with_name("gates.py")), "--baseline", str(baseline), "--candidate", str(candidate), "--reference", str(ref)],
                         capture_output=True, text=True)
    assert run.returncode == 1
    assert "FAIL" in run.stdout


def reference():
    data = result()
    data["backend_label"] = "pytorch-fp32"
    data["raw_predictions"] = {"sha256": "fp32-predictions"}
    data["agreements"] = {
        "predictions": {"reference_sha256": "fp32-predictions", "overall": {"f1": .98}},
        "candidate-predictions": {"reference_sha256": "fp32-predictions", "overall": {"f1": .99}},
    }
    return data


@pytest.mark.parametrize("mode", ["same", "cross"])
def test_reference_is_required(mode):
    with pytest.raises(ValueError, match="[Rr]eference.*required"):
        compare(result(), result(), mode)


@pytest.mark.parametrize("mode", ["same", "cross"])
@pytest.mark.parametrize("baseline_f1,fp32_f1", [(0.8, 0.9), (0.9, 0.8)])
def test_overall_uses_stronger_reference_and_point_one_pp(mode, baseline_f1, fp32_f1):
    baseline, candidate, ref = result(), result(), reference()
    baseline["accuracy"]["overall"]["f1"] = baseline_f1
    ref["accuracy"]["overall"]["f1"] = fp32_f1
    candidate["accuracy"]["overall"]["f1"] = .899
    assert all(r["pass"] for r in compare(baseline, candidate, mode, reference=ref))
    candidate["accuracy"]["overall"]["f1"] = .89899
    failures = [r["metric"] for r in compare(baseline, candidate, mode, reference=ref) if not r["pass"]]
    assert failures == ["accuracy.overall.f1"]


@pytest.mark.parametrize("baseline_f1,fp32_f1", [(0.8, 0.9), (0.9, 0.8)])
def test_language_uses_stronger_reference_and_one_pp(baseline_f1, fp32_f1):
    baseline, candidate, ref = result(), result(), reference()
    baseline["accuracy"]["per_language"]["en"]["f1"] = baseline_f1
    ref["accuracy"]["per_language"]["en"]["f1"] = fp32_f1
    candidate["accuracy"]["per_language"]["en"]["f1"] = .89
    assert all(r["pass"] for r in compare(baseline, candidate, reference=ref))
    candidate["accuracy"]["per_language"]["en"]["f1"] = .88999
    failures = [r["metric"] for r in compare(baseline, candidate, reference=ref) if not r["pass"]]
    assert failures == ["accuracy.per_language.en.f1"]


@pytest.mark.parametrize("mode", ["same", "cross"])
@pytest.mark.parametrize("agreement,passed", [(.99, True), (.98, True), (.97999, False)])
def test_fidelity_has_no_regression_tolerance(mode, agreement, passed):
    candidate, ref = result(), reference()
    candidate["raw_predictions"]["sha256"] = "candidate-predictions"
    ref["agreements"]["candidate-predictions"]["overall"]["f1"] = agreement
    rows = compare(result(), candidate, mode, reference=ref)
    fidelity = next(r for r in rows if r["metric"] == "fidelity.overall.f1")
    assert fidelity["pass"] == passed
    assert fidelity["baseline"] == fidelity["limit"] == .98


@pytest.mark.parametrize("mutation", ["model", "protocol", "schema_version", "backend_label", "language", "nan", "range", "missing_agreement", "stale_agreement"])
def test_reference_and_agreement_validation(mutation):
    ref = reference()
    if mutation in ("model", "protocol", "schema_version", "backend_label"):
        ref[mutation] = "wrong"
    elif mutation == "language":
        del ref["accuracy"]["per_language"]["de"]
    elif mutation in ("nan", "range"):
        ref["agreements"]["predictions"]["overall"]["f1"] = float("nan") if mutation == "nan" else 1.01
    elif mutation == "missing_agreement":
        del ref["agreements"]["predictions"]
    else:
        ref["agreements"]["predictions"]["reference_sha256"] = "old-reference"
    with pytest.raises(ValueError):
        compare(result(), result(), reference=ref)


def test_cli_requires_reference(tmp_path):
    path = tmp_path / "result.json"
    path.write_text(json.dumps(result()))
    run = subprocess.run([sys.executable, str(Path(__file__).with_name("gates.py")),
                          "--baseline", str(path), "--candidate", str(path)], capture_output=True, text=True)
    assert run.returncode == 2
    assert "reference" in run.stderr.lower() and "required" in run.stderr.lower()


def test_fidelity_is_entity_micro_f1_not_sentence_or_token_agreement():
    from reference_fp32 import agreement
    ref = [{"id": "1", "text": "Ada in Rome", "dataset": "test", "language": "en", "gold": [],
            "predicted": [{"type": "NAME", "start": 0, "end": 3}, {"type": "LOCATION", "start": 7, "end": 11}]}]
    candidate = copy.deepcopy(ref)
    candidate[0]["predicted"] = [{"type": "NAME", "start": 0, "end": 3, "confidence": .1},
                                  {"type": "LOCATION", "start": 7, "end": 10},
                                  {"type": "ORGANIZATION", "start": 7, "end": 11}]
    assert agreement(ref, candidate)["overall"]["f1"] == .4  # 2 * 1 TP / (2 reference + 3 candidate)
    candidate[0]["id"] = "other"
    with pytest.raises(ValueError, match="[Cc]orpus"):
        agreement(ref, candidate)


def correctness_result():
    data = result()
    data["protocol"].update(version=1, corpus_types="NAME,ORGANIZATION,LOCATION,MISC",
                            min_confidence=.5, offsets="unicode_characters")
    return data


def test_cross_correctness_only_needs_no_performance_or_fidelity():
    ref = correctness_result()
    ref["backend_label"] = "pytorch-fp32"
    candidate = correctness_result()
    for key in ("performance", "resources", "raw_predictions", "cold", "pii"):
        del candidate[key]
    candidate["accuracy"]["overall"]["f1"] = .799
    rows = compare(ref, candidate, "cross", reference=ref, correctness_only=True)
    assert len(rows) == 1 and rows[0]["pass"]
    candidate["accuracy"]["overall"]["f1"] = .79899
    assert not compare(ref, candidate, "cross", reference=ref, correctness_only=True)[0]["pass"]
    with pytest.raises(ValueError, match="cross"):
        compare(ref, candidate, reference=ref, correctness_only=True)


@pytest.mark.parametrize("key", ["corpus_sha256", "quick", "min_confidence", "offsets", "corpus_types", "version"])
def test_cross_correctness_rejects_changed_or_missing_protocol(key):
    ref = correctness_result()
    ref["backend_label"] = "pytorch-fp32"
    candidate = correctness_result()
    candidate["protocol"][key] = "changed"
    with pytest.raises(ValueError, match="protocol"):
        compare(ref, candidate, "cross", reference=ref, correctness_only=True)
    del candidate["protocol"][key]
    with pytest.raises(ValueError, match="protocol"):
        compare(ref, candidate, "cross", reference=ref, correctness_only=True)
