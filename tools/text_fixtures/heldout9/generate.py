#!/usr/bin/env python3
"""Blind heldout9 fixture generator for text_dedupe_clusters (Section 10).

Generates ground-truth entities first, then variants, staged chains,
hard-negative neighbourhoods, and separate report-only cohorts independently of
any extension implementation, model, or scoring output.

Seeds:
- 202612250901: entity generation
- 202612250902: variant & chain perturbations
- 202612250903: report-only & controls
"""
from __future__ import annotations

import csv
import hashlib
import json
import random
import re
import sys
from collections import Counter, defaultdict
from pathlib import Path
from typing import Any

import phonenumbers

sys.path.insert(0, str(Path(__file__).resolve().parent))
import exclusions  # noqa: E402
import vocab  # noqa: E402

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / "test" / "data" / "text" / "dedupe_heldout9"

FREEZE_COMMIT = "61d4ed1fbb9a142b43bae491de8b78b9a5127379"
SEEDS = {
    "entity": 202612250901,
    "variant": 202612250902,
    "report_only": 202612250903,
}

# Exact per-cohort entity counts: 100*1 + 80*2 + 60*3 + 30*5 + 10*10 = 280 entities, 690 rows
COHORT_SIZE_PLAN = [(1, 100), (2, 80), (3, 60), (5, 30), (10, 10)]
# Chain counts per size (>= 1/4 of 180 non-singletons = 45; we use 55 = 30.6%)
CHAIN_COUNTS = {1: 0, 2: 0, 3: 30, 5: 18, 10: 7}

CUSTOMER_COLS = [
    "row_id", "person", "company", "street", "unit",
    "postal_code", "city", "country", "email", "phone", "vat", "iban",
]
VENDOR_COLS = [
    "row_id", "name", "legal_form", "street", "city", "postal_code", "country",
]
MATERIAL_COLS = [
    "row_id", "description", "family", "series", "language",
]


def sha256_text(text: str) -> str:
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def make_rng(seed_name: str, *parts: Any) -> random.Random:
    key = "|".join([str(SEEDS[seed_name]), *map(str, parts)])
    return random.Random(int(sha256_text(key)[:16], 16))


def slugify(text: str) -> str:
    s = (
        text.lower()
        .replace("ä", "ae")
        .replace("ö", "oe")
        .replace("ü", "ue")
        .replace("ß", "ss")
    )
    return re.sub(r"[^a-z0-9]+", "-", s).strip("-")


def make_iban(country: str, rng: random.Random) -> str:
    if country == "DE":
        bban = "".join(str(rng.randrange(10)) for _ in range(18))
    elif country == "AT":
        bban = "".join(str(rng.randrange(10)) for _ in range(16))
    elif country == "CH":
        bban = "".join(str(rng.randrange(10)) for _ in range(17))
    elif country == "GB":
        bban = "H9BK" + "".join(str(rng.randrange(10)) for _ in range(14))
    else:
        return ""
    rearranged = bban + country + "00"
    digits = "".join(str(ord(ch) - 55) if ch.isalpha() else ch for ch in rearranged)
    check = 98 - (int(digits) % 97)
    return f"{country}{check:02d}{bban}"


def make_vat(country: str, rng: random.Random) -> str:
    num9 = "".join(str(rng.randrange(1, 10) if i == 0 else rng.randrange(10)) for i in range(9))
    if country == "DE":
        return f"DE{num9}"
    if country == "AT":
        return f"ATU{num9[:8]}"
    if country == "CH":
        return f"CHE{num9}MWST"
    if country == "GB":
        return f"GB{num9}"
    return ""


def make_valid_phone(country: str, area_prefix: str, rng: random.Random) -> str:
    # Generate a valid subscriber number verified by phonenumbers for the region
    for _ in range(100):
        if country in ("US", "CA"):
            sub = f"{rng.randrange(200, 999)}{rng.randrange(1000, 9999)}"
        elif country == "GB":
            sub = f"{rng.randrange(200, 999)}{rng.randrange(100, 999)}"
        elif country == "CH":
            sub = f"{rng.randrange(200, 999)}{rng.randrange(1000, 9999)}"
        else:
            sub = f"{rng.randrange(20, 99)}{rng.randrange(10000, 99999)}"
        candidate = f"{area_prefix} {sub}"
        try:
            parsed = phonenumbers.parse(candidate, country)
            if phonenumbers.is_valid_number_for_region(parsed, country):
                return phonenumbers.format_number(parsed, phonenumbers.PhoneNumberFormat.INTERNATIONAL)
        except phonenumbers.NumberParseException:
            continue
    # Fallback using example number shifted deterministically
    ex = phonenumbers.example_number_for_type(country, phonenumbers.PhoneNumberType.FIXED_LINE)
    return phonenumbers.format_number(ex, phonenumbers.PhoneNumberFormat.INTERNATIONAL)


def format_phone_variant(intl_phone: str, country: str, style: int) -> str:
    if not intl_phone:
        return ""
    try:
        parsed = phonenumbers.parse(intl_phone, country)
        if style == 0:
            return phonenumbers.format_number(parsed, phonenumbers.PhoneNumberFormat.E164)
        if style == 1:
            return phonenumbers.format_number(parsed, phonenumbers.PhoneNumberFormat.NATIONAL)
        if style == 2:
            return phonenumbers.format_number(parsed, phonenumbers.PhoneNumberFormat.INTERNATIONAL)
        return intl_phone.replace(" ", "-")
    except phonenumbers.NumberParseException:
        return intl_phone


def pick_country_weighted(lang: str, rng: random.Random) -> str:
    # Deliberate common-key skew: DE/GB dominant, AT/CH/US/CA smaller
    x = rng.randrange(100)
    if lang == "DE":
        if x < 72:
            return "DE"
        if x < 88:
            return "AT"
        return "CH"
    if x < 52:
        return "GB"
    if x < 86:
        return "US"
    return "CA"


def pick_city(country: str, rng: random.Random) -> tuple[str, str, str]:
    return rng.choice(vocab.CITIES[country])


def translit_de(text: str) -> str:
    return (
        text.replace("ä", "ae")
        .replace("ö", "oe")
        .replace("ü", "ue")
        .replace("Ä", "Ae")
        .replace("Ö", "Oe")
        .replace("Ü", "Ue")
        .replace("ß", "ss")
    )


def typo_word(word: str, rng: random.Random) -> str:
    letters = [i for i, ch in enumerate(word) if ch.isalpha()]
    if len(letters) < 5:
        return word
    # Avoid index 0 and last index
    idx = rng.choice(letters[1:-2])
    return word[:idx] + word[idx + 1] + word[idx] + word[idx + 2:]


def abbrev_street(street: str, lang: str) -> str:
    if lang == "DE":
        for a, b in [("weg", "w."), ("gasse", "g."), ("straße", "str."), ("Straße", "Str.")]:
            if a in street:
                return street.replace(a, b, 1)
        return street
    for a, b in [
        ("Street", "St."),
        ("Road", "Rd."),
        ("Avenue", "Ave."),
        ("Lane", "Ln."),
        ("Drive", "Dr."),
    ]:
        if a in street:
            return street.replace(a, b, 1)
    return street


def allocate_entity_slots(rng: random.Random, hardneg_specs: list[tuple[str, int]]) -> list[tuple[int, bool, str]]:
    """Allocate 280 entities into exact sizes (100x1, 80x2, 60x3, 30x5, 10x10).

    hardneg_specs is a list of (challenge_label, num_entities) totaling 72 entities
    (36 neighbourhoods of 2 distinct entities each). They are assigned to sizes 1/2/3
    without overlapping chain-only labels, and >= 55 non-singletons are chain-shaped.
    """
    slots: list[tuple[int, bool, str]] = []
    size_pool: list[int] = []
    for sz, cnt in COHORT_SIZE_PLAN:
        size_pool.extend([sz] * cnt)
    assert len(size_pool) == 280

    # Reserve chain flags per size
    chain_flags: list[bool] = []
    for sz, cnt in COHORT_SIZE_PLAN:
        ch = CHAIN_COUNTS[sz]
        flags = [True] * ch + [False] * (cnt - ch)
        rng.shuffle(flags)
        chain_flags.extend(flags)

    # Assign hard-negative labels to non-singleton or singleton non-chain slots first
    # Keep sizes 1, 2, 3 available for hard-negatives (avoid size 10 for pair neighbourhoods)
    eligible = [i for i, (sz, ch) in enumerate(zip(size_pool, chain_flags)) if not ch and sz in (1, 2, 3)]
    rng.shuffle(eligible)
    labels = ["ordinary"] * 280
    idx = 0
    for chal, n_ent in hardneg_specs:
        assert idx + n_ent <= len(eligible), f"not enough slots for {chal}"
        for _ in range(n_ent):
            labels[eligible[idx]] = chal
            idx += 1

    for i, (sz, ch, lab) in enumerate(zip(size_pool, chain_flags, labels)):
        if ch and lab == "ordinary":
            lab = "chain"
        slots.append((sz, ch, lab))
    return slots


# ---------------------------------------------------------------------------
# Customers Cohort
# ---------------------------------------------------------------------------

def build_customer_entities(lang: str, entity_offset: int, extra_count: int = 0) -> list[dict[str, Any]]:
    rng = make_rng("entity", "customers", lang, extra_count)
    firsts = vocab.DE_FIRST_NAMES if lang == "DE" else vocab.EN_FIRST_NAMES
    lasts = vocab.DE_LAST_NAMES if lang == "DE" else vocab.EN_LAST_NAMES
    streets = vocab.DE_STREETS if lang == "DE" else vocab.EN_STREETS
    comp_roots = vocab.DE_CUSTOMER_COMPANIES if lang == "DE" else vocab.EN_CUSTOMER_COMPANIES
    comp_sectors = vocab.DE_CUSTOMER_SECTORS if lang == "DE" else vocab.EN_CUSTOMER_SECTORS
    legals = vocab.DE_LEGAL_FORMS if lang == "DE" else vocab.EN_LEGAL_FORMS

    if extra_count == 0:
        hardneg_specs = [
            ("hardneg_same_address_different_unit", 24),
            ("hardneg_same_name_or_family", 24),
            ("hardneg_lookalike_company", 24),
        ]
        slots = allocate_entity_slots(rng, hardneg_specs)
    else:
        slots = [(60 if i < 2 else 1, False, "stress60" if i < 2 else "control") for i in range(extra_count)]

    # Group hard-negative indices in pairs
    by_chal: dict[str, list[int]] = defaultdict(list)
    for i, (_, _, ch) in enumerate(slots):
        if ch.startswith("hardneg_"):
            by_chal[ch].append(i)

    entities: list[dict[str, Any] | None] = [None] * len(slots)
    used_emails: set[str] = set()
    used_ibans: set[str] = set()
    used_vats: set[str] = set()
    used_addrs: set[tuple[str, str, str, str, str]] = set()

    def fresh_email(first: str, last: str, seq: int) -> str:
        em = f"{slugify(first)}.{slugify(last)}.{seq}@h9-cust.example"
        assert em not in used_emails
        used_emails.add(em)
        return em

    def fresh_addr(country: str, allow_shared: bool = False) -> tuple[str, str, str, str, str]:
        for _ in range(200):
            city, postal, area = pick_city(country, rng)
            st_name = rng.choice(streets)
            house = str(10 + rng.randrange(290))
            street = f"{st_name} {house}"
            unit = f"Whg. {1 + rng.randrange(40)}" if lang == "DE" else f"Apt {1 + rng.randrange(40)}"
            key = (country, street, unit, postal, city)
            if allow_shared or key not in used_addrs:
                used_addrs.add(key)
                return street, unit, postal, city, area
        raise RuntimeError("exhausted addresses")

    seq_counter = entity_offset

    def make_base_entity(
        idx: int,
        *,
        country: str | None = None,
        first: str | None = None,
        last: str | None = None,
        addr: tuple[str, str, str, str, str] | None = None,
        company: str | None = None,
        force_unit: bool = False,
        force_b2b: bool = False,
    ) -> dict[str, Any]:
        nonlocal seq_counter
        seq_counter += 1
        sz, is_chain, chal = slots[idx]
        ctry = country or pick_country_weighted(lang, rng)
        fn = first or rng.choice(firsts)
        ln = last or rng.choice(lasts)
        if addr is None:
            street, unit, postal, city, area = fresh_addr(ctry)
        else:
            street, unit, postal, city, area = addr
        if not force_unit and rng.randrange(100) >= 45:
            unit = ""
        if company is None and (force_b2b or rng.randrange(100) < 35):
            company = f"{rng.choice(comp_roots)} {rng.choice(comp_sectors)} {rng.choice(legals)}"
        elif company is None:
            company = ""

        email = fresh_email(fn, ln, seq_counter) if (force_b2b or rng.randrange(100) < 82) else ""
        phone = make_valid_phone(ctry, area, rng) if rng.randrange(100) < 82 else ""
        vat = ""
        if company:
            v = make_vat(ctry, rng)
            while v and v in used_vats:
                v = make_vat(ctry, rng)
            if v:
                used_vats.add(v)
            vat = v
        iban = ""
        if ctry in ("DE", "AT", "CH", "GB") and rng.randrange(100) < 40:
            ib = make_iban(ctry, rng)
            while ib and ib in used_ibans:
                ib = make_iban(ctry, rng)
            if ib:
                used_ibans.add(ib)
            iban = ib

        eid = f"H9C-{lang}-{seq_counter:05d}"
        return {
            "entity_id": eid,
            "size": sz,
            "is_chain": is_chain,
            "challenge": chal,
            "language": lang,
            "person": f"{fn} {ln}",
            "first": fn,
            "last": ln,
            "company": company,
            "street": street,
            "unit": unit,
            "postal_code": postal,
            "city": city,
            "country": ctry,
            "area": area,
            "email": email,
            "phone": phone,
            "vat": vat,
            "iban": iban,
        }

    # 1. Populate hard-negative neighbourhoods (pairs of distinct entities)
    idxs = by_chal["hardneg_same_address_different_unit"]
    for p in range(0, len(idxs), 2):
        i1, i2 = idxs[p], idxs[p + 1]
        ctry = pick_country_weighted(lang, rng)
        street, _, postal, city, area = fresh_addr(ctry)
        u1 = ("Whg. 1A" if lang == "DE" else "Apt 1A")
        u2 = ("Whg. 2B" if lang == "DE" else "Apt 2B")
        fn1, ln1 = rng.choice(firsts), rng.choice(lasts)
        fn2, ln2 = rng.choice([x for x in firsts if x != fn1]), rng.choice([x for x in lasts if x != ln1])
        entities[i1] = make_base_entity(
            i1, country=ctry, first=fn1, last=ln1,
            addr=(street, u1, postal, city, area), company="", force_unit=True
        )
        entities[i2] = make_base_entity(
            i2, country=ctry, first=fn2, last=ln2,
            addr=(street, u2, postal, city, area), company="", force_unit=True
        )

    idxs = by_chal["hardneg_same_name_or_family"]
    for p in range(0, len(idxs), 2):
        i1, i2 = idxs[p], idxs[p + 1]
        ctry = pick_country_weighted(lang, rng)
        if (p // 2) % 2 == 0:
            # Family members: same surname & same address, distinct first name/email/phone
            street, unit, postal, city, area = fresh_addr(ctry)
            ln = rng.choice(lasts)
            fn1 = rng.choice(firsts)
            fn2 = rng.choice([x for x in firsts if x != fn1])
            entities[i1] = make_base_entity(
                i1, country=ctry, first=fn1, last=ln,
                addr=(street, unit, postal, city, area), company="", force_unit=bool(unit)
            )
            entities[i2] = make_base_entity(
                i2, country=ctry, first=fn2, last=ln,
                addr=(street, unit, postal, city, area), company="", force_unit=bool(unit)
            )
        else:
            # Same full person name at distinct addresses
            fn, ln = rng.choice(firsts), rng.choice(lasts)
            entities[i1] = make_base_entity(i1, country=ctry, first=fn, last=ln, company="")
            entities[i2] = make_base_entity(i2, country=ctry, first=fn, last=ln, company="")

    idxs = by_chal["hardneg_lookalike_company"]
    for p in range(0, len(idxs), 2):
        i1, i2 = idxs[p], idxs[p + 1]
        ctry = pick_country_weighted(lang, rng)
        root = rng.choice(comp_roots)
        sec1, sec2 = rng.sample(comp_sectors, 2)
        leg1, leg2 = rng.sample(legals, 2)
        if (p // 2) % 2 == 0:
            c1 = f"{root} {sec1} {leg1}"
            c2 = f"{root} {sec2} {leg1}"
        else:
            c1 = f"{root} {sec1} {leg1}"
            c2 = f"{root} {sec1} {leg2}"
        entities[i1] = make_base_entity(i1, country=ctry, company=c1, force_b2b=True)
        entities[i2] = make_base_entity(i2, country=ctry, company=c2, force_b2b=True)

    # 2. Populate remaining entities
    for i in range(len(slots)):
        if entities[i] is None:
            entities[i] = make_base_entity(i)

    return entities  # type: ignore[return-value]


def perturb_customer_row(row: dict[str, str], lang: str, stage_name: str, rng: random.Random, protect_unit: bool) -> dict[str, str]:
    out = dict(row)
    if stage_name == "case":
        if rng.randrange(2) == 0:
            out["person"] = out["person"].upper()
            out["city"] = out["city"].upper()
        else:
            out["street"] = out["street"].upper()
            if out["company"]:
                out["company"] = out["company"].upper()
    elif stage_name == "translit":
        if lang == "DE":
            out["person"] = translit_de(out["person"])
            out["street"] = translit_de(out["street"])
            out["city"] = translit_de(out["city"])
            if out["company"]:
                out["company"] = translit_de(out["company"])
        else:
            out["street"] = abbrev_street(out["street"], lang)
    elif stage_name == "abbrev":
        out["street"] = abbrev_street(out["street"], lang)
        if out["unit"] and not protect_unit:
            out["unit"] = out["unit"].replace("Apartment", "Apt.").replace("Wohnung", "Whg.")
    elif stage_name == "person_swap":
        parts = out["person"].split()
        if len(parts) == 2 and "," not in out["person"]:
            out["person"] = f"{parts[1]}, {parts[0]}"
    elif stage_name == "phone_format":
        if out["phone"]:
            out["phone"] = format_phone_variant(out["phone"], out["country"], rng.randrange(4))
    elif stage_name == "iban_vat_spacing":
        if out["iban"]:
            ib = out["iban"].replace(" ", "")
            out["iban"] = " ".join(ib[j:j + 4] for j in range(0, len(ib), 4)) if " " not in out["iban"] else ib
        if out["vat"] and len(out["vat"]) > 4:
            v = out["vat"].replace(" ", "")
            out["vat"] = (v[:2] + " " + v[2:]) if " " not in out["vat"] else v
    elif stage_name == "minor_typo":
        # Typo only on street name part (not house number) or person surname
        head, _, num = out["street"].rpartition(" ")
        if num.isdigit() and len(head) >= 6:
            out["street"] = f"{typo_word(head, rng)} {num}"
        else:
            parts = out["person"].split()
            if len(parts) >= 2:
                parts[-1] = typo_word(parts[-1], rng)
                out["person"] = " ".join(parts)
    elif stage_name == "drop_secondary":
        # Drop at most one secondary contact/unit field while keeping core address+name
        if out["phone"] and out["email"]:
            out["phone"] = ""
        elif out["unit"] and not protect_unit:
            out["unit"] = ""
        elif out["vat"] and out["company"]:
            out["vat"] = ""
    elif stage_name == "person_initial":
        parts = out["person"].split()
        if len(parts) == 2 and "," not in out["person"] and (out["email"] or out["phone"]):
            out["person"] = f"{parts[0][0]}. {parts[1]}"
    return out


CUST_STAGES = [
    "case", "abbrev", "phone_format", "translit", "person_swap",
    "iban_vat_spacing", "minor_typo", "drop_secondary", "person_initial",
]


def expand_customer_rows(entities: list[dict[str, Any]], row_prefix: str) -> tuple[list[dict[str, str]], list[dict[str, str]], list[dict[str, str]]]:
    rec_rows, truth_rows, meta_rows = [], [], []
    for e in entities:
        rng = make_rng("variant", e["entity_id"])
        base = {k: e[k] for k in CUSTOMER_COLS if k != "row_id"}
        protect_unit = "different_unit" in e["challenge"]
        sz = e["size"]
        is_chain = e["is_chain"]
        variants: list[dict[str, str]] = [dict(base)]
        cur = dict(base)
        used_surfaces = {tuple(cur.values())}
        for step in range(1, sz):
            stage_pool = CUST_STAGES if not is_chain else [
                "case", "abbrev", "phone_format", "translit", "person_swap",
                "iban_vat_spacing", "drop_secondary", "minor_typo", "person_initial",
            ]
            candidate = None
            for offset in range(len(stage_pool) * 2):
                st = stage_pool[(step - 1 + offset) % len(stage_pool)]
                # In chains, don't apply minor_typo more than once
                if is_chain and st == "minor_typo" and step % 4 != 2:
                    continue
                src = cur if is_chain else base
                trial = perturb_customer_row(src, e["language"], st, rng, protect_unit)
                # Ensure country stays consistent for core entities
                trial["country"] = e["country"]
                key = tuple(trial.values())
                if key not in used_surfaces:
                    used_surfaces.add(key)
                    candidate = trial
                    break
            if candidate is None:
                # Deterministic distinct formatting fallback for large groups
                candidate = dict(base)
                if candidate["phone"]:
                    candidate["phone"] = format_phone_variant(candidate["phone"], candidate["country"], step % 4)
                candidate["person"] = f"{e['person']}".upper() if step % 2 else f"{e['last']}, {e['first']}"
                candidate["street"] = abbrev_street(e["street"], e["language"]) if step % 3 == 0 else e["street"].upper()
                if candidate["iban"]:
                    ib = candidate["iban"].replace(" ", "")
                    candidate["iban"] = " ".join(ib[j:j + 4] for j in range(0, len(ib), 4))
            cur = candidate
            variants.append(candidate)

        for v_idx, v in enumerate(variants):
            rid = f"{row_prefix}-{e['entity_id'].split('-')[-1]}-{v_idx:02d}"
            rec_rows.append({"row_id": rid, **v})
            truth_rows.append({"row_id": rid, "entity_id": e["entity_id"]})
            meta_rows.append({
                "row_id": rid,
                "language": e["language"],
                "cohort": "customers",
                "challenge": e["challenge"],
                "report_only": "true" if e["challenge"] in ("stress60", "control", "mixed_language") else "false",
            })
    return rec_rows, truth_rows, meta_rows


# ---------------------------------------------------------------------------
# Vendors Cohort
# ---------------------------------------------------------------------------

def build_vendor_entities(lang: str, entity_offset: int, extra_count: int = 0) -> list[dict[str, Any]]:
    rng = make_rng("entity", "vendors", lang, extra_count)
    vroots = vocab.DE_VENDOR_ROOTS if lang == "DE" else vocab.EN_VENDOR_ROOTS
    vsectors = vocab.DE_VENDOR_SECTORS if lang == "DE" else vocab.EN_VENDOR_SECTORS
    streets = vocab.DE_STREETS if lang == "DE" else vocab.EN_STREETS
    legals = vocab.DE_LEGAL_FORMS if lang == "DE" else vocab.EN_LEGAL_FORMS

    if extra_count == 0:
        hardneg_specs = [
            ("hardneg_near_dup_company", 24),
            ("hardneg_legal_suffix", 24),
            ("hardneg_shared_address", 24),
        ]
        slots = allocate_entity_slots(rng, hardneg_specs)
    else:
        slots = [(60 if i < 2 else 1, False, "stress60" if i < 2 else "control") for i in range(extra_count)]

    by_chal: dict[str, list[int]] = defaultdict(list)
    for i, (_, _, ch) in enumerate(slots):
        if ch.startswith("hardneg_"):
            by_chal[ch].append(i)

    entities: list[dict[str, Any] | None] = [None] * len(slots)
    used_names: set[str] = set()
    used_addrs: set[tuple[str, str, str, str]] = set()
    seq_counter = entity_offset

    def fresh_addr(ctry: str, allow_shared: bool = False) -> tuple[str, str, str]:
        for _ in range(200):
            city, postal, _ = pick_city(ctry, rng)
            st = f"{rng.choice(streets)} {10 + rng.randrange(290)}"
            key = (ctry, st, postal, city)
            if allow_shared or key not in used_addrs:
                used_addrs.add(key)
                return st, city, postal
        raise RuntimeError("exhausted vendor addresses")

    def fresh_name(root: str, sec: str, legal: str) -> str:
        cand = f"{root} {sec} {legal}"
        if cand.lower() not in used_names:
            used_names.add(cand.lower())
            return cand
        # Add regional/ordinal qualifier if needed
        for qual in ("Vorder", "Hinter", "Ober", "Unter", "Mitte", "Zentral") if lang == "DE" else ("Upper", "Prime", "Inner", "Outer", "Central", "Direct"):
            cand2 = f"{root} {qual} {sec} {legal}"
            if cand2.lower() not in used_names:
                used_names.add(cand2.lower())
                return cand2
        raise RuntimeError("exhausted vendor names")

    def make_v_entity(
        idx: int,
        *,
        ctry: str | None = None,
        name: str | None = None,
        legal: str | None = None,
        addr: tuple[str, str, str] | None = None,
    ) -> dict[str, Any]:
        nonlocal seq_counter
        seq_counter += 1
        sz, is_chain, chal = slots[idx]
        c = ctry or pick_country_weighted(lang, rng)
        lf = legal or rng.choice(legals)
        nm = name or fresh_name(rng.choice(vroots), rng.choice(vsectors), lf)
        st, city, postal = addr if addr else fresh_addr(c)
        eid = f"H9V-{lang}-{seq_counter:05d}"
        return {
            "entity_id": eid,
            "size": sz,
            "is_chain": is_chain,
            "challenge": chal,
            "language": lang,
            "name": nm,
            "legal_form": lf,
            "street": st,
            "city": city,
            "postal_code": postal,
            "country": c,
        }

    # Hard-negatives
    idxs = by_chal["hardneg_near_dup_company"]
    for p in range(0, len(idxs), 2):
        i1, i2 = idxs[p], idxs[p + 1]
        c = pick_country_weighted(lang, rng)
        root = rng.choice(vroots)
        s1, s2 = rng.sample(vsectors, 2)
        lf = rng.choice(legals)
        entities[i1] = make_v_entity(i1, ctry=c, name=fresh_name(root, s1, lf), legal=lf)
        entities[i2] = make_v_entity(i2, ctry=c, name=fresh_name(root, s2, lf), legal=lf)

    idxs = by_chal["hardneg_legal_suffix"]
    for p in range(0, len(idxs), 2):
        i1, i2 = idxs[p], idxs[p + 1]
        c = pick_country_weighted(lang, rng)
        root = rng.choice(vroots)
        sec = rng.choice(vsectors)
        lf1, lf2 = rng.sample(legals, 2)
        entities[i1] = make_v_entity(i1, ctry=c, name=fresh_name(root, sec, lf1), legal=lf1)
        entities[i2] = make_v_entity(i2, ctry=c, name=fresh_name(root, sec, lf2), legal=lf2)

    idxs = by_chal["hardneg_shared_address"]
    for p in range(0, len(idxs), 2):
        i1, i2 = idxs[p], idxs[p + 1]
        c = pick_country_weighted(lang, rng)
        addr = fresh_addr(c)
        r1, r2 = rng.sample(vroots, 2)
        s1, s2 = rng.sample(vsectors, 2)
        lf1, lf2 = rng.sample(legals, 2)
        entities[i1] = make_v_entity(i1, ctry=c, name=fresh_name(r1, s1, lf1), legal=lf1, addr=addr)
        entities[i2] = make_v_entity(i2, ctry=c, name=fresh_name(r2, s2, lf2), legal=lf2, addr=addr)

    for i in range(len(slots)):
        if entities[i] is None:
            entities[i] = make_v_entity(i)

    return entities  # type: ignore[return-value]


VEND_STAGES = [
    "case", "street_abbrev", "name_abbrev", "translit",
    "legal_style", "street_typo", "drop_postal", "name_reorder",
]


def perturb_vendor_row(row: dict[str, str], lang: str, stage: str, rng: random.Random) -> dict[str, str]:
    out = dict(row)
    if stage == "case":
        if rng.randrange(2) == 0:
            out["name"] = out["name"].upper()
        else:
            out["street"] = out["street"].upper()
            out["city"] = out["city"].upper()
    elif stage == "street_abbrev":
        out["street"] = abbrev_street(out["street"], lang)
    elif stage == "name_abbrev":
        repls = (
            [("Apparatebau", "Apparateb."), ("Industrietechnik", "Ind.-Technik"), ("Steuerungstechnik", "Steuerungst."), ("Elektrotechnik", "Elektrot."), ("Regeltechnik", "Regelt.")]
            if lang == "DE"
            else [("Instrumentation", "Instr."), ("Mechatronics", "Mechatr."), ("Hydraulics", "Hydr."), ("Pneumatics", "Pneum."), ("Automation", "Autom.")]
        )
        for a, b in repls:
            if a in out["name"]:
                out["name"] = out["name"].replace(a, b, 1)
                break
        else:
            out["street"] = abbrev_street(out["street"], lang)
    elif stage == "translit":
        if lang == "DE":
            out["name"] = translit_de(out["name"])
            out["street"] = translit_de(out["street"])
            out["city"] = translit_de(out["city"])
        else:
            out["name"] = out["name"].replace(" ", "  ") if "  " not in out["name"] else out["name"].replace("  ", " ")
    elif stage == "legal_style":
        lf = out["legal_form"]
        if lf and out["name"].endswith(" " + lf):
            out["name"] = out["name"][: -(len(lf) + 1)]
        elif lf and not out["name"].endswith(lf):
            out["name"] = f"{out['name']} {lf}"
    elif stage == "street_typo":
        head, _, num = out["street"].rpartition(" ")
        if num.isdigit() and len(head) >= 6:
            out["street"] = f"{typo_word(head, rng)} {num}"
    elif stage == "drop_postal":
        if out["postal_code"]:
            out["postal_code"] = ""
    elif stage == "name_reorder":
        parts = out["name"].split()
        if len(parts) >= 3 and parts[-1] == out["legal_form"]:
            out["name"] = f"{parts[-1]} {' '.join(parts[:-1])}"
    return out


def expand_vendor_rows(entities: list[dict[str, Any]], row_prefix: str) -> tuple[list[dict[str, str]], list[dict[str, str]], list[dict[str, str]]]:
    rec_rows, truth_rows, meta_rows = [], [], []
    for e in entities:
        rng = make_rng("variant", e["entity_id"])
        base = {k: e[k] for k in VENDOR_COLS if k != "row_id"}
        sz = e["size"]
        is_chain = e["is_chain"]
        variants: list[dict[str, str]] = [dict(base)]
        cur = dict(base)
        used = {tuple(cur.values())}
        for step in range(1, sz):
            cand = None
            for off in range(len(VEND_STAGES) * 2):
                st = VEND_STAGES[(step - 1 + off) % len(VEND_STAGES)]
                if is_chain and st == "street_typo" and step % 4 != 2:
                    continue
                src = cur if is_chain else base
                trial = perturb_vendor_row(src, e["language"], st, rng)
                trial["country"] = e["country"]
                key = tuple(trial.values())
                if key not in used:
                    used.add(key)
                    cand = trial
                    break
            if cand is None:
                cand = dict(base)
                cand["name"] = base["name"].upper() if step % 2 == 0 else base["name"].lower()
                cand["street"] = abbrev_street(base["street"], e["language"])
                if step % 3 == 0:
                    cand["city"] = base["city"].upper()
                if step % 5 == 0:
                    cand["postal_code"] = ""
            cur = cand
            variants.append(cand)

        for v_idx, v in enumerate(variants):
            rid = f"{row_prefix}-{e['entity_id'].split('-')[-1]}-{v_idx:02d}"
            rec_rows.append({"row_id": rid, **v})
            truth_rows.append({"row_id": rid, "entity_id": e["entity_id"]})
            meta_rows.append({
                "row_id": rid,
                "language": e["language"],
                "cohort": "vendors",
                "challenge": e["challenge"],
                "report_only": "true" if e["challenge"] in ("stress60", "control", "mixed_language") else "false",
            })
    return rec_rows, truth_rows, meta_rows


# ---------------------------------------------------------------------------
# Materials Cohort
# ---------------------------------------------------------------------------

def build_material_entities(lang: str, entity_offset: int, extra_count: int = 0) -> list[dict[str, Any]]:
    rng = make_rng("entity", "materials", lang, extra_count)
    if extra_count == 0:
        hardneg_specs = [
            ("hardneg_dimension_diff", 24),
            ("hardneg_series_sibling", 24),
            ("hardneg_spare_vs_finished", 24),
        ]
        slots = allocate_entity_slots(rng, hardneg_specs)
    else:
        slots = [(60 if i < 1 else 1, False, "stress60" if i < 1 else "control") for i in range(extra_count)]

    by_chal: dict[str, list[int]] = defaultdict(list)
    for i, (_, _, ch) in enumerate(slots):
        if ch.startswith("hardneg_"):
            by_chal[ch].append(i)

    entities: list[dict[str, Any] | None] = [None] * len(slots)
    used_specs: set[tuple[str, str, str]] = set()
    seq_counter = entity_offset

    def format_mat(fam_tuple: tuple[str, str, str, str, str], series: str, dn: int, pn: int, length: int, grade: str, seal: str, volt: str, is_spare: bool) -> tuple[str, str, str]:
        fam_de, fam_en, _, spare_de, spare_en = fam_tuple
        if is_spare:
            fam = spare_de if lang == "DE" else spare_en
            prep = "für" if lang == "DE" else "for"
            target = fam_de if lang == "DE" else fam_en
            desc = f"{fam} {prep} {target} {series} DN{dn} PN{pn} {grade} {seal}"
        else:
            fam = fam_de if lang == "DE" else fam_en
            desc = f"{fam} {series} DN{dn} PN{pn} L{length}mm {grade} {seal} {volt}"
        return desc, fam, series

    def make_m_entity(
        idx: int,
        *,
        fam_tuple: tuple[str, str, str, str, str] | None = None,
        series: str | None = None,
        dn: int | None = None,
        pn: int | None = None,
        length: int | None = None,
        grade: str | None = None,
        seal: str | None = None,
        volt: str | None = None,
        is_spare: bool = False,
    ) -> dict[str, Any]:
        nonlocal seq_counter
        seq_counter += 1
        sz, is_chain, chal = slots[idx]
        for _ in range(200):
            ft = fam_tuple or rng.choice(vocab.MATERIAL_FAMILIES)
            ser = series or ft[2]
            d = dn if dn is not None else rng.choice(vocab.DNS)
            p = pn if pn is not None else rng.choice(vocab.PNS)
            ln = length if length is not None else rng.choice(vocab.LENGTHS)
            gr = grade or rng.choice(vocab.GRADES)
            sl = seal or rng.choice(vocab.SEALS)
            vo = volt or rng.choice(vocab.VOLTAGES)
            desc, fam, ser_out = format_mat(ft, ser, d, p, ln, gr, sl, vo, is_spare)
            key = (desc.lower(), fam.lower(), ser_out.lower())
            if key not in used_specs:
                used_specs.add(key)
                eid = f"H9M-{lang}-{seq_counter:05d}"
                return {
                    "entity_id": eid,
                    "size": sz,
                    "is_chain": is_chain,
                    "challenge": chal,
                    "language": lang,
                    "description": desc,
                    "family": fam,
                    "series": ser_out,
                    "is_spare": is_spare,
                    "dn": d,
                    "pn": p,
                    "length": ln,
                    "grade": gr,
                    "seal": sl,
                    "volt": vo,
                }
        raise RuntimeError("exhausted material specs")

    # 1. Hard-negatives: dimension diff
    idxs = by_chal["hardneg_dimension_diff"]
    for p in range(0, len(idxs), 2):
        i1, i2 = idxs[p], idxs[p + 1]
        ft = vocab.MATERIAL_FAMILIES[(p // 2) % len(vocab.MATERIAL_FAMILIES)]
        d1, d2 = vocab.DNS[2], vocab.DNS[4]
        pn = rng.choice(vocab.PNS)
        ln = rng.choice(vocab.LENGTHS)
        gr = rng.choice(vocab.GRADES)
        sl = rng.choice(vocab.SEALS)
        vo = rng.choice(vocab.VOLTAGES)
        dim_kind = (p // 2) % 4
        if dim_kind == 0:
            entities[i1] = make_m_entity(i1, fam_tuple=ft, dn=d1, pn=pn, length=ln, grade=gr, seal=sl, volt=vo)
            entities[i2] = make_m_entity(i2, fam_tuple=ft, dn=d2, pn=pn, length=ln, grade=gr, seal=sl, volt=vo)
        elif dim_kind == 1:
            entities[i1] = make_m_entity(i1, fam_tuple=ft, dn=d1, pn=16, length=ln, grade=gr, seal=sl, volt=vo)
            entities[i2] = make_m_entity(i2, fam_tuple=ft, dn=d1, pn=40, length=ln, grade=gr, seal=sl, volt=vo)
        elif dim_kind == 2:
            entities[i1] = make_m_entity(i1, fam_tuple=ft, dn=d1, pn=pn, length=150, grade=gr, seal=sl, volt=vo)
            entities[i2] = make_m_entity(i2, fam_tuple=ft, dn=d1, pn=pn, length=300, grade=gr, seal=sl, volt=vo)
        else:
            entities[i1] = make_m_entity(i1, fam_tuple=ft, dn=d1, pn=pn, length=ln, grade="1.4404", seal="FKM", volt=vo)
            entities[i2] = make_m_entity(i2, fam_tuple=ft, dn=d1, pn=pn, length=ln, grade="1.4571", seal="EPDM", volt=vo)

    # 2. Hard-negatives: series sibling (VORTA-XX-A vs VORTA-XX-B)
    idxs = by_chal["hardneg_series_sibling"]
    for p in range(0, len(idxs), 2):
        i1, i2 = idxs[p], idxs[p + 1]
        ft = vocab.MATERIAL_FAMILIES[(p // 2 + 6) % len(vocab.MATERIAL_FAMILIES)]
        d = rng.choice(vocab.DNS)
        pn = rng.choice(vocab.PNS)
        ln = rng.choice(vocab.LENGTHS)
        gr = rng.choice(vocab.GRADES)
        sl = rng.choice(vocab.SEALS)
        vo = rng.choice(vocab.VOLTAGES)
        entities[i1] = make_m_entity(i1, fam_tuple=ft, series=ft[2] + "-A", dn=d, pn=pn, length=ln, grade=gr, seal=sl, volt=vo)
        entities[i2] = make_m_entity(i2, fam_tuple=ft, series=ft[2] + "-B", dn=d, pn=pn, length=ln, grade=gr, seal=sl, volt=vo)

    # 3. Hard-negatives: spare vs finished
    idxs = by_chal["hardneg_spare_vs_finished"]
    for p in range(0, len(idxs), 2):
        i1, i2 = idxs[p], idxs[p + 1]
        ft = vocab.MATERIAL_FAMILIES[(p // 2 + 12) % len(vocab.MATERIAL_FAMILIES)]
        d = rng.choice(vocab.DNS)
        pn = rng.choice(vocab.PNS)
        ln = rng.choice(vocab.LENGTHS)
        gr = rng.choice(vocab.GRADES)
        sl = rng.choice(vocab.SEALS)
        vo = rng.choice(vocab.VOLTAGES)
        entities[i1] = make_m_entity(i1, fam_tuple=ft, dn=d, pn=pn, length=ln, grade=gr, seal=sl, volt=vo, is_spare=False)
        entities[i2] = make_m_entity(i2, fam_tuple=ft, dn=d, pn=pn, length=ln, grade=gr, seal=sl, volt=vo, is_spare=True)

    # 4. Remaining entities
    for i in range(len(slots)):
        if entities[i] is None:
            entities[i] = make_m_entity(i)

    return entities  # type: ignore[return-value]


MAT_STAGES = ["case", "unit_spacing", "comma_style", "token_reorder", "seal_synonym", "family_abbrev"]


def perturb_material_row(row: dict[str, str], lang: str, stage: str, rng: random.Random) -> dict[str, str]:
    out = dict(row)
    d = out["description"]
    if stage == "case":
        out["description"] = d.upper().replace("MM", "mm") if rng.randrange(2) == 0 else d.lower()
    elif stage == "unit_spacing":
        d2 = re.sub(r"\bL(\d+)mm\b", r"\1 mm", d, flags=re.I)
        d2 = re.sub(r"\bDN(\d+)\b", r"DN \1", d2)
        d2 = re.sub(r"\bPN(\d+)\b", r"PN \1", d2)
        out["description"] = d2
    elif stage == "comma_style":
        if ", " in d:
            out["description"] = d.replace(", ", " ")
        else:
            toks = d.split(" ")
            if len(toks) >= 4:
                out["description"] = " ".join(toks[:2]) + ", " + ", ".join(toks[2:])
    elif stage == "token_reorder":
        toks = d.split(" ")
        if len(toks) >= 5:
            # Swap last two tokens while preserving family & series at front
            toks[-1], toks[-2] = toks[-2], toks[-1]
            out["description"] = " ".join(toks)
    elif stage == "seal_synonym":
        syns = (
            {"FKM": "Fluorkautschuk", "EPDM": "Ethylen-Propylen-Dien", "PTFE": "Polytetrafluorethylen", "NBR": "Nitrilkautschuk"}
            if lang == "DE"
            else {"FKM": "Fluorocarbon", "EPDM": "Ethylene-Propylene", "PTFE": "Polytetrafluoroethylene", "NBR": "Nitrile-Rubber"}
        )
        for k, v in syns.items():
            if re.search(rf"\b{k}\b", d):
                out["description"] = re.sub(rf"\b{k}\b", v, d, count=1)
                break
    elif stage == "family_abbrev":
        abbrs = (
            [("Magnetventil", "Magnetvent."), ("Drucktransmitter", "Drucktransm."), ("Frequenzumrichter", "Frequenzumr."), ("Durchflussmesser", "Durchflussm."), ("Pneumatikzylinder", "Pneumatikzyl."), ("Hydraulikaggregat", "Hydraulikaggr.")]
            if lang == "DE"
            else [("Solenoid Valve", "Sol. Valve"), ("Pressure Transmitter", "Press. Transmitter"), ("Frequency Inverter", "Freq. Inverter"), ("Flow Meter", "Flow Mtr."), ("Pneumatic Cylinder", "Pneum. Cylinder"), ("Hydraulic Power Unit", "Hydr. Power Unit")]
        )
        for a, b in abbrs:
            if a in d:
                out["description"] = d.replace(a, b, 1)
                break
        else:
            out["description"] = d.upper().replace("MM", "mm")
    return out


def expand_material_rows(entities: list[dict[str, Any]], row_prefix: str) -> tuple[list[dict[str, str]], list[dict[str, str]], list[dict[str, str]]]:
    rec_rows, truth_rows, meta_rows = [], [], []
    for e in entities:
        rng = make_rng("variant", e["entity_id"])
        base = {k: e[k] for k in MATERIAL_COLS if k != "row_id"}
        sz = e["size"]
        is_chain = e["is_chain"]
        variants: list[dict[str, str]] = [dict(base)]
        cur = dict(base)
        used = {tuple(cur.values())}
        for step in range(1, sz):
            cand = None
            for off in range(len(MAT_STAGES) * 2):
                st = MAT_STAGES[(step - 1 + off) % len(MAT_STAGES)]
                src = cur if is_chain else base
                trial = perturb_material_row(src, e["language"], st, rng)
                key = tuple(trial.values())
                if key not in used:
                    used.add(key)
                    cand = trial
                    break
            if cand is None:
                # Combinatorial surface for stress60 or large groups
                cand = dict(base)
                d = base["description"]
                if step % 2 == 1:
                    d = d.upper().replace("MM", "mm")
                if step % 3 == 1:
                    d = re.sub(r"\bL(\d+)mm\b", r"\1 mm", d, flags=re.I)
                if step % 5 == 1:
                    d = re.sub(r"\bDN(\d+)\b", r"DN \1", d)
                if step % 7 == 1:
                    d = re.sub(r"\bPN(\d+)\b", r"PN \1", d)
                toks = d.split(" ")
                if len(toks) >= 5:
                    shift = step % 3
                    if shift == 1:
                        toks[-1], toks[-2] = toks[-2], toks[-1]
                    elif shift == 2:
                        toks[-1], toks[-3] = toks[-3], toks[-1]
                cand["description"] = (", " if (step // 6) % 2 else " ").join(toks)
                if cand["description"] == base["description"]:
                    cand["description"] = d + f" [{step:02d}]"
            cur = cand
            variants.append(cand)

        for v_idx, v in enumerate(variants):
            rid = f"{row_prefix}-{e['entity_id'].split('-')[-1]}-{v_idx:02d}"
            rec_rows.append({"row_id": rid, **v})
            truth_rows.append({"row_id": rid, "entity_id": e["entity_id"]})
            meta_rows.append({
                "row_id": rid,
                "language": e["language"],
                "cohort": "materials",
                "challenge": e["challenge"],
                "report_only": "true" if e["challenge"] in ("stress60", "control", "mixed_language") else "false",
            })
    return rec_rows, truth_rows, meta_rows


# ---------------------------------------------------------------------------
# Report-only Cohorts: Mixed-Language (30x4=120), Stress60 (10x60=600), Controls (120)
# ---------------------------------------------------------------------------

def build_mixed_language_rows() -> dict[str, tuple[list[dict[str, str]], list[dict[str, str]], list[dict[str, str]]]]:
    rng = make_rng("report_only", "mixed_language")
    out: dict[str, tuple[list[dict[str, str]], list[dict[str, str]], list[dict[str, str]]]] = {
        "customers": ([], [], []),
        "vendors": ([], [], []),
        "materials": ([], [], []),
    }
    # 10 mixed-language customer entities (size 4: 2 EN + 2 DE, country='CH')
    for i in range(10):
        eid = f"H9MIX-C-{i:03d}"
        city, postal, area = pick_city("CH", rng)
        fn = vocab.DE_FIRST_NAMES[(50 + i) % len(vocab.DE_FIRST_NAMES)]
        ln = vocab.DE_LAST_NAMES[(60 + i) % len(vocab.DE_LAST_NAMES)]
        st_name = vocab.DE_STREETS[(45 + i) % len(vocab.DE_STREETS)]
        house = str(50 + i)
        comp_root = vocab.DE_CUSTOMER_COMPANIES[(10 + i) % len(vocab.DE_CUSTOMER_COMPANIES)]
        phone = make_valid_phone("CH", area, rng)
        email = f"{slugify(fn)}.{slugify(ln)}.mix{i}@h9-cust.example"
        iban = make_iban("CH", rng)
        vat = make_vat("CH", rng)
        rows4 = [
            ("DE", f"{fn} {ln}", f"{comp_root} Kontorhaus AG", f"{st_name} {house}", "Whg. 2", postal, city, "CH", email, phone, vat, iban),
            ("DE", f"{ln}, {fn}", f"{comp_root} KONTORHAUS AG", f"{translit_de(st_name)} {house}", "", postal, city, "CH", email, format_phone_variant(phone, "CH", 1), vat, ""),
            ("EN", f"{fn} {ln}", f"{comp_root} Trading Corp", f"{translit_de(st_name)} {house}", "Unit 2", postal, city, "CH", email, format_phone_variant(phone, "CH", 0), vat, iban),
            ("EN", f"{fn[0]}. {ln}", f"{comp_root} Trading Corp.", f"{translit_de(st_name)} {house}", "", postal, city, "CH", "", phone, "", iban),
        ]
        for j, (lg, p, c, s, u, po, ci, co, em, ph, va, ib) in enumerate(rows4):
            rid = f"H9RC-MIX-{i:03d}-{j}"
            out["customers"][0].append(dict(row_id=rid, person=p, company=c, street=s, unit=u, postal_code=po, city=ci, country=co, email=em, phone=ph, vat=va, iban=ib))
            out["customers"][1].append(dict(row_id=rid, entity_id=eid))
            out["customers"][2].append(dict(row_id=rid, language=lg, cohort="customers", challenge="mixed_language", report_only="true"))

    # 10 mixed-language vendor entities (size 4: 2 EN + 2 DE, country='CH')
    for i in range(10):
        eid = f"H9MIX-V-{i:03d}"
        city, postal, _ = pick_city("CH", rng)
        root = vocab.DE_VENDOR_ROOTS[(12 + i) % len(vocab.DE_VENDOR_ROOTS)]
        st_name = vocab.DE_STREETS[(35 + i) % len(vocab.DE_STREETS)]
        house = str(80 + i)
        rows4 = [
            ("DE", f"{root} Messtechnik AG", "AG", f"{st_name} {house}", city, postal, "CH"),
            ("DE", f"{root.upper()} MESSTECHNIK AG", "AG", f"{translit_de(st_name)} {house}", city, "", "CH"),
            ("EN", f"{root} Instrumentation AG", "AG", f"{translit_de(st_name)} {house}", city, postal, "CH"),
            ("EN", f"{root} Instr. AG", "AG", f"{translit_de(st_name)} {house}", city.upper(), postal, "CH"),
        ]
        for j, (lg, nm, lf, s, ci, po, co) in enumerate(rows4):
            rid = f"H9RV-MIX-{i:03d}-{j}"
            out["vendors"][0].append(dict(row_id=rid, name=nm, legal_form=lf, street=s, city=ci, postal_code=po, country=co))
            out["vendors"][1].append(dict(row_id=rid, entity_id=eid))
            out["vendors"][2].append(dict(row_id=rid, language=lg, cohort="vendors", challenge="mixed_language", report_only="true"))

    # 10 mixed-language material entities (size 4: 2 EN + 2 DE)
    for i in range(10):
        eid = f"H9MIX-M-{i:03d}"
        ft = vocab.MATERIAL_FAMILIES[i % len(vocab.MATERIAL_FAMILIES)]
        dn = vocab.DNS[i % len(vocab.DNS)]
        pn = vocab.PNS[i % len(vocab.PNS)]
        ln = vocab.LENGTHS[i % len(vocab.LENGTHS)]
        gr = vocab.GRADES[i % len(vocab.GRADES)]
        sl = vocab.SEALS[i % len(vocab.SEALS)]
        vo = vocab.VOLTAGES[i % len(vocab.VOLTAGES)]
        rows4 = [
            ("DE", f"{ft[0]} {ft[2]} DN{dn} PN{pn} L{ln}mm {gr} {sl} {vo}", ft[0], ft[2], "DE"),
            ("DE", f"{ft[0].upper()} {ft[2]} DN {dn} PN {pn} {ln} mm {gr} {sl} {vo}", ft[0], ft[2], "DE"),
            ("EN", f"{ft[1]} {ft[2]} DN{dn} PN{pn} L{ln}mm {gr} {sl} {vo}", ft[1], ft[2], "EN"),
            ("EN", f"{ft[1].upper()} {ft[2]} DN {dn} PN {pn} {ln} mm {gr} {sl} {vo}", ft[1], ft[2], "EN"),
        ]
        for j, (lg, desc, fam, ser, lang_col) in enumerate(rows4):
            rid = f"H9RM-MIX-{i:03d}-{j}"
            out["materials"][0].append(dict(row_id=rid, description=desc, family=fam, series=ser, language=lang_col))
            out["materials"][1].append(dict(row_id=rid, entity_id=eid))
            out["materials"][2].append(dict(row_id=rid, language=lg, cohort="materials", challenge="mixed_language", report_only="true"))

    return out


def build_stress60_rows() -> dict[str, tuple[list[dict[str, str]], list[dict[str, str]], list[dict[str, str]]]]:
    out = {
        "customers": ([], [], []),
        "vendors": ([], [], []),
        "materials": ([], [], []),
    }
    for lang in ("EN", "DE"):
        c_ents = build_customer_entities(lang, 90000 if lang == "EN" else 91000, extra_count=2)
        c_rec, c_tr, c_mt = expand_customer_rows(c_ents, "H9SC")
        out["customers"][0].extend(c_rec)
        out["customers"][1].extend(c_tr)
        out["customers"][2].extend(c_mt)

        v_ents = build_vendor_entities(lang, 92000 if lang == "EN" else 93000, extra_count=2)
        v_rec, v_tr, v_mt = expand_vendor_rows(v_ents, "H9SV")
        out["vendors"][0].extend(v_rec)
        out["vendors"][1].extend(v_tr)
        out["vendors"][2].extend(v_mt)

        m_ents = build_material_entities(lang, 94000 if lang == "EN" else 95000, extra_count=1)
        m_rec, m_tr, m_mt = expand_material_rows(m_ents, "H9SM")
        out["materials"][0].extend(m_rec)
        out["materials"][1].extend(m_tr)
        out["materials"][2].extend(m_mt)
    return out


def build_control_rows() -> dict[str, tuple[list[dict[str, str]], list[dict[str, str]], list[dict[str, str]]]]:
    """120 control rows (60 pairs) with explicit truth across NULL/invalid/changed-contact/kind-conflict/null-block/blocking-loss."""
    rng = make_rng("report_only", "controls_120")
    out = {
        "customers": ([], [], []),
        "vendors": ([], [], []),
        "materials": ([], [], []),
    }

    # 48 customer control pairs = 96 rows (24 EN, 24 DE; 4 per control kind per language)
    cust_kinds = [
        "ctl_null_fields",
        "ctl_invalid_contact",
        "ctl_changed_contact",
        "ctl_kind_conflict",
        "ctl_all_null_block",
        "ctl_blocking_loss",
    ]
    seq = 0
    for lang in ("EN", "DE"):
        firsts = vocab.DE_FIRST_NAMES if lang == "DE" else vocab.EN_FIRST_NAMES
        lasts = vocab.DE_LAST_NAMES if lang == "DE" else vocab.EN_LAST_NAMES
        streets = vocab.DE_STREETS if lang == "DE" else vocab.EN_STREETS
        for kind in cust_kinds:
            for k in range(4):
                seq += 1
                eid = f"H9CTL-C-{seq:03d}"
                ctry = "DE" if lang == "DE" else "GB"
                alt_ctry = "AT" if lang == "DE" else "US"
                city, postal, area = pick_city(ctry, rng)
                fn = firsts[(seq * 3 + k) % len(firsts)]
                ln = lasts[(seq * 5 + k) % len(lasts)]
                st = f"{streets[(seq * 2 + k) % len(streets)]} {100 + seq}"
                unit = "Whg. 3" if lang == "DE" else "Apt 3"
                comp = f"{(vocab.DE_CUSTOMER_COMPANIES if lang == 'DE' else vocab.EN_CUSTOMER_COMPANIES)[seq % 20]} {('GmbH' if lang == 'DE' else 'Ltd')}"
                em = f"{slugify(fn)}.{slugify(ln)}.ctl{seq}@h9-cust.example"
                ph = make_valid_phone(ctry, area, rng)
                va = make_vat(ctry, rng)
                ib = make_iban(ctry, rng)

                a = dict(person=f"{fn} {ln}", company=comp, street=st, unit=unit, postal_code=postal, city=city, country=ctry, email=em, phone=ph, vat=va, iban=ib)
                b = dict(a)
                if kind == "ctl_null_fields":
                    b["email"] = ""
                    b["phone"] = ""
                    b["vat"] = ""
                    b["iban"] = ""
                    b["company"] = ""
                    b["unit"] = ""
                elif kind == "ctl_invalid_contact":
                    b["email"] = "malformed-email-h9-ctl"
                    b["phone"] = "000"
                    b["vat"] = "BAD00"
                    b["iban"] = "XX00BAD"
                elif kind == "ctl_changed_contact":
                    b["email"] = f"updated.{slugify(fn)}.{seq}@h9-cust.example"
                    b["phone"] = make_valid_phone(ctry, area, rng)
                elif kind == "ctl_kind_conflict":
                    b["person"] = a["company"]
                    b["company"] = a["person"]
                elif kind == "ctl_all_null_block":
                    a["country"] = ""
                    b["country"] = ""
                elif kind == "ctl_blocking_loss":
                    b["country"] = alt_ctry

                for idx, row in enumerate((a, b)):
                    rid = f"H9RC-CTL-{seq:03d}-{idx}"
                    out["customers"][0].append({"row_id": rid, **row})
                    out["customers"][1].append({"row_id": rid, "entity_id": eid})
                    out["customers"][2].append({"row_id": rid, "language": lang, "cohort": "customers", "challenge": kind, "report_only": "true"})

    # 6 vendor control pairs = 12 rows (3 EN + 3 DE: all_null_block & blocking_loss)
    vseq = 0
    for lang in ("EN", "DE"):
        vroots = vocab.DE_VENDOR_ROOTS if lang == "DE" else vocab.EN_VENDOR_ROOTS
        vsecs = vocab.DE_VENDOR_SECTORS if lang == "DE" else vocab.EN_VENDOR_SECTORS
        streets = vocab.DE_STREETS if lang == "DE" else vocab.EN_STREETS
        for kind, count in [("ctl_all_null_block", 2 if lang == "DE" else 1), ("ctl_blocking_loss", 1 if lang == "DE" else 2)]:
            for _ in range(count):
                vseq += 1
                eid = f"H9CTL-V-{vseq:03d}"
                ctry = "DE" if lang == "DE" else "GB"
                alt_ctry = "CH" if lang == "DE" else "CA"
                city, postal, _ = pick_city(ctry, rng)
                lf = "GmbH" if lang == "DE" else "Ltd"
                nm = f"{vroots[(vseq * 3) % len(vroots)]} {vsecs[(vseq * 5) % len(vsecs)]} {lf}"
                st = f"{streets[(vseq * 4) % len(streets)]} {200 + vseq}"
                a = dict(name=nm, legal_form=lf, street=st, city=city, postal_code=postal, country=ctry)
                b = dict(a)
                b["name"] = nm.upper()
                if kind == "ctl_all_null_block":
                    a["country"] = ""
                    b["country"] = ""
                else:
                    b["country"] = alt_ctry
                for idx, row in enumerate((a, b)):
                    rid = f"H9RV-CTL-{vseq:03d}-{idx}"
                    out["vendors"][0].append({"row_id": rid, **row})
                    out["vendors"][1].append({"row_id": rid, "entity_id": eid})
                    out["vendors"][2].append({"row_id": rid, "language": lang, "cohort": "vendors", "challenge": kind, "report_only": "true"})

    # 6 material control pairs = 12 rows (3 EN + 3 DE: all_null_block & null_fields)
    mseq = 0
    for lang in ("EN", "DE"):
        for kind, count in [("ctl_all_null_block", 2 if lang == "EN" else 1), ("ctl_null_fields", 1 if lang == "EN" else 2)]:
            for _ in range(count):
                mseq += 1
                eid = f"H9CTL-M-{mseq:03d}"
                ft = vocab.MATERIAL_FAMILIES[(mseq * 3) % len(vocab.MATERIAL_FAMILIES)]
                fam = ft[0] if lang == "DE" else ft[1]
                ser = ft[2]
                desc = f"{fam} {ser} DN{vocab.DNS[mseq % 9]} PN{vocab.PNS[mseq % 5]} L{vocab.LENGTHS[mseq % 7]}mm {vocab.GRADES[mseq % 5]} {vocab.SEALS[mseq % 4]}"
                a = dict(description=desc, family=fam, series=ser, language=lang)
                b = dict(a)
                b["description"] = desc.upper().replace("MM", "mm")
                if kind == "ctl_all_null_block":
                    a["language"] = ""
                    b["language"] = ""
                else:
                    b["family"] = ""
                    b["series"] = ""
                for idx, row in enumerate((a, b)):
                    rid = f"H9RM-CTL-{mseq:03d}-{idx}"
                    out["materials"][0].append({"row_id": rid, **row})
                    out["materials"][1].append({"row_id": rid, "entity_id": eid})
                    out["materials"][2].append({"row_id": rid, "language": lang, "cohort": "materials", "challenge": kind, "report_only": "true"})

    return out


# ---------------------------------------------------------------------------
# Blocks, Manifest, Exclusions, Data Card, Checksums
# ---------------------------------------------------------------------------

def write_csv(path: Path, rows: list[dict[str, Any]], fields: list[str]) -> None:
    with path.open("w", newline="", encoding="utf-8") as handle:
        writer = csv.DictWriter(handle, fieldnames=fields, lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


def compute_blocks(
    cohort_rows: dict[str, list[dict[str, str]]],
    meta_by_id: dict[str, dict[str, str]],
) -> list[dict[str, str]]:
    block_by_map = {"customers": "country", "vendors": "country", "materials": "language"}

    # Assign execution unit name per row
    exec_rows: dict[str, list[tuple[dict[str, str], dict[str, str]]]] = defaultdict(list)
    for cohort, rows in cohort_rows.items():
        for r in rows:
            m = meta_by_id[r["row_id"]]
            if m["report_only"] == "false":
                unit = f"{cohort}_{m['language']}"
            elif m["challenge"] == "mixed_language":
                unit = f"{cohort}_mixed_report"
            elif m["challenge"] == "stress60":
                unit = f"{cohort}_{m['language']}_stress60_report"
            else:
                unit = f"{cohort}_{m['language']}_controls_report"
            exec_rows[unit].append((r, m))

    blocks_out: list[dict[str, str]] = []
    for unit, items in sorted(exec_rows.items()):
        cohort = items[0][1]["cohort"]
        bcol = block_by_map[cohort]
        key_counts = Counter((r.get(bcol) or "") for r, _ in items)
        for r, m in items:
            bkey = r.get(bcol) or ""
            blocks_out.append({
                "row_id": r["row_id"],
                "cohort": cohort,
                "language": m["language"],
                "report_only": m["report_only"],
                "execution_unit": unit,
                "block_by": bcol,
                "block_key": bkey,
                "is_null_block": "true" if bkey == "" else "false",
                "block_size_in_execution": str(key_counts[bkey]),
            })
    return blocks_out


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    prior = exclusions.collect_prior_ledger()

    cust_rows: list[dict[str, str]] = []
    vend_rows: list[dict[str, str]] = []
    mat_rows: list[dict[str, str]] = []
    truth_rows: list[dict[str, str]] = []
    meta_rows: list[dict[str, str]] = []

    # 1. Six core cohorts (690 rows each = 4,140 core rows)
    for lang, off in [("EN", 10000), ("DE", 20000)]:
        ce = build_customer_entities(lang, off)
        r, t, m = expand_customer_rows(ce, "H9C")
        cust_rows.extend(r)
        truth_rows.extend(t)
        meta_rows.extend(m)

        ve = build_vendor_entities(lang, off)
        r, t, m = expand_vendor_rows(ve, "H9V")
        vend_rows.extend(r)
        truth_rows.extend(t)
        meta_rows.extend(m)

        me = build_material_entities(lang, off)
        r, t, m = expand_material_rows(me, "H9M")
        mat_rows.extend(r)
        truth_rows.extend(t)
        meta_rows.extend(m)

    # 2. Separate report-only cohorts (120 + 600 + 120 = 840 rows)
    for builder in (build_mixed_language_rows, build_stress60_rows, build_control_rows):
        bundle = builder()
        cust_rows.extend(bundle["customers"][0])
        truth_rows.extend(bundle["customers"][1])
        meta_rows.extend(bundle["customers"][2])

        vend_rows.extend(bundle["vendors"][0])
        truth_rows.extend(bundle["vendors"][1])
        meta_rows.extend(bundle["vendors"][2])

        mat_rows.extend(bundle["materials"][0])
        truth_rows.extend(bundle["materials"][1])
        meta_rows.extend(bundle["materials"][2])

    meta_by_id = {m["row_id"]: m for m in meta_rows}
    blocks_rows = compute_blocks(
        {"customers": cust_rows, "vendors": vend_rows, "materials": mat_rows},
        meta_by_id,
    )

    write_csv(OUT / "customers.csv", cust_rows, CUSTOMER_COLS)
    write_csv(OUT / "vendors.csv", vend_rows, VENDOR_COLS)
    write_csv(OUT / "materials.csv", mat_rows, MATERIAL_COLS)
    write_csv(OUT / "truth.csv", truth_rows, ["row_id", "entity_id"])
    write_csv(OUT / "metadata.csv", meta_rows, ["row_id", "language", "cohort", "challenge", "report_only"])
    write_csv(
        OUT / "blocks.csv",
        blocks_rows,
        ["row_id", "cohort", "language", "report_only", "execution_unit", "block_by", "block_key", "is_null_block", "block_size_in_execution"],
    )
    write_csv(OUT / "exclusions.csv", prior.exclusion_rows, ["domain", "split", "value"])

    # Manifest pinning freeze commit, generator hashes, seeds, licenses, source hashes, row counts, schema
    gen_dir = Path(__file__).resolve().parent
    gen_hashes = {
        p.name: hashlib.sha256(p.read_bytes()).hexdigest()
        for p in sorted(gen_dir.glob("*.py"))
        if p.name != "__pycache__"
    }
    row_counts = {
        "total": len(meta_rows),
        "core": sum(1 for m in meta_rows if m["report_only"] == "false"),
        "report_only": sum(1 for m in meta_rows if m["report_only"] == "true"),
        "by_cohort": {
            "customers": len(cust_rows),
            "vendors": len(vend_rows),
            "materials": len(mat_rows),
        },
        "by_challenge": dict(sorted(Counter(m["challenge"] for m in meta_rows).items())),
        "core_by_cohort_language": {
            f"{c}_{l}": sum(1 for m in meta_rows if m["cohort"] == c and m["language"] == l and m["report_only"] == "false")
            for c in ("customers", "vendors", "materials")
            for l in ("EN", "DE")
        },
    }
    manifest = {
        "split": "heldout9",
        "freeze_commit": FREEZE_COMMIT,
        "generator_commit": FREEZE_COMMIT,
        "generator_sha256": gen_hashes,
        "seeds": SEEDS,
        "licenses": {
            "authored_vocabulary": "CC0-1.0",
            "generator_scripts": "MIT",
        },
        "source_hashes": prior.source_files,
        "row_counts": row_counts,
        "schema": {
            "customers.csv": CUSTOMER_COLS,
            "vendors.csv": VENDOR_COLS,
            "materials.csv": MATERIAL_COLS,
            "truth.csv": ["row_id", "entity_id"],
            "metadata.csv": ["row_id", "language", "cohort", "challenge", "report_only"],
            "blocks.csv": ["row_id", "cohort", "language", "report_only", "execution_unit", "block_by", "block_key", "is_null_block", "block_size_in_execution"],
            "exclusions.csv": ["domain", "split", "value"],
        },
    }
    (OUT / "manifest.json").write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    print(json.dumps(row_counts, indent=2))


if __name__ == "__main__":
    main()
