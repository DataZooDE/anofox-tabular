#!/usr/bin/env python3
"""Write or verify the source-byte fingerprint inventory for typed-match-dev-3.

The explicit allowlist intentionally excludes evaluation inputs. Whole-file hashes
cover embedded constants plus the implementation interpreting them; formatting
changes therefore also require an intentional manifest refresh.
"""
import argparse
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MANIFEST = ROOT / "bench/text/match-v3/frozen-resources.json"
RESOURCES = {
    "src/anofox_profile.cpp": "shared guarded semantic model selection and provider policy",
    "src/include/anofox_text_match_headers.hpp": "exact normalized column-header hints",
    "src/anofox_text_match_records.cpp": "record sampling thresholds, fixed-kind plans and aggregation policy",
    "src/anofox_text_embed.cpp": "shared Granite token-window/prefix/pooling normalization and pinned model specification",
    "src/anofox_text_embed_registry.inc": "verified external embedding/tokenizer artifact SHA-256 registry",
    "src/anofox_tokenizer_unigram.cpp": "shared Unigram tokenizer normalization implementation",
    "src/include/anofox_tokenizer_word_ranges.inc": "embedded tokenizer Unicode word-character ranges",
    "src/anofox_text_match.cpp": "scalar normalization, lexical punctuation, exact decimals, dates, UUIDs, host adapters",
    "src/include/anofox_text_match_legal.hpp": "reviewed legal-form expansions and terminal tokens",
    "src/include/anofox_text_match_material_v3.hpp": "selected material normalization, aliases and model-code grammar",
    "bench/text/match-v3/material_v3_candidates.py": "independent material v3 reference transformations",
    "src/include/anofox_text_match_material.hpp": "explicit material attribute grammar and Viton/FKM synonym",
    "src/include/anofox_text_match_address.hpp": "conservative GB/DE explicit address grammar",
    "src/include/anofox_text_match_roles.hpp": "closed role markers and abbreviation/typo alignment",
    "src/include/anofox_text_match_rules.hpp": "frozen scalar formulas and record weights",
    "src/include/anofox_text_type_detection.hpp": "structured and fuzzy detection grammar and precedence",
    "src/include/anofox_text_fold.hpp": "shared Unicode-space and full-width normalization",
    "src/anofox_text_numbers.cpp": "shared exact NUMBER normalization, NPS/DN and unit tables",
    "src/include/anofox_text_numbers.hpp": "shared numeric normalization API",
    "src/anofox_email.cpp": "pinned default email grammar and local syntax validation",
    "src/anofox_phonenumber.cpp": "phone normalization, region aliases, extension handling",
    "src/anofox_phonenumber_metadata.cpp": "phone metadata interpretation and region lookup",
    "src/anofox_phonenumber_metadata_data.inc": "generated phone region patterns and metadata",
    "src/anofox_vat_country.cpp": "VAT country registry, syntax and normalization",
    "src/anofox_vat.cpp": "VAT normalization integration",
    "src/anofox_pii.cpp": "registered IBAN country lengths, normalization and MOD-97 validation",
    "src/anofox_money_currency.cpp": "embedded ISO currency registry",
    "src/anofox_postal.cpp": "shared postal parser and local-only availability policy",
}


def inventory():
    resources = []
    for name, purpose in sorted(RESOURCES.items()):
        data = (ROOT / name).read_bytes()
        resources.append({"path": name, "purpose": purpose, "bytes": len(data),
                          "sha256": hashlib.sha256(data).hexdigest()})
    canonical = json.dumps(resources, sort_keys=True, separators=(",", ":"), ensure_ascii=False).encode()
    return {
        "schema_version": 1,
        "rule_version": "typed-match-dev-3",
        "hash_algorithm": "sha256",
        "hash_scope": "complete source-file bytes, including embedded resources and their interpretation",
        "resources_sha256": hashlib.sha256(canonical).hexdigest(),
        "resources": resources,
        "external_runtime_resources": [
            {"resource": "host DuckDB Unicode NFC/lower and classic string primitives",
             "policy": "host-version dependent; validate parity against each host's built-ins"},
            {"resource": "Granite tokenizer and model artifacts",
             "model": "granite-embedding-278m-multilingual",
             "revision": "a9cb5338491faf32b73dd17b714a31821c021bbf",
             "policy": "external artifacts verified by the shared text model registry/runtime"},
            {"resource": "libpostal library and data bundle",
             "policy": "external installation; optional parser metadata must accompany retained results"},
        ],
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true", help="intentionally replace the frozen manifest")
    args = parser.parse_args()
    expected = inventory()
    if args.write:
        MANIFEST.write_text(json.dumps(expected, indent=2, ensure_ascii=False) + "\n")
        print(f"Wrote {len(RESOURCES)} resource fingerprints: {MANIFEST.relative_to(ROOT)}")
    else:
        if not MANIFEST.exists():
            raise SystemExit("Missing frozen resource manifest; run with --write after reviewing the resource inventory")
        actual = json.loads(MANIFEST.read_text())
        if actual != expected:
            old = {r["path"]: r["sha256"] for r in actual.get("resources", [])}
            changed = [r["path"] for r in expected["resources"] if old.get(r["path"]) != r["sha256"]]
            raise SystemExit("Resource manifest differs: " + (", ".join(changed) or "inventory metadata"))
        print(f"Verified {len(RESOURCES)} resource fingerprints ({expected['resources_sha256']})")


if __name__ == "__main__":
    main()
