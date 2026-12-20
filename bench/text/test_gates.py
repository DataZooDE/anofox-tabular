"""Unit tests for bench/text/gates.py."""
import json
import subprocess
import sys
from pathlib import Path

import pytest

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from gates import (  # noqa: E402
    DEFAULT_GATES_PATH,
    evaluate_all,
    evaluate_entry,
    format_markdown,
    infer_task,
    validate_gates,
)


def synthetic_gates():
    return {
        "text_embed": {
            "task": "embed",
            "floors": {"materials.all.recall_at_10": 0.90},
            "fp32_cosine_min": 0.999,
            "paired_improvement": {"metric": "materials.all.recall_at_10"},
        },
        "text_map_to_catalogue": {
            "task": "catalogue",
            "floors": {
                "materials.top1_accuracy": 0.85,
                "materials.false_accept_rate": 0.05,
            },
        },
        "text_match": {
            "task": "match",
            "floors": {"pairs.all.auc": 0.95},
            "parity": {"max_abs_delta": 0.001},
        },
        "text_extract": {
            "task": "extract",
            "floors": {"spans.all.f1": 0.80},
            "parity": {"span_f1_max_drop": 0.01},
        },
        "text_dedupe_clusters": {
            "task": "dedupe",
            "floors": {
                "vendors.DE.precision": 0.95,
                "vendors.DE.recall": 0.85,
            },
            "benchmark_budgets": {
                "elapsed_s": 600,
                "temp_disk_bytes": 1_000_000_000,
            },
        },
        "text_e2e_imputation": {
            "task": "imputation",
            "floors": {"category.accuracy": 0.80},
        },
    }


def test_real_gates_json_is_valid():
    gates_doc = json.loads(DEFAULT_GATES_PATH.read_text(encoding="utf-8"))
    assert validate_gates(gates_doc) == []
    assert infer_task("text_embed_granite", gates_doc["text_embed_granite"]) == "embed"
    assert infer_task("text_map_to_catalogue_h5", gates_doc["text_map_to_catalogue_h5"]) == "catalogue"


def test_real_granite_heldout5_passes():
    gates_doc = json.loads(DEFAULT_GATES_PATH.read_text(encoding="utf-8"))
    candidate = json.loads((HERE / "granite-heldout5.json").read_text(encoding="utf-8"))
    verdict = evaluate_all(gates_doc, candidate)
    assert verdict["verdict"] == "PASS"
    assert verdict["passed"] is True
    assert verdict["summary"]["failed"] == 0
    assert verdict["entries"] == ["text_embed_granite_h5", "text_map_to_catalogue_h5"]


def test_real_embed_heldout2_fails_as_recorded():
    gates_doc = json.loads(DEFAULT_GATES_PATH.read_text(encoding="utf-8"))
    candidate = json.loads((HERE / "embed-heldout2.json").read_text(encoding="utf-8"))
    verdict = evaluate_entry(
        gates_doc,
        "text_embed",
        candidate,
        model_key="small",
        backend="f32",
        allow_missing=True,
    )
    assert verdict["verdict"] == "FAIL"
    failed = {c["metric"] for c in verdict["checks"] if c["status"] == "FAIL"}
    assert "materials.DE_to_EN.recall_at_1" in failed or "materials.DE_to_EN.recall_at_10" in failed


@pytest.mark.parametrize("entry_name,expected_task", [
    ("text_embed", "embed"),
    ("text_map_to_catalogue", "catalogue"),
    ("text_match", "match"),
    ("text_extract", "extract"),
    ("text_dedupe_clusters", "dedupe"),
    ("text_e2e_imputation", "imputation"),
])
def test_validate_and_infer_all_task_types(entry_name, expected_task):
    gates = synthetic_gates()
    assert validate_gates(gates) == []
    assert infer_task(entry_name, gates[entry_name]) == expected_task


def test_upper_and_lower_bound_gates_and_budgets():
    gates = synthetic_gates()
    cat_pass = evaluate_entry(
        gates,
        "text_map_to_catalogue",
        {"metrics": {"materials.top1_accuracy": 0.85, "materials.false_accept_rate": 0.05}},
    )
    assert cat_pass["passed"] is True

    cat_fail = evaluate_entry(
        gates,
        "text_map_to_catalogue",
        {"metrics": {"materials.top1_accuracy": 0.90, "materials.false_accept_rate": 0.06}},
    )
    assert cat_fail["passed"] is False
    assert [c["metric"] for c in cat_fail["checks"] if not c["pass"]] == ["materials.false_accept_rate"]

    dedupe_fail = evaluate_entry(
        gates,
        "text_dedupe_clusters",
        {
            "metrics": {"vendors.DE.precision": 0.96, "vendors.DE.recall": 0.86},
            "benchmark_budgets": {"elapsed_s": 601, "temp_disk_bytes": 500},
        },
    )
    assert dedupe_fail["passed"] is False
    assert [c["metric"] for c in dedupe_fail["checks"] if not c["pass"]] == ["budget.elapsed_s"]

    # Cross-platform mode skips same-platform benchmark budgets.
    dedupe_cross = evaluate_entry(
        gates,
        "text_dedupe_clusters",
        {"metrics": {"vendors.DE.precision": 0.96, "vendors.DE.recall": 0.86}},
        platform_mode="cross",
    )
    assert dedupe_cross["passed"] is True


def test_parity_and_paired_improvement():
    gates = synthetic_gates()
    match_fail = evaluate_entry(
        gates,
        "text_match",
        {"metrics": {"pairs.all.auc": 0.97}, "parity": {"max_abs_delta": 0.002}},
        strict_parity=True,
    )
    assert match_fail["passed"] is False
    assert [c["metric"] for c in match_fail["checks"] if not c["pass"]] == ["parity.max_abs_delta"]

    with pytest.raises(ValueError, match="parity"):
        evaluate_entry(
            gates,
            "text_extract",
            {"metrics": {"spans.all.f1": 0.88}},
            strict_parity=True,
        )

    paired_pass = evaluate_entry(
        gates,
        "text_embed",
        {"metrics": {"materials.all.recall_at_10": 0.92}},
        baseline={"metrics": {"materials.all.recall_at_10": 0.91}},
    )
    assert paired_pass["passed"] is True

    paired_fail = evaluate_entry(
        gates,
        "text_embed",
        {"metrics": {"materials.all.recall_at_10": 0.91}},
        baseline={"metrics": {"materials.all.recall_at_10": 0.91}},
    )
    assert paired_fail["passed"] is False
    assert [c["metric"] for c in paired_fail["checks"] if not c["pass"]] == ["paired.materials.all.recall_at_10"]


def test_nested_candidate_layout_and_imputation():
    gates = synthetic_gates()
    verdict = evaluate_entry(
        gates,
        "text_e2e_imputation",
        {"category": {"accuracy": 0.84}},
    )
    assert verdict["passed"] is True
    md = format_markdown(verdict)
    assert "PASS" in md
    assert "`category.accuracy`" in md


@pytest.mark.parametrize("bad_gates", [
    {},
    {"x": "not-a-dict"},
    {"x": {"task": "bogus", "floors": {"a.f1": 0.5}}},
    {"x": {"floors": {}}},
    {"x": {"floors": {"a.f1": 1.2}}},
    {"x": {"floors": {"a.f1": float("nan")}}},
    {"x": {"floors": {"a.f1": True}}},
    {"x": {"floors": {"a.f1": 0.5}, "directions": {"a.f1": "=="}}},
    {"x": {"floors": {"a.f1": 0.5}, "benchmark_budgets": {"elapsed_s": -1}}},
])
def test_validate_gates_rejects_invalid_entries(bad_gates):
    assert validate_gates(bad_gates)


@pytest.mark.parametrize("bad_value", [float("nan"), float("inf"), True, "0.9", 1.5, -0.1])
def test_invalid_candidate_values_rejected(bad_value):
    gates = synthetic_gates()
    with pytest.raises(ValueError):
        evaluate_entry(gates, "text_e2e_imputation", {"metrics": {"category.accuracy": bad_value}})


def test_missing_metric_rejected_unless_allowed():
    gates = synthetic_gates()
    with pytest.raises(ValueError, match="Missing candidate metric"):
        evaluate_entry(gates, "text_dedupe_clusters", {"metrics": {"vendors.DE.precision": 0.96}})
    verdict = evaluate_entry(
        gates,
        "text_dedupe_clusters",
        {"metrics": {"vendors.DE.precision": 0.96}},
        allow_missing=True,
    )
    assert verdict["passed"] is True
    assert verdict["summary"]["skipped"] == 3


def test_cli_validate_and_evaluate_formats(tmp_path):
    script = str(HERE / "gates.py")
    val_run = subprocess.run(
        [sys.executable, script, "--validate-only", "--format", "json"],
        capture_output=True,
        text=True,
    )
    assert val_run.returncode == 0
    payload = json.loads(val_run.stdout)
    assert payload["valid"] is True
    assert "text_embed_granite_h5" in payload["entries"]

    gates_file = tmp_path / "gates.json"
    cand_file = tmp_path / "cand.json"
    out_md = tmp_path / "verdict.md"
    gates_file.write_text(json.dumps(synthetic_gates()), encoding="utf-8")
    cand_file.write_text(json.dumps({"metrics": {"category.accuracy": 0.72}}), encoding="utf-8")

    fail_run = subprocess.run(
        [
            sys.executable,
            script,
            "--gates",
            str(gates_file),
            "--entry",
            "text_e2e_imputation",
            "--candidate",
            str(cand_file),
            "--format",
            "markdown",
            "--out",
            str(out_md),
        ],
        capture_output=True,
        text=True,
    )
    assert fail_run.returncode == 1
    assert out_md.exists()
    assert "FAIL" in out_md.read_text(encoding="utf-8")

    json_run = subprocess.run(
        [
            sys.executable,
            script,
            "--gates",
            str(gates_file),
            "--entry",
            "text_e2e_imputation",
            "--candidate",
            str(cand_file),
            "--format",
            "json",
        ],
        capture_output=True,
        text=True,
    )
    assert json_run.returncode == 1
    parsed = json.loads(json_run.stdout)
    assert parsed["verdict"] == "FAIL"
    assert parsed["summary"]["failed"] == 1


def test_real_extract_and_dedupe_gate_schemas():
    real_shapes = {
        "text_extract": {
            "exact_f1_min": {"DE": 0.78, "EN": 0.9},
            "fp32_decoded_spans_identical": True,
            "fp32_probability_max_error": 0.0001,
            "q8_heldout_f1_max_drop_per_language": 0.01,
            "q8_prediction_agreement_min": 0.98,
            "source": "validation only; exact F1 minus 0.05, rounded down to hundredths",
            "threshold": 0.5,
        },
        "text_dedupe": {
            "floors": {
                "pair_precision_min": 0.95,
                "pair_recall_min": 0.85,
                "scope": "overall and separately EN and DE; final cluster membership",
            },
            "frozen": False,
            "threshold": None,
            "block_k_default": 10,
        },
    }
    assert validate_gates(real_shapes) == []
    assert infer_task("text_extract", real_shapes["text_extract"]) == "extract"
    assert infer_task("text_dedupe", real_shapes["text_dedupe"]) == "dedupe"

    extract_pass = evaluate_entry(
        real_shapes,
        "text_extract",
        {
            "exact_f1": {"DE": 0.81, "EN": 0.92},
            "parity": {
                "fp32_decoded_spans_identical": True,
                "fp32_probability_max_error": 0.00005,
                "q8_heldout_f1_max_drop_per_language": 0.005,
                "q8_prediction_agreement_min": 0.99,
            },
        },
        strict_parity=True,
    )
    assert extract_pass["passed"] is True
    assert "PASS" in format_markdown(extract_pass)

    extract_fail = evaluate_entry(
        real_shapes,
        "text_extract",
        {
            "exact_f1": {"DE": 0.81, "EN": 0.92},
            "parity": {
                "fp32_decoded_spans_identical": False,
                "fp32_probability_max_error": 0.00005,
                "q8_heldout_f1_max_drop_per_language": 0.005,
                "q8_prediction_agreement_min": 0.99,
            },
        },
        strict_parity=True,
    )
    assert extract_fail["passed"] is False
    assert [c["metric"] for c in extract_fail["checks"] if not c["pass"]] == [
        "parity.fp32_decoded_spans_identical"
    ]

    dedupe_pass = evaluate_entry(
        real_shapes,
        "text_dedupe",
        {"metrics": {"pair_precision_min": 0.96, "pair_recall_min": 0.88}},
    )
    assert dedupe_pass["passed"] is True

    dedupe_fail = evaluate_entry(
        real_shapes,
        "text_dedupe",
        {"metrics": {"pair_precision_min": 0.93, "pair_recall_min": 0.88}},
    )
    assert dedupe_fail["passed"] is False
    assert [c["metric"] for c in dedupe_fail["checks"] if not c["pass"]] == ["pair_precision_min"]


@pytest.mark.parametrize("bad_shape", [
    {"text_dedupe": {"floors": {"scope": "only metadata, no numeric floor"}}},
    {"text_dedupe": {"floors": {"pair_precision_min": 0.95, "scope": ""}}},
    {"text_extract": {"exact_f1_min": {}}},
    {"text_extract": {"exact_f1_min": {"DE": 1.2}}},
    {"text_extract": {"exact_f1_min": {"DE": 0.8}, "fp32_decoded_spans_identical": "yes"}},
    {"text_extract": {"exact_f1_min": {"DE": 0.8}, "threshold": 1.5}},
])
def test_validate_gates_rejects_malformed_extract_or_dedupe_shapes(bad_shape):
    assert validate_gates(bad_shape)
