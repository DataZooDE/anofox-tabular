import copy
import json
import subprocess
import sys
from pathlib import Path

import pytest

from gates import compare


def result():
    return {
        "schema_version": 1, "model": "bert-multi", "protocol": {"corpus_sha256": "abc", "quick": False},
        "accuracy": {"overall": {"f1": 0.8}, "per_language": {"en": {"f1": 0.8}, "de": {"f1": 0.7}}},
        "performance": {mode: {"threads": n, "texts_per_second": 100, "p50_ms": 10}
                        for mode, n in [("one", 1), ("all", 8)]},
        "pii": {"seconds": 10}, "cold": {"seconds": 1},
        "resources": {"peak_rss_bytes": 1000, "download_bytes": 100, "disk_bytes": 100, "runtime_bytes": 100},
    }


def test_identical_passes():
    assert all(r["pass"] for r in compare(result(), result()))


@pytest.mark.parametrize("path,value", [
    ("accuracy.overall.f1", .799), ("accuracy.per_language.en.f1", .789),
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
    failures = [r for r in compare(result(), candidate) if not r["pass"]]
    assert len(failures) == 1
    assert failures[0]["metric"] == path


def test_tolerance_boundaries():
    candidate = result()
    candidate["accuracy"]["per_language"]["en"]["f1"] = .79
    candidate["resources"].update(download_bytes=105, disk_bytes=105)
    assert all(r["pass"] for r in compare(result(), candidate))


def test_cross_only_accuracy_and_rss():
    candidate = result()
    candidate["performance"]["all"]["texts_per_second"] = 1
    candidate["pii"]["seconds"] = 100
    candidate["accuracy"]["per_language"]["en"]["f1"] = 0
    candidate["resources"].update(peak_rss_bytes=1100, disk_bytes=999)
    assert all(r["pass"] for r in compare(result(), candidate, "cross"))
    candidate["resources"]["peak_rss_bytes"] = 1101
    assert not all(r["pass"] for r in compare(result(), candidate, "cross"))
    candidate = result()
    candidate["accuracy"]["overall"]["f1"] = .79
    assert not all(r["pass"] for r in compare(result(), candidate, "cross"))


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
        compare(result(), candidate)


def test_cli_red_candidate(tmp_path):
    baseline = tmp_path / "baseline.json"
    candidate = tmp_path / "candidate.json"
    baseline.write_text(json.dumps(result()))
    worse = result()
    worse["accuracy"]["overall"]["f1"] = .1
    candidate.write_text(json.dumps(worse))
    run = subprocess.run([sys.executable, str(Path(__file__).with_name("gates.py")), "--baseline", str(baseline), "--candidate", str(candidate)],
                         capture_output=True, text=True)
    assert run.returncode == 1
    assert "FAIL" in run.stdout
