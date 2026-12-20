"""Collect prior-split ledgers for the heldout9 disjointness audit.

Scans all prior splits under test/data/text/ (excluding dedupe_heldout9 itself)
and tools/text_fixtures/vocab + sources to extract:
- entity and source IDs (record_id, row_id, entity_id, MATNR, LEI)
- customer identities (normalized person, email, phone, vat, iban)
- address identities (normalized full address, city, postal_code, street)
- company roots and LEIs
- material IDs, families, series, and normalized descriptions
- normalized surfaces and template fingerprints
- seeds
"""
from __future__ import annotations

import csv
import hashlib
import json
import re
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[3]
TEXT_DIR = ROOT / "test" / "data" / "text"
VOCAB_DIR = ROOT / "tools" / "text_fixtures" / "vocab"
SOURCES_DIR = ROOT / "tools" / "text_fixtures" / "sources"

# Common generic structural/domain vocabulary unavoidable across business/engineering records
GENERIC_DOMAIN_TOKENS = frozenset({
    "gmbh", "ag", "kg", "ohg", "mbh", "ug", "ltd", "limited", "inc", "llc", "plc", "llp",
    "corp", "co", "sa", "sarl", "und", "and", "for", "für", "fur", "mit", "with", "der", "die",
    "das", "des", "von", "the", "new", "old", "example", "test", "unit", "apt", "whg", "suite",
    "str", "straße", "strasse", "weg", "allee", "platz", "gasse", "ring", "damm", "ufer",
    "street", "road", "avenue", "lane", "drive", "way", "court", "place", "park", "square",
    "de", "en", "at", "ch", "gb", "us", "ca", "dn", "pn", "mm", "kw", "hz", "vac", "vdc",
    "bar", "psi", "epdm", "ptfe", "nbr", "fkm", "viton", "aisi", "stainless", "steel", "brass",
    "messing", "edelstahl", "aluminium", "aluminum", "cast", "iron", "grauguss",
    "spare", "part", "kit", "seal", "ersatz", "satz", "dichtung",
})


def norm_text(s: str) -> str:
    return re.sub(r"\s+", " ", (s or "").strip().lower())


def template_fp(s: str) -> str:
    # Normalize digits to '#' and whitespace to single space for structural template fingerprint
    norm = re.sub(r"\d+", "#", norm_text(s))
    return hashlib.sha256(norm.encode("utf-8")).hexdigest()


def tokenize_alpha(s: str) -> list[str]:
    return re.findall(r"[a-zäöüß]{3,}", (s or "").lower())


@dataclass
class PriorLedger:
    source_files: dict[str, str] = field(default_factory=dict)
    entity_source_ids: set[str] = field(default_factory=set)
    person_names: set[str] = field(default_factory=set)
    first_names: set[str] = field(default_factory=set)
    last_names: set[str] = field(default_factory=set)
    emails: set[str] = field(default_factory=set)
    phones: set[str] = field(default_factory=set)
    vats: set[str] = field(default_factory=set)
    ibans: set[str] = field(default_factory=set)
    address_identities: set[str] = field(default_factory=set)
    cities: set[str] = field(default_factory=set)
    postal_codes: set[str] = field(default_factory=set)
    street_roots: set[str] = field(default_factory=set)
    company_names: set[str] = field(default_factory=set)
    company_roots: set[str] = field(default_factory=set)
    leis: set[str] = field(default_factory=set)
    material_ids: set[str] = field(default_factory=set)
    material_families: set[str] = field(default_factory=set)
    material_series: set[str] = field(default_factory=set)
    normalized_surfaces: set[str] = field(default_factory=set)
    template_fingerprints: set[str] = field(default_factory=set)
    seeds: set[str] = field(default_factory=set)
    exclusion_rows: list[dict[str, str]] = field(default_factory=list)


def _split_tag_from_path(path: Path) -> str:
    rel = path.relative_to(ROOT).as_posix()
    parts = rel.split("/")
    if len(parts) >= 4 and parts[0] == "test" and parts[1] == "data" and parts[2] == "text":
        if parts[3].startswith(("match_", "dedupe_")):
            return parts[3]
        name = path.stem
        for h in ("heldout2", "heldout3", "heldout4", "heldout5"):
            if h in name:
                return h
        return "dev_v1"
    return parts[2] if len(parts) >= 3 else rel


def collect_prior_ledger() -> PriorLedger:
    ledger = PriorLedger()

    def add_excl(domain: str, split_tag: str, value: str) -> None:
        v = value.strip()
        if v:
            ledger.exclusion_rows.append({"domain": domain, "split": split_tag, "value": v})

    # 1. Vocab CSVs
    if (VOCAB_DIR / "locations.csv").exists():
        for r in csv.DictReader((VOCAB_DIR / "locations.csv").open(encoding="utf-8")):
            if r.get("city"):
                c = norm_text(r["city"])
                ledger.cities.add(c)
                add_excl("city", "vocab_locations", r["city"])
            if r.get("postal_code"):
                p = norm_text(r["postal_code"])
                ledger.postal_codes.add(p)
                add_excl("postal_code", "vocab_locations", r["postal_code"])

    if (VOCAB_DIR / "words.csv").exists():
        for r in csv.DictReader((VOCAB_DIR / "words.csv").open(encoding="utf-8")):
            w = norm_text(r.get("word", ""))
            kind = r.get("kind", "")
            if not w:
                continue
            if kind == "first":
                ledger.first_names.add(w)
            elif kind == "last":
                ledger.last_names.add(w)
            elif kind == "street":
                ledger.street_roots.add(w)
                for tok in tokenize_alpha(w):
                    if tok not in GENERIC_DOMAIN_TOKENS:
                        ledger.street_roots.add(tok)
            elif kind == "supplier_trade":
                ledger.company_roots.add(w)

    for vr in sorted(VOCAB_DIR.glob("heldout*_vendor_roots.csv")):
        tag = vr.stem
        for r in csv.DictReader(vr.open(encoding="utf-8")):
            w = norm_text(r.get("word", ""))
            if w:
                ledger.company_roots.add(w)
                add_excl("company_root", tag, r["word"])

    # 2. All prior CSVs under test/data/text/ (excluding dedupe_heldout9)
    for csv_path in sorted(TEXT_DIR.rglob("*.csv")):
        if "dedupe_heldout9" in csv_path.parts:
            continue
        rel = csv_path.relative_to(ROOT).as_posix()
        ledger.source_files[rel] = hashlib.sha256(csv_path.read_bytes()).hexdigest()
        tag = _split_tag_from_path(csv_path)
        try:
            with csv_path.open(newline="", encoding="utf-8") as handle:
                reader = csv.DictReader(handle)
                if not reader.fieldnames:
                    continue
                for r in reader:
                    for col in ("record_id", "row_id", "entity_id", "source_entity", "address_entity_id"):
                        v = (r.get(col) or "").strip()
                        if v:
                            ledger.entity_source_ids.add(v.lower())
                    for col in ("MATNR", "material_no"):
                        v = (r.get(col) or "").strip()
                        if v:
                            ledger.material_ids.add(v.lower())
                    for col in ("lei", "LEI"):
                        v = (r.get(col) or "").strip()
                        if v:
                            ledger.leis.add(v.upper())
                            add_excl("lei", tag, v)
                    for col in ("seed", "generation_seed"):
                        v = (r.get(col) or "").strip()
                        if v:
                            ledger.seeds.add(v)
                    if r.get("person"):
                        pn = norm_text(r["person"])
                        ledger.person_names.add(pn)
                        ledger.normalized_surfaces.add(pn)
                        for tok in tokenize_alpha(pn):
                            if tok not in GENERIC_DOMAIN_TOKENS:
                                ledger.first_names.add(tok)
                                ledger.last_names.add(tok)
                    if r.get("email"):
                        ledger.emails.add(norm_text(r["email"]))
                    if r.get("phone"):
                        digits = re.sub(r"\D+", "", r["phone"])
                        if digits:
                            ledger.phones.add(digits)
                    if r.get("vat"):
                        ledger.vats.add(re.sub(r"\s+", "", r["vat"]).upper())
                    if r.get("iban"):
                        ledger.ibans.add(re.sub(r"\s+", "", r["iban"]).upper())
                    if r.get("city"):
                        ledger.cities.add(norm_text(r["city"]))
                    if r.get("postal_code"):
                        ledger.postal_codes.add(norm_text(r["postal_code"]))
                    if r.get("street"):
                        st = norm_text(r["street"])
                        ledger.normalized_surfaces.add(st)
                        for tok in tokenize_alpha(st):
                            if tok not in GENERIC_DOMAIN_TOKENS:
                                ledger.street_roots.add(tok)
                    if any(r.get(k) for k in ("street", "postal_code", "city")):
                        addr_key = "|".join(
                            norm_text(r.get(k, "")) for k in ("country", "street", "unit", "postal_code", "city")
                        )
                        ledger.address_identities.add(addr_key)
                        addr_no_unit = "|".join(
                            norm_text(r.get(k, "")) for k in ("country", "street", "postal_code", "city")
                        )
                        ledger.address_identities.add(addr_no_unit)
                    for col in ("company", "name"):
                        if r.get(col):
                            cn = norm_text(r[col])
                            ledger.company_names.add(cn)
                            ledger.normalized_surfaces.add(cn)
                            for tok in tokenize_alpha(cn):
                                if tok not in GENERIC_DOMAIN_TOKENS:
                                    ledger.company_roots.add(tok)
                    for col in ("canonical_de", "canonical_en", "family"):
                        if r.get(col):
                            ledger.material_families.add(norm_text(r[col]))
                    if r.get("series"):
                        ledger.material_series.add(norm_text(r["series"]))
                    for col in ("description", "left_text", "right_text"):
                        if r.get(col):
                            t = norm_text(r[col])
                            ledger.normalized_surfaces.add(t)
                            ledger.template_fingerprints.add(template_fp(t))
                    if r.get("template_id"):
                        ledger.template_fingerprints.add(r["template_id"].strip().lower())
        except Exception:
            continue

    # 3. Prior JSONL sources (GLEIF, order notes)
    for jp in sorted(list(SOURCES_DIR.glob("gleif_de*.jsonl")) + list(TEXT_DIR.glob("order_notes*.jsonl"))):
        rel = jp.relative_to(ROOT).as_posix()
        ledger.source_files[rel] = hashlib.sha256(jp.read_bytes()).hexdigest()
        tag = jp.stem
        for line in jp.read_text(encoding="utf-8").splitlines():
            if not line.strip():
                continue
            try:
                obj = json.loads(line)
            except Exception:
                continue
            lei = obj.get("lei") or obj.get("LEI")
            if lei:
                ledger.leis.add(str(lei).upper())
                add_excl("lei", tag, str(lei))
            for key in ("legal_name", "name", "text"):
                val = obj.get(key)
                if isinstance(val, str) and val.strip():
                    ledger.normalized_surfaces.add(norm_text(val))

    # 4. Prior seeds from bench/text/gates.json and JSON provenance files
    gates_path = ROOT / "bench" / "text" / "gates.json"
    if gates_path.exists():
        gtext = gates_path.read_text(encoding="utf-8")
        for m in re.findall(r'"seed"\s*:\s*"?(\d+)"?', gtext):
            ledger.seeds.add(m)
    for jpath in sorted(TEXT_DIR.rglob("*.json")):
        if "dedupe_heldout9" in jpath.parts:
            continue
        try:
            obj: Any = json.loads(jpath.read_text(encoding="utf-8"))
            if isinstance(obj, dict) and "seed" in obj:
                ledger.seeds.add(str(obj["seed"]))
        except Exception:
            pass

    # Add curated exclusion summary rows for seeds, series, families, and top company roots
    for s in sorted(ledger.seeds):
        add_excl("seed", "prior_all", s)
    for ser in sorted(ledger.material_series):
        add_excl("material_series", "prior_all", ser)
    for fam in sorted(ledger.material_families):
        add_excl("material_family", "prior_all", fam)

    return ledger
