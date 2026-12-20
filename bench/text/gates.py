#!/usr/bin/env python3
"""Validate bench/text/gates.json and evaluate candidate benchmark results.

CLI and library modeled on bench/ner/gates.py. Supports embed, catalogue,
match, extract, dedupe, semantic_types, imputation, and e2e gate entries.
"""
import argparse
import json
import math
import sys
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_GATES_PATH = REPO_ROOT / "bench" / "text" / "gates.json"

KNOWN_TASKS = frozenset({
    "embed",
    "catalogue",
    "match",
    "extract",
    "dedupe",
    "semantic_types",
    "imputation",
    "e2e",
})

# Metrics bounded in [0, 1].
UNIT_INTERVAL_SUFFIXES = (
    ".auc",
    ".f1",
    ".precision",
    ".recall",
    ".recall_at_1",
    ".recall_at_5",
    ".recall_at_10",
    ".recall_at_50",
    ".accuracy",
    ".top1_accuracy",
    ".top_1_accuracy",
    ".false_accept_rate",
    ".far",
    ".rate",
    "_precision_min",
    "_recall_min",
    "_f1_min",
    "_agreement_min",
    "_f1_max_drop_per_language",
    "_max_drop",
)

# Descriptive string metadata keys allowed inside a floors object (e.g. text_dedupe.floors.scope).
FLOOR_METADATA_KEYS = frozenset({"scope", "note", "notes", "description", "derivation"})

# Metrics where smaller values are better (<= floor/budget).
UPPER_BOUND_SUFFIXES = (
    ".false_accept_rate",
    ".far",
    ".max_drop",
    ".elapsed_s",
    ".elapsed_seconds",
    ".seconds",
    ".p50_ms",
    ".p95_ms",
    ".p99_ms",
    ".rss_bytes",
    ".peak_rss_bytes",
    ".temp_disk_bytes",
    ".disk_bytes",
    ".download_bytes",
    ".max_abs_delta",
    ".hf_score_gap_max",
    "_max_drop",
    "_max_drop_per_language",
    "_max_error",
    "_bytes",
    "_seconds",
    "_s",
    "_ms",
)

PARITY_KEYS_LOWER_BOUND = (
    "fp32_cosine_min",
    "q8_cosine_min",
    "batch_cosine_min",
    "span_f1_min",
    "q8_prediction_agreement_min",
)
PARITY_KEYS_UPPER_BOUND = (
    "q8_recall_at_10_max_drop",
    "hf_score_gap_max",
    "max_abs_delta",
    "span_f1_max_drop",
    "fp32_probability_max_error",
    "q8_heldout_f1_max_drop_per_language",
)
PARITY_KEYS_BOOL = (
    "fp32_decoded_spans_identical",
)


def infer_task(entry_name: str, entry: dict[str, Any]) -> str:
    """Infer the logical task category from explicit metadata or entry name."""
    explicit = entry.get("task")
    if isinstance(explicit, str) and explicit in KNOWN_TASKS:
        return explicit
    name = entry_name.lower()
    for token, task in (
        ("catalogue", "catalogue"),
        ("map_to_catalogue", "catalogue"),
        ("dedupe", "dedupe"),
        ("extract", "extract"),
        ("match", "match"),
        ("semantic_type", "semantic_types"),
        ("imput", "imputation"),
        ("e2e", "e2e"),
        ("embed", "embed"),
    ):
        if token in name:
            return task
    return "e2e"


def _is_valid_number(value: Any) -> bool:
    return (
        not isinstance(value, bool)
        and isinstance(value, (int, float))
        and math.isfinite(value)
    )


def _is_unit_interval_metric(metric: str) -> bool:
    lower = metric.lower()
    if lower in (
        "auc",
        "f1",
        "precision",
        "recall",
        "accuracy",
        "top1_accuracy",
        "far",
        "false_accept_rate",
        "pair_precision_min",
        "pair_recall_min",
        "q8_prediction_agreement_min",
        "q8_heldout_f1_max_drop_per_language",
    ):
        return True
    if lower.startswith("exact_f1_min."):
        return True
    return lower.endswith(UNIT_INTERVAL_SUFFIXES)


def _default_direction(metric: str, entry: dict[str, Any]) -> str:
    directions = entry.get("directions")
    if isinstance(directions, dict) and metric in directions:
        return directions[metric]
    lower = metric.lower()
    if lower.endswith(UPPER_BOUND_SUFFIXES) or lower in (
        "false_accept_rate",
        "far",
        "elapsed_s",
        "seconds",
        "peak_rss_bytes",
        "temp_disk_bytes",
    ):
        return "<="
    return ">="


def _validate_metric_number(metric: str, value: Any, *, label: str, allow_negative: bool = False) -> str | None:
    if not _is_valid_number(value):
        return f"{label}: metric '{metric}' must be a finite number (got {value!r})"
    if not allow_negative and value < 0:
        return f"{label}: metric '{metric}' must be non-negative (got {value!r})"
    if _is_unit_interval_metric(metric) and not (0.0 <= value <= 1.0):
        return f"{label}: unit-interval metric '{metric}' outside [0, 1] (got {value!r})"
    return None


def validate_gates(gates_doc: Any) -> list[str]:
    """Return a list of schema validation errors (empty when valid)."""
    errors: list[str] = []
    if not isinstance(gates_doc, dict) or not gates_doc:
        return ["gates document must be a non-empty JSON object"]

    for entry_name, entry in gates_doc.items():
        if not isinstance(entry_name, str) or not entry_name.strip():
            errors.append(f"invalid entry key: {entry_name!r}")
            continue
        if not isinstance(entry, dict):
            errors.append(f"{entry_name}: entry must be an object")
            continue

        explicit_task = entry.get("task")
        if explicit_task is not None and explicit_task not in KNOWN_TASKS:
            errors.append(
                f"{entry_name}: unknown task {explicit_task!r} "
                f"(expected one of {sorted(KNOWN_TASKS)})"
            )

        floors = entry.get("floors")
        exact_f1_min = entry.get("exact_f1_min")
        numeric_floor_count = 0

        if floors is not None:
            if not isinstance(floors, dict) or not floors:
                errors.append(f"{entry_name}: 'floors' must be a non-empty object")
            else:
                for metric, value in floors.items():
                    if not isinstance(metric, str) or not metric.strip():
                        errors.append(f"{entry_name}: invalid floor metric name {metric!r}")
                        continue
                    if metric in FLOOR_METADATA_KEYS:
                        if not isinstance(value, str) or not value.strip():
                            errors.append(f"{entry_name}.floors: metadata '{metric}' must be a non-empty string")
                        continue
                    err = _validate_metric_number(metric, value, label=f"{entry_name}.floors")
                    if err:
                        errors.append(err)
                    else:
                        numeric_floor_count += 1
                if numeric_floor_count == 0 and not isinstance(exact_f1_min, dict):
                    errors.append(f"{entry_name}: 'floors' must contain at least one numeric metric")

        if exact_f1_min is not None:
            if not isinstance(exact_f1_min, dict) or not exact_f1_min:
                errors.append(f"{entry_name}: 'exact_f1_min' must be a non-empty object")
            else:
                for lang, value in exact_f1_min.items():
                    if not isinstance(lang, str) or not lang.strip():
                        errors.append(f"{entry_name}.exact_f1_min: invalid language key {lang!r}")
                        continue
                    err = _validate_metric_number(
                        f"exact_f1_min.{lang}", value, label=f"{entry_name}.exact_f1_min"
                    )
                    if err:
                        errors.append(err)
                    else:
                        numeric_floor_count += 1

        if floors is None and exact_f1_min is None:
            errors.append(f"{entry_name}: 'floors' or 'exact_f1_min' must be a non-empty object")

        if "threshold" in entry and entry["threshold"] is not None:
            err = _validate_metric_number("threshold", entry["threshold"], label=entry_name)
            if err:
                errors.append(err)
            elif not (0.0 <= entry["threshold"] <= 1.0):
                errors.append(f"{entry_name}: 'threshold' outside [0, 1] (got {entry['threshold']!r})")

        directions = entry.get("directions")
        if directions is not None:
            if not isinstance(directions, dict):
                errors.append(f"{entry_name}: 'directions' must be an object")
            else:
                for metric, direction in directions.items():
                    if direction not in (">=", "<="):
                        errors.append(
                            f"{entry_name}.directions: '{metric}' must be '>=' or '<=' "
                            f"(got {direction!r})"
                        )

        for key in PARITY_KEYS_LOWER_BOUND + PARITY_KEYS_UPPER_BOUND:
            if key in entry:
                err = _validate_metric_number(key, entry[key], label=entry_name)
                if err:
                    errors.append(err)
                elif key.endswith("cosine_min") and not (0.0 <= entry[key] <= 1.0):
                    errors.append(f"{entry_name}: '{key}' outside [0, 1] (got {entry[key]!r})")
        for key in PARITY_KEYS_BOOL:
            if key in entry and not isinstance(entry[key], bool):
                errors.append(f"{entry_name}: '{key}' must be a boolean (got {entry[key]!r})")

        parity = entry.get("parity")
        if parity is not None:
            if not isinstance(parity, dict):
                errors.append(f"{entry_name}: 'parity' must be an object")
            else:
                for key, value in parity.items():
                    if key in PARITY_KEYS_LOWER_BOUND + PARITY_KEYS_UPPER_BOUND:
                        err = _validate_metric_number(key, value, label=f"{entry_name}.parity")
                        if err:
                            errors.append(err)
                        elif key.endswith("cosine_min") and not (0.0 <= value <= 1.0):
                            errors.append(f"{entry_name}.parity: '{key}' outside [0, 1] (got {value!r})")
                    elif key in PARITY_KEYS_BOOL and not isinstance(value, bool):
                        errors.append(f"{entry_name}.parity: '{key}' must be a boolean (got {value!r})")

        budgets = entry.get("benchmark_budgets")
        if budgets is not None:
            if not isinstance(budgets, dict) or not budgets:
                errors.append(f"{entry_name}: 'benchmark_budgets' must be a non-empty object")
            else:
                for metric, value in budgets.items():
                    err = _validate_metric_number(metric, value, label=f"{entry_name}.benchmark_budgets")
                    if err:
                        errors.append(err)

        paired = entry.get("paired_improvement")
        if paired is not None:
            if not isinstance(paired, dict):
                errors.append(f"{entry_name}: 'paired_improvement' must be an object")
            elif not isinstance(paired.get("metric"), str) or not paired["metric"].strip():
                errors.append(f"{entry_name}.paired_improvement: 'metric' must be a non-empty string")

    return errors


def require_valid_gates(gates_doc: Any) -> dict[str, dict[str, Any]]:
    errors = validate_gates(gates_doc)
    if errors:
        raise ValueError("Invalid gates.json:\n- " + "\n- ".join(errors))
    return gates_doc


def _flatten_numeric(obj: dict[str, Any], prefix: str = "") -> dict[str, float]:
    flat: dict[str, float] = {}
    for key, value in obj.items():
        if not isinstance(key, str):
            continue
        full = f"{prefix}.{key}" if prefix else key
        if isinstance(value, dict):
            flat.update(_flatten_numeric(value, full))
        elif _is_valid_number(value):
            flat[full] = float(value)
    return flat


def _extract_entry_metrics(
    candidate: dict[str, Any],
    entry_name: str,
    entry: dict[str, Any],
    *,
    backend: str = "f32",
    model_key: str | None = None,
) -> dict[str, Any]:
    """Extract raw metric values for an entry across known result JSON schemas."""
    values: dict[str, Any] = {}

    # Layout 1: granite-heldout5.json {"floors": [{"entry": ..., "metric": ..., "result": ...}]}
    floors_list = candidate.get("floors")
    if isinstance(floors_list, list):
        for item in floors_list:
            if not isinstance(item, dict):
                continue
            item_entry = item.get("entry")
            metric = item.get("metric")
            if item_entry == entry_name and isinstance(metric, str):
                if "result" in item:
                    values[metric] = item["result"]
                elif "value" in item:
                    values[metric] = item["value"]
        if values:
            return values

    # Layout 2: embed-heldout2.json {"models": {"small": {"floors": {"m": {"backends": {"f32": {"value": ...}}}}}}}
    models = candidate.get("models")
    if isinstance(models, dict) and models:
        selected_key = model_key
        if selected_key is None:
            if entry_name in models:
                selected_key = entry_name
            elif isinstance(entry.get("model"), str) and entry["model"] in models:
                selected_key = entry["model"]
            elif len(models) == 1:
                selected_key = next(iter(models))
        if selected_key is not None and selected_key in models:
            model_doc = models[selected_key]
            model_floors = model_doc.get("floors") if isinstance(model_doc, dict) else None
            if isinstance(model_floors, dict):
                for metric, detail in model_floors.items():
                    if not isinstance(detail, dict):
                        continue
                    backends = detail.get("backends")
                    if isinstance(backends, dict) and backend in backends:
                        bval = backends[backend]
                        if isinstance(bval, dict) and "value" in bval:
                            values[metric] = bval["value"]
                if values:
                    return values

    # Layout 3: {"entries": {entry_name: {"metrics": {...}}}} or {"metrics": {...}} or flat/nested dict
    entries_map = candidate.get("entries")
    if isinstance(entries_map, dict) and isinstance(entries_map.get(entry_name), dict):
        scoped = entries_map[entry_name]
    else:
        scoped = candidate

    if isinstance(scoped.get("metrics"), dict):
        raw_metrics = scoped["metrics"]
        for key, value in raw_metrics.items():
            if isinstance(value, dict):
                values.update({f"{key}.{k}": v for k, v in _flatten_numeric(value).items()})
            else:
                values[key] = value
        return values

    # Layout 4: direct flat or nested metric keys (preserve invalid non-numeric values on floor keys)
    for key, value in scoped.items():
        if key in ("schema_version", "entry", "task", "parity", "benchmark_budgets", "budgets", "metadata"):
            continue
        if isinstance(value, dict):
            # Walk recursively while preserving leaf values directly for validation.
            stack = [(key, value)]
            while stack:
                cur_prefix, cur_dict = stack.pop()
                for sub_k, sub_v in cur_dict.items():
                    full_k = f"{cur_prefix}.{sub_k}"
                    if isinstance(sub_v, dict):
                        stack.append((full_k, sub_v))
                    else:
                        values[full_k] = sub_v
        else:
            values[key] = value
    return values


def _extract_section(candidate: dict[str, Any], entry_name: str, key: str) -> dict[str, Any]:
    entries_map = candidate.get("entries")
    if isinstance(entries_map, dict) and isinstance(entries_map.get(entry_name), dict):
        section = entries_map[entry_name].get(key)
        if isinstance(section, dict):
            return section
    section = candidate.get(key)
    return section if isinstance(section, dict) else {}


def _check_metric(kind: str, metric: str, value: Any, limit: float, rule: str) -> dict[str, Any]:
    if not _is_valid_number(value):
        raise ValueError(f"Invalid candidate value for {kind} '{metric}': {value!r}")
    if _is_unit_interval_metric(metric) and not (0.0 <= value <= 1.0):
        raise ValueError(f"Candidate unit-interval metric '{metric}' outside [0, 1]: {value!r}")
    if rule == ">=":
        passed = float(value) >= float(limit)
    elif rule == ">":
        passed = float(value) > float(limit)
    elif rule == "<=":
        passed = float(value) <= float(limit)
    else:
        raise ValueError(f"Unsupported rule {rule!r} for metric '{metric}'")
    return {
        "kind": kind,
        "metric": metric,
        "value": float(value),
        "limit": float(limit),
        "rule": rule,
        "pass": passed,
        "status": "PASS" if passed else "FAIL",
    }


def _build_verdict(
    entry_name: str,
    task: str,
    platform_mode: str,
    checks: list[dict[str, Any]],
) -> dict[str, Any]:
    passed_count = sum(1 for c in checks if c["status"] == "PASS")
    failed_count = sum(1 for c in checks if c["status"] == "FAIL")
    skipped_count = sum(1 for c in checks if c["status"] == "SKIP")
    overall_pass = failed_count == 0 and passed_count > 0
    return {
        "schema_version": 1,
        "entry": entry_name,
        "task": task,
        "platform_mode": platform_mode,
        "verdict": "PASS" if overall_pass else "FAIL",
        "passed": overall_pass,
        "summary": {
            "total": len(checks),
            "passed": passed_count,
            "failed": failed_count,
            "skipped": skipped_count,
        },
        "checks": checks,
    }


def _extract_entry_floors(entry: dict[str, Any]) -> dict[str, float]:
    """Collect numeric floor requirements from either 'floors' or 'exact_f1_min'."""
    result: dict[str, float] = {}
    floors = entry.get("floors")
    if isinstance(floors, dict):
        for metric, value in floors.items():
            if metric in FLOOR_METADATA_KEYS:
                continue
            result[metric] = float(value)
    exact_f1_min = entry.get("exact_f1_min")
    if isinstance(exact_f1_min, dict):
        for lang, value in exact_f1_min.items():
            result[f"exact_f1_min.{lang}"] = float(value)
    return result


def _check_bool(kind: str, metric: str, value: Any, expected: bool) -> dict[str, Any]:
    if not isinstance(value, bool):
        raise ValueError(f"Invalid candidate boolean for {kind} '{metric}': {value!r}")
    passed = value is expected
    return {
        "kind": kind,
        "metric": metric,
        "value": value,
        "limit": expected,
        "rule": "==",
        "pass": passed,
        "status": "PASS" if passed else "FAIL",
    }


def evaluate_entry(
    gates_doc: dict[str, Any],
    entry_name: str,
    candidate: dict[str, Any],
    *,
    baseline: dict[str, Any] | None = None,
    backend: str = "f32",
    model_key: str | None = None,
    platform_mode: str = "same",
    allow_missing: bool = False,
    strict_parity: bool = False,
) -> dict[str, Any]:
    """Evaluate a candidate result JSON against one entry in gates.json."""
    if platform_mode not in ("same", "cross"):
        raise ValueError(f"Unknown platform mode: {platform_mode!r}")
    require_valid_gates(gates_doc)
    if entry_name not in gates_doc:
        raise ValueError(f"Unknown gate entry {entry_name!r}; available: {sorted(gates_doc)}")
    if not isinstance(candidate, dict):
        raise ValueError("Candidate result must be a JSON object")

    entry = gates_doc[entry_name]
    task = infer_task(entry_name, entry)
    values = _extract_entry_metrics(candidate, entry_name, entry, backend=backend, model_key=model_key)
    # Alias exact_f1.<lang> candidate dicts into exact_f1_min.<lang> when present.
    exact_f1 = candidate.get("exact_f1")
    if isinstance(exact_f1, dict):
        for lang, val in exact_f1.items():
            values.setdefault(f"exact_f1_min.{lang}", val)
    checks: list[dict[str, Any]] = []

    for metric, limit in sorted(_extract_entry_floors(entry).items()):
        direction = _default_direction(metric, entry)
        if metric not in values:
            if allow_missing:
                checks.append({
                    "kind": "floor",
                    "metric": metric,
                    "value": None,
                    "limit": float(limit),
                    "rule": direction,
                    "pass": True,
                    "status": "SKIP",
                })
                continue
            raise ValueError(f"Missing candidate metric for {entry_name}: {metric}")
        checks.append(_check_metric("floor", metric, values[metric], float(limit), direction))

    # Optional parity gates
    parity_specs: dict[str, tuple[float, str]] = {}
    parity_bool_specs: dict[str, bool] = {}
    for key in PARITY_KEYS_LOWER_BOUND:
        if key in entry:
            parity_specs[key] = (float(entry[key]), ">=")
    for key in PARITY_KEYS_UPPER_BOUND:
        if key in entry:
            parity_specs[key] = (float(entry[key]), "<=")
    for key in PARITY_KEYS_BOOL:
        if key in entry:
            parity_bool_specs[key] = bool(entry[key])
    parity_obj = entry.get("parity")
    if isinstance(parity_obj, dict):
        for key in PARITY_KEYS_LOWER_BOUND:
            if key in parity_obj:
                parity_specs[key] = (float(parity_obj[key]), ">=")
        for key in PARITY_KEYS_UPPER_BOUND:
            if key in parity_obj:
                parity_specs[key] = (float(parity_obj[key]), "<=")
        for key in PARITY_KEYS_BOOL:
            if key in parity_obj:
                parity_bool_specs[key] = bool(parity_obj[key])

    cand_parity = _extract_section(candidate, entry_name, "parity")
    for key, (limit, rule) in sorted(parity_specs.items()):
        if key in cand_parity:
            checks.append(_check_metric("parity", f"parity.{key}", cand_parity[key], limit, rule))
        elif key in values:
            checks.append(_check_metric("parity", f"parity.{key}", values[key], limit, rule))
        elif strict_parity:
            raise ValueError(f"Missing candidate parity metric for {entry_name}: {key}")
    for key, expected in sorted(parity_bool_specs.items()):
        if key in cand_parity:
            checks.append(_check_bool("parity", f"parity.{key}", cand_parity[key], expected))
        elif key in values:
            checks.append(_check_bool("parity", f"parity.{key}", values[key], expected))
        elif strict_parity:
            raise ValueError(f"Missing candidate parity metric for {entry_name}: {key}")

    # Optional benchmark budgets (upper bounds; enforced in same-platform mode unless supplied in cross mode)
    budgets = entry.get("benchmark_budgets")
    if isinstance(budgets, dict) and platform_mode == "same":
        cand_budgets = _extract_section(candidate, entry_name, "benchmark_budgets")
        if not cand_budgets:
            cand_budgets = _extract_section(candidate, entry_name, "budgets")
        for metric, limit in sorted(budgets.items()):
            if metric in cand_budgets:
                checks.append(_check_metric("budget", f"budget.{metric}", cand_budgets[metric], float(limit), "<="))
            elif metric in values:
                checks.append(_check_metric("budget", f"budget.{metric}", values[metric], float(limit), "<="))
            elif allow_missing:
                checks.append({
                    "kind": "budget",
                    "metric": f"budget.{metric}",
                    "value": None,
                    "limit": float(limit),
                    "rule": "<=",
                    "pass": True,
                    "status": "SKIP",
                })
            else:
                raise ValueError(f"Missing candidate budget metric for {entry_name}: {metric}")

    # Optional paired improvement rule when baseline is provided
    paired = entry.get("paired_improvement")
    if isinstance(paired, dict) and baseline is not None:
        metric = paired["metric"]
        base_values = _extract_entry_metrics(baseline, entry_name, entry, backend=backend, model_key=model_key)
        if metric not in values:
            raise ValueError(f"Missing candidate metric for paired_improvement: {metric}")
        if metric not in base_values:
            raise ValueError(f"Missing baseline metric for paired_improvement: {metric}")
        if not _is_valid_number(base_values[metric]):
            raise ValueError(f"Invalid baseline value for paired_improvement '{metric}': {base_values[metric]!r}")
        checks.append(_check_metric("paired", f"paired.{metric}", values[metric], float(base_values[metric]), ">"))

    return _build_verdict(entry_name, task, platform_mode, checks)


def evaluate_all(
    gates_doc: dict[str, Any],
    candidate: dict[str, Any],
    *,
    baseline: dict[str, Any] | None = None,
    backend: str = "f32",
    model_key: str | None = None,
    platform_mode: str = "same",
    allow_missing: bool = False,
    strict_parity: bool = False,
) -> dict[str, Any]:
    """Evaluate every entry referenced in a multi-entry candidate JSON (e.g. floors list)."""
    require_valid_gates(gates_doc)
    entry_names: list[str] = []
    if isinstance(candidate.get("floors"), list):
        for item in candidate["floors"]:
            if isinstance(item, dict) and isinstance(item.get("entry"), str):
                name = item["entry"]
                if name not in entry_names:
                    entry_names.append(name)
    elif isinstance(candidate.get("entries"), dict):
        entry_names = [k for k in candidate["entries"] if k in gates_doc]

    if not entry_names:
        raise ValueError("Cannot infer gate entry from candidate JSON; pass --entry")

    verdicts = [
        evaluate_entry(
            gates_doc,
            name,
            candidate,
            baseline=baseline,
            backend=backend,
            model_key=model_key,
            platform_mode=platform_mode,
            allow_missing=allow_missing,
            strict_parity=strict_parity,
        )
        for name in entry_names
    ]
    all_checks = [
        dict(check, entry=v["entry"])
        for v in verdicts
        for check in v["checks"]
    ]
    passed_count = sum(1 for c in all_checks if c["status"] == "PASS")
    failed_count = sum(1 for c in all_checks if c["status"] == "FAIL")
    skipped_count = sum(1 for c in all_checks if c["status"] == "SKIP")
    overall_pass = all(v["passed"] for v in verdicts)
    return {
        "schema_version": 1,
        "entries": entry_names,
        "platform_mode": platform_mode,
        "verdict": "PASS" if overall_pass else "FAIL",
        "passed": overall_pass,
        "summary": {
            "total": len(all_checks),
            "passed": passed_count,
            "failed": failed_count,
            "skipped": skipped_count,
        },
        "results": verdicts,
    }


def _iter_rows(verdict: dict[str, Any]) -> list[tuple[str, dict[str, Any]]]:
    if "results" in verdict:
        return [(r["entry"], c) for r in verdict["results"] for c in r["checks"]]
    return [(verdict["entry"], c) for c in verdict["checks"]]


def _fmt_value(value: Any) -> str:
    if value is None:
        return "-"
    if isinstance(value, bool):
        return str(value).lower()
    return f"{value:.6g}"


def format_table(verdict: dict[str, Any]) -> str:
    lines = [
        f"{'entry':28} {'kind':7} {'metric':42} {'value':>12} {'limit':>12} {'rule':>4} status",
    ]
    for entry, row in _iter_rows(verdict):
        lines.append(
            f"{entry:28} {row['kind']:7} {row['metric']:42} {_fmt_value(row['value']):>12} "
            f"{_fmt_value(row['limit']):>12} {row['rule']:>4} {row['status']}"
        )
    s = verdict["summary"]
    lines.append(
        f"VERDICT: {verdict['verdict']} "
        f"({s['passed']}/{s['total']} passed, {s['failed']} failed, {s['skipped']} skipped)"
    )
    return "\n".join(lines)


def format_markdown(verdict: dict[str, Any]) -> str:
    s = verdict["summary"]
    lines = [
        f"### Text Benchmark Gates: {verdict['verdict']}",
        "",
        f"Summary: **{s['passed']}/{s['total']} passed**, {s['failed']} failed, {s['skipped']} skipped (`platform_mode={verdict['platform_mode']}`).",
        "",
        "| Entry | Kind | Metric | Value | Limit | Rule | Status |",
        "|---|---|---|---:|---:|---|---|",
    ]
    for entry, row in _iter_rows(verdict):
        lines.append(
            f"| `{entry}` | {row['kind']} | `{row['metric']}` | {_fmt_value(row['value'])} | "
            f"{_fmt_value(row['limit'])} | `{row['rule']}` | **{row['status']}** |"
        )
    return "\n".join(lines)


def _load_json(path: Path) -> Any:
    return json.loads(path.read_text(encoding="utf-8"))


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gates", type=Path, default=DEFAULT_GATES_PATH, help="Path to gates.json")
    parser.add_argument("--validate-only", action="store_true", help="Only validate gates.json schema")
    parser.add_argument("--entry", help="Gate entry name in gates.json")
    parser.add_argument("--candidate", type=Path, help="Candidate benchmark result JSON")
    parser.add_argument("--baseline", type=Path, help="Optional baseline JSON for paired_improvement")
    parser.add_argument("--backend", default="f32", help="Backend key for multi-backend result JSONs")
    parser.add_argument("--model-key", default=None, help="Model key for models.* result JSONs")
    parser.add_argument("--platform-mode", choices=("same", "cross"), default="same")
    parser.add_argument("--allow-missing", action="store_true", help="Mark missing floors/budgets SKIP instead of error")
    parser.add_argument("--strict-parity", action="store_true", help="Fail if parity metrics are absent")
    parser.add_argument("--format", choices=("table", "json", "markdown"), default="table")
    parser.add_argument("--out", type=Path, default=None, help="Optional path to write formatted output")
    args = parser.parse_args(argv)

    try:
        gates_doc = require_valid_gates(_load_json(args.gates))
    except (OSError, ValueError) as exc:
        print(f"Invalid gates file: {exc}", file=sys.stderr)
        return 2

    if args.validate_only:
        summary = {
            "valid": True,
            "entries": {name: infer_task(name, entry) for name, entry in sorted(gates_doc.items())},
            "count": len(gates_doc),
        }
        if args.format == "json":
            output = json.dumps(summary, indent=2, sort_keys=True)
        elif args.format == "markdown":
            lines = ["### Text Gates Schema Validation: PASS", "", "| Entry | Task | Floors |", "|---|---|---:|"]
            for name in sorted(gates_doc):
                lines.append(f"| `{name}` | {infer_task(name, gates_doc[name])} | {len(_extract_entry_floors(gates_doc[name]))} |")
            output = "\n".join(lines)
        else:
            output = f"VALID: {len(gates_doc)} entries in {args.gates}"
        if args.out:
            args.out.parent.mkdir(parents=True, exist_ok=True)
            args.out.write_text(output + "\n", encoding="utf-8")
        print(output)
        return 0

    if args.candidate is None:
        parser.error("--candidate is required unless --validate-only is set")

    try:
        candidate = _load_json(args.candidate)
        baseline = _load_json(args.baseline) if args.baseline else None
        if args.entry:
            verdict = evaluate_entry(
                gates_doc,
                args.entry,
                candidate,
                baseline=baseline,
                backend=args.backend,
                model_key=args.model_key,
                platform_mode=args.platform_mode,
                allow_missing=args.allow_missing,
                strict_parity=args.strict_parity,
            )
        else:
            verdict = evaluate_all(
                gates_doc,
                candidate,
                baseline=baseline,
                backend=args.backend,
                model_key=args.model_key,
                platform_mode=args.platform_mode,
                allow_missing=args.allow_missing,
                strict_parity=args.strict_parity,
            )
    except (OSError, ValueError) as exc:
        print(f"Invalid evaluation: {exc}", file=sys.stderr)
        return 2

    if args.format == "json":
        output = json.dumps(verdict, indent=2, sort_keys=True)
    elif args.format == "markdown":
        output = format_markdown(verdict)
    else:
        output = format_table(verdict)

    if args.out:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(output + "\n", encoding="utf-8")
    print(output)
    return 0 if verdict["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
