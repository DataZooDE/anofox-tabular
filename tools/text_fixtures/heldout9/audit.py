#!/usr/bin/env python3
"""Independent disjointness and structural audit for test/data/text/dedupe_heldout9.

Uses NO extension or model scores. Fails immediately on any identity leakage,
truth contradiction, cluster distribution mismatch, or checksum failure.
"""
from __future__ import annotations

import argparse
import csv
import hashlib
import json
import re
import sys
import tempfile
from collections import Counter, defaultdict
from pathlib import Path
from typing import Any

import phonenumbers

sys.path.insert(0, str(Path(__file__).resolve().parent))
import exclusions  # noqa: E402

ROOT = Path(__file__).resolve().parents[3]
DATA = ROOT / "test" / "data" / "text" / "dedupe_heldout9"


def read_csv(path: Path) -> list[dict[str, str]]:
    with path.open(newline="", encoding="utf-8") as handle:
        return list(csv.DictReader(handle))


def sha256_bytes(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


def run_audit(check_sums: bool = False) -> dict[str, Any]:
    problems: list[str] = []

    required = [
        "customers.csv",
        "vendors.csv",
        "materials.csv",
        "truth.csv",
        "metadata.csv",
        "blocks.csv",
        "exclusions.csv",
        "manifest.json",
        "data-card.md",
    ]
    for fn in required:
        if not (DATA / fn).exists():
            problems.append(f"missing required file: {fn}")
    if problems:
        return {"status": "FAIL", "problems": problems}

    customers = read_csv(DATA / "customers.csv")
    vendors = read_csv(DATA / "vendors.csv")
    materials = read_csv(DATA / "materials.csv")
    truth = read_csv(DATA / "truth.csv")
    metadata = read_csv(DATA / "metadata.csv")
    blocks = read_csv(DATA / "blocks.csv")
    manifest = json.loads((DATA / "manifest.json").read_text(encoding="utf-8"))

    # 1. Row ID alignment and truth/metadata consistency
    all_record_rows = (
        [("customers", r) for r in customers]
        + [("vendors", r) for r in vendors]
        + [("materials", r) for r in materials]
    )
    record_ids = [r["row_id"] for _, r in all_record_rows]
    if len(record_ids) != len(set(record_ids)):
        problems.append("duplicate row_id across cohort CSVs")
    if len(record_ids) != 4980:
        problems.append(f"total row count {len(record_ids)} != 4980")

    truth_map = {r["row_id"]: r["entity_id"] for r in truth}
    meta_map = {r["row_id"]: r for r in metadata}
    block_map = {r["row_id"]: r for r in blocks}

    if len(truth) != len(set(truth_map)) or set(truth_map) != set(record_ids):
        problems.append("truth.csv row_id mismatch or duplicates")
    if len(metadata) != len(set(meta_map)) or set(meta_map) != set(record_ids):
        problems.append("metadata.csv row_id mismatch or duplicates")
    if len(blocks) != len(set(block_map)) or set(block_map) != set(record_ids):
        problems.append("blocks.csv row_id mismatch or duplicates")

    for cohort_name, r in all_record_rows:
        m = meta_map.get(r["row_id"])
        if m and m["cohort"] != cohort_name:
            problems.append(f"cohort mismatch for {r['row_id']}: {m['cohort']} vs {cohort_name}")

    # 2. Entity & cluster structure checks
    ent_meta: dict[str, list[dict[str, str]]] = defaultdict(list)
    for rid, eid in truth_map.items():
        ent_meta[eid].append(meta_map[rid])

    for eid, ms in ent_meta.items():
        cohorts = {m["cohort"] for m in ms}
        reps = {m["report_only"] for m in ms}
        if len(cohorts) > 1 or len(reps) > 1:
            problems.append(f"entity {eid} spans cohorts or report_only flags: {cohorts} / {reps}")
        if reps == {"false"}:
            langs = {m["language"] for m in ms}
            if len(langs) > 1:
                problems.append(f"core entity {eid} spans languages: {langs}")

    # Core cohort distributions (6 cohorts x 280 entities x 690 rows = 4,140)
    expected_hist = {1: 100, 2: 80, 3: 60, 5: 30, 10: 10}
    cohort_stats: dict[str, Any] = {}
    for cohort in ("customers", "vendors", "materials"):
        for lang in ("EN", "DE"):
            core_eids = [
                eid
                for eid, ms in ent_meta.items()
                if ms[0]["cohort"] == cohort and ms[0]["language"] == lang and ms[0]["report_only"] == "false"
            ]
            sizes = Counter(len(ent_meta[eid]) for eid in core_eids)
            if dict(sizes) != expected_hist:
                problems.append(f"{cohort}_{lang} size distribution {dict(sizes)} != {expected_hist}")
            rows_n = sum(len(ent_meta[eid]) for eid in core_eids)
            if rows_n != 690:
                problems.append(f"{cohort}_{lang} row count {rows_n} != 690")

            non_single = [eid for eid in core_eids if len(ent_meta[eid]) > 1]
            chain_ents = [eid for eid in non_single if ent_meta[eid][0]["challenge"] == "chain"]
            if len(chain_ents) < len(non_single) / 4:
                problems.append(f"{cohort}_{lang} chains {len(chain_ents)} < 1/4 of {len(non_single)}")

            hardneg_ents = [eid for eid in core_eids if ent_meta[eid][0]["challenge"].startswith("hardneg_")]
            if len(hardneg_ents) < 60:
                problems.append(f"{cohort}_{lang} hardneg entities {len(hardneg_ents)} < 60 (30 neighbourhoods)")

            cohort_stats[f"{cohort}_{lang}"] = {
                "entities": len(core_eids),
                "rows": rows_n,
                "size_histogram": dict(sorted(sizes.items())),
                "chain_entities": len(chain_ents),
                "hardneg_neighbourhoods": len(hardneg_ents) // 2,
                "hardneg_entities": len(hardneg_ents),
            }

    # Report-only counts: 30 mixed-language size 4 (120), 10 stress60 (600), 120 controls
    mixed_eids = [eid for eid, ms in ent_meta.items() if ms[0]["challenge"] == "mixed_language"]
    if len(mixed_eids) != 30 or any(len(ent_meta[e]) != 4 for e in mixed_eids):
        problems.append(f"mixed_language invalid: {len(mixed_eids)} entities")
    for eid in mixed_eids:
        langs = Counter(m["language"] for m in ent_meta[eid])
        if langs["EN"] < 1 or langs["DE"] < 1:
            problems.append(f"mixed_language entity {eid} missing EN/DE mix: {dict(langs)}")

    stress_eids = [eid for eid, ms in ent_meta.items() if ms[0]["challenge"] == "stress60"]
    if len(stress_eids) != 10 or any(len(ent_meta[e]) != 60 for e in stress_eids):
        problems.append(f"stress60 invalid: {len(stress_eids)} entities")

    ctl_rows = [m for m in metadata if m["challenge"].startswith("ctl_")]
    if len(ctl_rows) != 120:
        problems.append(f"control row count {len(ctl_rows)} != 120")

    null_blocks = [b for b in blocks if b["is_null_block"] == "true"]
    if not null_blocks:
        problems.append("missing all-NULL blocks in blocks.csv")

    # Phone number validation on non-invalid customer rows
    invalid_phones = 0
    for r in customers:
        m = meta_map.get(r["row_id"])
        if not m or m["challenge"] == "ctl_invalid_contact" or not r["phone"] or not r["country"]:
            continue
        try:
            if m["challenge"] == "ctl_blocking_loss":
                parsed = phonenumbers.parse(r["phone"], None)
                if not phonenumbers.is_valid_number(parsed):
                    invalid_phones += 1
            else:
                parsed = phonenumbers.parse(r["phone"], r["country"])
                if not phonenumbers.is_valid_number_for_region(parsed, r["country"]):
                    invalid_phones += 1
        except phonenumbers.NumberParseException:
            invalid_phones += 1
    if invalid_phones:
        problems.append(f"invalid phone numbers in customers.csv: {invalid_phones}")

    # 3. Full Disjointness Audit against all earlier splits
    prior = exclusions.collect_prior_ledger()
    overlap_counts: dict[str, int] = {
        "entity_source_ids": 0,
        "person_names": 0,
        "first_last_tokens": 0,
        "emails": 0,
        "phones": 0,
        "vats": 0,
        "ibans": 0,
        "address_identities": 0,
        "cities": 0,
        "postal_codes": 0,
        "street_roots": 0,
        "company_names": 0,
        "company_roots": 0,
        "company_root_prefix_suffix": 0,
        "material_ids": 0,
        "material_families": 0,
        "material_series": 0,
        "normalized_surfaces": 0,
        "template_fingerprints": 0,
        "seeds": 0,
    }
    overlap_examples: dict[str, list[str]] = defaultdict(list)

    def record_hit(bucket: str, val: str) -> None:
        overlap_counts[bucket] += 1
        if len(overlap_examples[bucket]) < 5:
            overlap_examples[bucket].append(val)

    for eid in ent_meta:
        if eid.lower() in prior.entity_source_ids:
            record_hit("entity_source_ids", eid)
    for rid in record_ids:
        if rid.lower() in prior.entity_source_ids:
            record_hit("entity_source_ids", rid)
    for seed_val in manifest.get("seeds", {}).values():
        if str(seed_val) in prior.seeds:
            record_hit("seeds", str(seed_val))

    for r in customers:
        m = meta_map[r["row_id"]]
        is_ctl_kind = m["challenge"] == "ctl_kind_conflict"
        if r["person"] and not is_ctl_kind:
            pn = exclusions.norm_text(r["person"])
            if pn in prior.person_names:
                record_hit("person_names", pn)
            for tok in exclusions.tokenize_alpha(pn):
                if tok not in exclusions.GENERIC_DOMAIN_TOKENS and (tok in prior.first_names or tok in prior.last_names):
                    # Skip transliterated/typo variants if base wasn't leaked? No, check strict token disjointness on canonical (idx 00)
                    if r["row_id"].endswith("-00"):
                        record_hit("first_last_tokens", tok)
        if r["email"] and exclusions.norm_text(r["email"]) in prior.emails:
            record_hit("emails", r["email"])
        if r["phone"]:
            d = re.sub(r"\D+", "", r["phone"])
            if d and d in prior.phones:
                record_hit("phones", r["phone"])
        if r["vat"]:
            v = re.sub(r"\s+", "", r["vat"]).upper()
            if v in prior.vats:
                record_hit("vats", r["vat"])
        if r["iban"]:
            ib = re.sub(r"\s+", "", r["iban"]).upper()
            if ib in prior.ibans:
                record_hit("ibans", r["iban"])
        if r["city"] and exclusions.norm_text(r["city"]) in prior.cities:
            record_hit("cities", r["city"])
        if r["postal_code"] and exclusions.norm_text(r["postal_code"]) in prior.postal_codes:
            record_hit("postal_codes", r["postal_code"])
        if r["street"] and r["row_id"].endswith("-00"):
            for tok in exclusions.tokenize_alpha(r["street"]):
                if tok not in exclusions.GENERIC_DOMAIN_TOKENS and tok in prior.street_roots:
                    record_hit("street_roots", tok)
        ak1 = "|".join(exclusions.norm_text(r.get(k, "")) for k in ("country", "street", "unit", "postal_code", "city"))
        ak2 = "|".join(exclusions.norm_text(r.get(k, "")) for k in ("country", "street", "postal_code", "city"))
        if ak1 in prior.address_identities or ak2 in prior.address_identities:
            record_hit("address_identities", ak1)
        if r["company"] and not is_ctl_kind:
            cn = exclusions.norm_text(r["company"])
            if cn in prior.company_names:
                record_hit("company_names", cn)
            if r["row_id"].endswith("-00"):
                for tok in exclusions.tokenize_alpha(cn):
                    if tok not in exclusions.GENERIC_DOMAIN_TOKENS:
                        if tok in prior.company_roots:
                            record_hit("company_roots", tok)
                        for pr in prior.company_roots:
                            if len(pr) >= 5 and (tok.startswith(pr) or pr.startswith(tok)):
                                record_hit("company_root_prefix_suffix", f"{tok}~{pr}")

    for r in vendors:
        if r["name"]:
            vn = exclusions.norm_text(r["name"])
            if vn in prior.company_names:
                record_hit("company_names", vn)
            if r["row_id"].endswith("-00"):
                for tok in exclusions.tokenize_alpha(vn):
                    if tok not in exclusions.GENERIC_DOMAIN_TOKENS:
                        if tok in prior.company_roots:
                            record_hit("company_roots", tok)
                        for pr in prior.company_roots:
                            if len(pr) >= 5 and (tok.startswith(pr) or pr.startswith(tok)):
                                record_hit("company_root_prefix_suffix", f"{tok}~{pr}")
        if r["city"] and exclusions.norm_text(r["city"]) in prior.cities:
            record_hit("cities", r["city"])
        if r["postal_code"] and exclusions.norm_text(r["postal_code"]) in prior.postal_codes:
            record_hit("postal_codes", r["postal_code"])
        if r["street"] and r["row_id"].endswith("-00"):
            for tok in exclusions.tokenize_alpha(r["street"]):
                if tok not in exclusions.GENERIC_DOMAIN_TOKENS and tok in prior.street_roots:
                    record_hit("street_roots", tok)

    for r in materials:
        if r["family"] and exclusions.norm_text(r["family"]) in prior.material_families:
            record_hit("material_families", r["family"])
        if r["series"] and exclusions.norm_text(r["series"]) in prior.material_series:
            record_hit("material_series", r["series"])
        if r["description"]:
            dn = exclusions.norm_text(r["description"])
            if dn in prior.normalized_surfaces:
                record_hit("normalized_surfaces", dn)
            fp = exclusions.template_fp(r["description"])
            if fp in prior.template_fingerprints:
                record_hit("template_fingerprints", r["description"])

    for bucket, cnt in overlap_counts.items():
        if cnt > 0:
            problems.append(f"disjointness violation in {bucket}: {cnt} (e.g. {overlap_examples[bucket]})")

    if check_sums:
        sums_path = DATA / "SHA256SUMS"
        if not sums_path.exists():
            problems.append("SHA256SUMS missing")
        else:
            for line in sums_path.read_text(encoding="utf-8").splitlines():
                if not line.strip():
                    continue
                digest, rel = line.split("  ", 1)
                if sha256_bytes((ROOT / rel).read_bytes()) != digest:
                    problems.append(f"checksum mismatch: {rel}")

    return {
        "status": "PASS" if not problems else "FAIL",
        "problems": problems,
        "total_rows": len(record_ids),
        "core_rows": sum(1 for m in metadata if m["report_only"] == "false"),
        "report_only_rows": sum(1 for m in metadata if m["report_only"] == "true"),
        "core_cohorts": cohort_stats,
        "report_only": {
            "mixed_language_entities": len(mixed_eids),
            "mixed_language_rows": sum(len(ent_meta[e]) for e in mixed_eids),
            "stress60_entities": len(stress_eids),
            "stress60_rows": sum(len(ent_meta[e]) for e in stress_eids),
            "control_rows": len(ctl_rows),
            "all_null_block_rows": len(null_blocks),
        },
        "disjointness_overlaps": overlap_counts,
        "generic_domain_vocabulary_documented": sorted(exclusions.GENERIC_DOMAIN_TOKENS),
        "prior_files_audited": len(prior.source_files),
    }


def run_damage_tests() -> dict[str, bool]:
    results: dict[str, bool] = {}
    cust_path = DATA / "customers.csv"
    truth_path = DATA / "truth.csv"
    orig_cust = cust_path.read_bytes()
    orig_truth = truth_path.read_bytes()

    try:
        # 1. Identity leakage probe: inject a prior email
        rows = read_csv(cust_path)
        prior = exclusions.collect_prior_ledger()
        rows[0]["email"] = next(iter(prior.emails))
        with cust_path.open("w", newline="", encoding="utf-8") as f:
            w = csv.DictWriter(f, fieldnames=list(rows[0]), lineterminator="\n")
            w.writeheader()
            w.writerows(rows)
        results["identity_leakage_detected"] = run_audit(check_sums=False)["status"] == "FAIL"
    finally:
        cust_path.write_bytes(orig_cust)

    try:
        # 2. Contradictory truth probe: assign EN row to DE core entity
        trows = read_csv(truth_path)
        de_eid = next(r["entity_id"] for r in trows if r["entity_id"].startswith("H9C-DE-"))
        en_idx = next(i for i, r in enumerate(trows) if r["entity_id"].startswith("H9C-EN-"))
        trows[en_idx]["entity_id"] = de_eid
        with truth_path.open("w", newline="", encoding="utf-8") as f:
            w = csv.DictWriter(f, fieldnames=list(trows[0]), lineterminator="\n")
            w.writeheader()
            w.writerows(trows)
        results["truth_contradiction_detected"] = run_audit(check_sums=False)["status"] == "FAIL"
    finally:
        truth_path.write_bytes(orig_truth)

    # 3. Checksum tamper probe
    sums_path = DATA / "SHA256SUMS"
    if sums_path.exists():
        try:
            tampered = orig_cust[:-2] + (b"X" if orig_cust[-2:-1] != b"X" else b"Y") + orig_cust[-1:]
            cust_path.write_bytes(tampered)
            results["checksum_tamper_detected"] = run_audit(check_sums=True)["status"] == "FAIL"
        finally:
            cust_path.write_bytes(orig_cust)

    return results


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--check-sums", action="store_true")
    parser.add_argument("--damage-tests", action="store_true")
    parser.add_argument("--out", type=Path, default=None)
    args = parser.parse_args()

    if args.damage_tests:
        res = run_damage_tests()
        print(json.dumps(res, indent=2))
        return 0 if all(res.values()) else 1

    report = run_audit(check_sums=args.check_sums)
    text = json.dumps(report, indent=2, sort_keys=True) + "\n"
    if args.out:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(text, encoding="utf-8")
    print(text)
    return 0 if report["status"] == "PASS" else 1


if __name__ == "__main__":
    raise SystemExit(main())
