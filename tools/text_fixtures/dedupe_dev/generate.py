# /// script
# requires-python = ">=3.11"
# ///
"""Spent-data dedupe development clusters (design section 8).

Rebuilds spent entities from dev v3 (0ee60b3), heldout6 (44c24e0), heldout7
(123baaa) and heldout8 (89ac2d3) into labelled clusters with entity provenance.
No model, matcher or extension is invoked; no heldout9 input is read.

Partitions: dev = dev v3 + heldout6 (develop), select = heldout7 (select),
confirm = heldout8 (confirm once). Each partition has six core executions
(customers/vendors/materials x EN/DE) and one report-only execution per cohort.
Cross-partition overlapping customer emails/companies are removed from every
partition they touch; the removal is recorded in overlap_audit.json.
"""
import csv
import hashlib
import json
import random
import re
from collections import Counter, defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
TEXT = ROOT / 'test/data/text'
OUT = TEXT / 'dedupe_dev'
SEED = 202612230801
SPLITS = {
    'dev': ['match_dev_v3', 'match_heldout6'],
    'select': ['match_heldout7'],
    'confirm': ['match_heldout8'],
}
SPLIT_COMMITS = {'match_dev_v3': '0ee60b3', 'match_heldout6': '44c24e0',
                 'match_heldout7': '123baaa', 'match_heldout8': '89ac2d3'}
PREFIX = {'match_dev_v3': 'D3', 'match_heldout6': 'H6', 'match_heldout7': 'H7', 'match_heldout8': 'H8'}
CUSTOMER_FIELDS = ['person', 'company', 'street', 'unit', 'postal_code', 'city', 'country',
                   'email', 'phone', 'vat', 'iban']
VENDOR_FIELDS = ['name', 'legal_form', 'street', 'city', 'postal_code', 'country']
MATERIAL_FIELDS = ['description', 'family', 'series']
META = ['row_id', 'entity_id', 'language', 'challenge', 'report_only', 'source_split', 'source_entity',
        'transformation', 'seed']
SIZES = {'singleton': 1, 'pair': 2, 'triple': 3, 'quad': 4, 'five': 5, 'eight': 8}
STRESS = 60
SEALS = {'EPDM': ['EPDM', 'Ethylen-Propylen-Dien-Kautschuk', 'ethylene propylene diene rubber'],
         'NITRIL': ['NITRIL', 'NBR', 'nitrile rubber'],
         'PTFE': ['PTFE', 'Polytetrafluorethylen', 'polytetrafluoroethylene']}
ABBREV = [('straße', 'str.'), ('Str.', 'str.'), ('Road', 'Rd'), ('Street', 'St.'), ('Avenue', 'Ave'),
          ('Lane', 'Ln'), ('Technik', 'Techn.'), ('Engineering', 'Eng.')]
STREETS = {'DE': ['Industriestraße', 'Hafenstraße', 'Werkstraße', 'Lagerstraße'],
           'GB': ['Industrial Road', 'Harbour Road', 'Works Lane', 'Warehouse Street'],
           'US': ['Industrial Road', 'Harbor Road', 'Works Lane', 'Warehouse Street']}
PROFILES = [('singleton', 3), ('pair', 3), ('triple', 2), ('quad', 1), ('five', 1), ('eight', 1)]


def read(split, name):
    with (TEXT / split / name).open(newline='') as handle:
        return list(csv.DictReader(handle))


def sha(text):
    return hashlib.sha256(text.encode('utf-8')).hexdigest()


def rng(*key):
    return random.Random(SEED + int(sha('|'.join(map(str, key)))[:12], 16))


def pick(profiles, r):
    total = sum(w for _, w in profiles)
    x = r.randrange(total)
    for name, w in profiles:
        if x < w:
            return name
        x -= w
    return profiles[-1][0]


# --- spent perturbation rules (noise vocabulary of the spent splits) -------------

def typo(text, r):
    letters = [i for i, c in enumerate(text[1:-1], 1) if c.isalpha()]
    if not letters:
        return text
    pos = r.choice(letters)
    kind = r.randrange(3)
    if kind == 0:
        return text[:pos] + text[pos + 1] + text[pos] + text[pos + 2:]
    if kind == 1:
        return text[:pos] + text[pos + 1:]
    return text[:pos] + text[pos] + text[pos:]


def case(text, r):
    return text.upper() if r.randrange(2) else text.lower()


def initial(person):
    parts = person.split()
    if not parts[0]:
        return person
    parts[0] = parts[0][0] + '.'
    return ' '.join(parts)


def swapped(person):
    parts = person.split()
    if len(parts) < 2:
        return person
    return parts[1] + ', ' + parts[0] + (' ' + ' '.join(parts[2:]) if len(parts) > 2 else '')


def abbreviate(text, r):
    for a, b in ABBREV:
        if a in text and r.randrange(2):
            text = text.replace(a, b)
    return text


def translit(text):
    return text.translate(str.maketrans('äöüÄÖÜ', 'aouAOU'))


def address_typo(text, r):
    """Letter typo in the street name only (spent 'Hihg Street' pattern); the house
    number identifies the residence and must never change within an entity."""
    name, _, number = text.rpartition(' ')
    return typo(name, r) + ' ' + number


def email_changed(email, r):
    local, _, domain = email.partition('@')
    if not domain:
        return email
    return 'new.' + local.rpartition('.')[0] + '.' + str(r.randrange(1, 999)) + '@' + domain


CUSTOMER_STAGES = ['case', 'typo', 'abbreviate', 'translit', 'address_typo', 'drop_secondary', 'initial', 'swapped']


def perturb_customer(row, stage, r):
    label = CUSTOMER_STAGES[stage % len(CUSTOMER_STAGES)]
    out = dict(row)
    if label == 'case':
        out['person'] = case(row['person'], r)
        out['company'] = row['company'].upper()
    elif label == 'typo':
        out['person'] = typo(row['person'], r)
        out['city'] = typo(row['city'], r)
    elif label == 'abbreviate':
        out['street'] = abbreviate(row['street'], r)
        out['company'] = abbreviate(row['company'], r)
    elif label == 'translit':
        out['person'] = translit(row['person'])
        out['street'] = translit(row['street'])
    elif label == 'address_typo':
        out['street'] = address_typo(row['street'], r)
    elif label == 'drop_secondary':
        # missing values never conflict; a changed email is the report-only
        # changed_contact control, never an in-cluster transformation
        out['phone'] = ''
        out['unit'] = ''
    elif label == 'initial':
        out['person'] = initial(row['person'])
    else:
        out['person'] = swapped(row['person'])
    return out, label


NAME_STAGES = ['case', 'typo', 'abbreviate', 'reorder']


def perturb_name(name, stage, r):
    label = NAME_STAGES[stage % len(NAME_STAGES)]
    if label == 'case':
        return case(name, r), label
    if label == 'typo':
        return typo(name, r), label
    if label == 'abbreviate':
        return abbreviate(name, r), label
    head, _, legal = name.rpartition(' ')
    return legal + ' ' + head, label


MATERIAL_STAGES = ['case', 'unit_spelling', 'reorder', 'seal_alias', 'typo']


def perturb_material(text, stage, r):
    label = MATERIAL_STAGES[stage % len(MATERIAL_STAGES)]
    if label == 'case':
        return case(text, r), label
    if label == 'unit_spelling':
        m = re.search(r'L(\d+)mm', text)
        if m:
            return text[:m.start()] + m.group(1) + ' mm' + text[m.end():], label
        return text.replace(' mm', 'mm'), label
    if label == 'reorder':
        head, _, tail = text.partition(' ')
        return tail + ' ' + head, label
    if label == 'seal_alias':
        for names in SEALS.values():
            for n in names:
                if n in text:
                    return text.replace(n, r.choice(names)), label
        return text, label
    # a typo must never touch identifying attributes (DN/PN/L/grade): letters of the product word only
    head, _, tail = text.partition(' ')
    return typo(head, r) + ' ' + tail, label


def variants(base, size, chain, perturb, r):
    """Variant 0 is the base; chains accumulate stages, non-chains perturb the base."""
    out = [(dict(base) if isinstance(base, dict) else base, 'canonical')]
    current = base
    for stage in range(1, size):
        current, label = perturb(current if chain else base, stage, r)
        out.append((current, label + ('+chain' if chain else '')))
    return out


# --- customers --------------------------------------------------------------------

def load_customers(splits):
    entities, rows, meta, cases = defaultdict(list), {}, {}, {}
    for split in splits:
        for c in read(split, 'customer_cases.csv'):
            entities[PREFIX[split] + ':' + c['entity_id']].append(PREFIX[split] + ':' + c['record_id'])
        for row in read(split, 'customers.csv'):
            rows[PREFIX[split] + ':' + row['record_id']] = row
        for e in read(split, 'customer_entities.csv'):
            meta[PREFIX[split] + ':' + e['entity_id']] = dict(e, source_split=split)
        for c in read(split, 'customer_cases.csv'):
            cases[PREFIX[split] + ':' + c['record_id']] = c
            meta.setdefault(PREFIX[split] + ':' + c['entity_id'], {})['challenge'] = c['challenge']
    return entities, rows, meta, cases


def overlap_audit(parts):
    """Keys (emails, companies) that occur in more than one partition."""
    seen = defaultdict(set)
    for part, (entities, rows, meta, cases) in parts.items():
        for ids in entities.values():
            for rid in ids:
                for k in identity_keys(rows[rid]):
                    seen[k].add(part)
    return {k: v for k, v in seen.items() if len(v) > 1}


def identity_keys(row):
    keys = []
    if row.get('email'):
        keys.append('email:' + row['email'].lower())
    if row.get('company'):
        keys.append('company:' + row['company'].lower())
    return keys


def build_customers(part, splits, shared):
    entities, rows, meta, cases = load_customers(splits)
    out, removed = [], []
    for eid, ids in sorted(entities.items()):
        keys = {k for rid in ids for k in identity_keys(rows[rid])}
        if keys & set(shared):
            removed.append(dict(entity_id=eid, keys=';'.join(sorted(keys & set(shared)))))
            continue
        base = rows[ids[0]]
        lang, challenge = base['language'], meta[eid]['challenge']
        r = rng('cust', eid)
        shape = pick(PROFILES, r)
        chain = shape in ('triple', 'quad', 'five', 'eight') and r.randrange(2) == 0
        spent = [(rows[rid], 'spent:' + cases[rid]['noise']) for rid in ids]
        extra = variants(base, SIZES[shape], chain, perturb_customer, r)[len(spent):]
        rows_out = spent + [(v, l) for v, l in extra]
        challenge = challenge if challenge != 'ordinary' else ('chain' if chain else 'ordinary')
        for i, (row, label) in enumerate(rows_out):
            out.append(dict(row_id=f'{eid.split(":")[0]}DC{sha(eid)[:12]}{i}', entity_id=eid, language=lang,
                            challenge=challenge, report_only='false', source_split=meta[eid]['source_split'],
                            source_entity=eid.split(':')[1], transformation=label, seed=SEED,
                            **{k: row[k] for k in CUSTOMER_FIELDS}))
    return out, removed


def build_stress_customers(splits):
    """One 60-row stress group per split: combinatorial variants of one ordinary entity."""
    entities, rows, meta, cases = load_customers(splits)
    out = []
    for split in splits:
        candidates = [e for e in sorted(entities) if e.startswith(PREFIX[split]) and meta[e]['challenge'] == 'ordinary']
        if not candidates:
            continue
        eid = candidates[len(candidates) // 2]
        base = rows[entities[eid][0]]
        r = rng('stress-c', eid)
        sid = eid + ':stress'
        for i in range(STRESS):
            v, label = perturb_customer(base, i % len(CUSTOMER_STAGES), r)
            v['person'] = [v['person'], v['person'].upper(), v['person'].lower()][i % 3]
            out.append(dict(row_id=f'{PREFIX[split]}SC{sha(sid)[:12]}{i:02d}', entity_id=sid, language=base['language'],
                            challenge='stress60', report_only='false', source_split=split,
                            source_entity=eid.split(':')[1], transformation=f'{label}+c{i % 3}', seed=SEED,
                            **{k: v[k] for k in CUSTOMER_FIELDS}))
    return out


# --- vendors ----------------------------------------------------------------------

def load_vendors(split):
    """Unified vendor records; dev v3 carries no country, so it follows the legal form."""
    if split == 'match_dev_v3':
        truth = {t['record_id']: t['entity_id'] for t in read(split, 'vendors_en_truth.csv')}
        rows = read(split, 'vendors_en.csv')
    else:
        truth = {t['record_id']: t['entity_id'] for t in read(split, 'vendors_truth.csv')}
        rows = read(split, 'vendors.csv')
    out = []
    for v in rows:
        legal = v['legal_form']
        country = v.get('country') or ('US' if legal in ('LLC', 'Inc') else 'GB')
        out.append(dict(v, entity_id=truth[v['record_id']], country=country, source_split=split))
    return out


def vendor_address(eid, lang, country, locations):
    r = rng('vaddr', eid)
    loc = locations[country][r.randrange(len(locations[country]))]
    street = f"{STREETS[country][r.randrange(4)]} {10 + r.randrange(190)}"
    return dict(street=street, city=loc['city'], postal_code=loc['postal_code'])


def build_vendors(splits, locations):
    out = []
    groups = defaultdict(list)
    for split in splits:
        for v in load_vendors(split):
            groups[PREFIX[split] + ':' + v['entity_id']].append(v)
    for eid, members in sorted(groups.items()):
        base = members[0]
        r = rng('vend', eid)
        address = vendor_address(eid, base['language'], base['country'], locations)
        shape = pick(PROFILES, r)
        chain = shape in ('triple', 'quad', 'five', 'eight') and r.randrange(2) == 0
        spent = [(m['name'], 'spent:' + ('canonical' if m is base else 'duplicate')) for m in members]
        extra = variants(base['name'], SIZES[shape], chain, perturb_name, r)[len(spent):]
        for i, (name, label) in enumerate(spent + extra):
            out.append(dict(row_id=f'{eid.split(":")[0]}DV{sha(eid)[:12]}{i}', entity_id=eid, language=base['language'],
                            challenge='chain' if chain else 'ordinary', report_only='false',
                            source_split=base['source_split'], source_entity=eid.split(':')[1], transformation=label,
                            seed=SEED, name=name, legal_form=base['legal_form'], country=base['country'], **address))
    return out


def build_stress_vendors(splits, locations):
    out = []
    groups = defaultdict(list)
    for split in splits:
        for v in load_vendors(split):
            groups[PREFIX[split] + ':' + v['entity_id']].append(v)
    for split in splits:
        for lang in ('DE', 'EN'):
            candidates = [e for e in sorted(groups) if e.startswith(PREFIX[split]) and groups[e][0]['language'] == lang]
            if not candidates:
                continue
            eid = candidates[len(candidates) // 2]
            base = groups[eid][0]
            r = rng('stress-v', eid)
            address = vendor_address(eid, lang, base['country'], locations)
            sid = eid + ':stress'
            for i in range(STRESS):
                name, label = perturb_name(base['name'], i % len(NAME_STAGES), r)
                name = [name, name.upper(), name.lower()][i % 3]
                out.append(dict(row_id=f'{PREFIX[split]}SV{sha(sid)[:12]}{i:02d}', entity_id=sid, language=lang,
                                challenge='stress60', report_only='false', source_split=split,
                                source_entity=eid.split(':')[1], transformation=f'{label}+c{i % 3}', seed=SEED,
                                name=name, legal_form=base['legal_form'], country=base['country'], **address))
    return out


# --- materials --------------------------------------------------------------------

def build_materials(splits):
    """dev v3 materials are single-row request/catalogue cases without duplicate
    structure; only the heldout-style equipment splits carry clusterable keys."""
    out = []
    for split in splits:
        if split == 'match_dev_v3':
            continue
        fams = {f['family_id']: f for f in read(split, 'material_families.csv')}
        surfaces = defaultdict(dict)
        languages = {c['pair_id']: c['language'] for c in read(split, 'pair_cases.csv')}
        for p in read(split, 'material_pairs.csv'):
            if p['difficulty'] == 'duplicate':
                lang = languages[p['pair_id']]
                surfaces[p['left_id']][lang] = p['left_text']
                surfaces[p['right_id']][lang] = p['right_text']
        groups = defaultdict(list)
        for m in read(split, 'materials.csv'):
            groups[(m['family_id'], m['series'], m['key'])].append(m)
        for (fam, series, key), members in sorted(groups.items()):
            for lang in ('DE', 'EN'):
                text = next((surfaces[m['MATNR']][lang] for m in members if lang in surfaces.get(m['MATNR'], {})), None)
                if text is None:
                    continue
                eid = f'{PREFIX[split]}:mat:{fam}:{series}:{key}:{lang}'
                r = rng('mat', eid)
                shape = pick(PROFILES, r)
                chain = shape in ('triple', 'quad', 'five', 'eight') and r.randrange(2) == 0
                for i, (t, label) in enumerate(variants(text, SIZES[shape], chain, perturb_material, r)):
                    out.append(dict(row_id=f'{PREFIX[split]}DM{sha(eid)[:14]}{i}', entity_id=eid, language=lang,
                                    challenge='chain' if chain else 'ordinary', report_only='false',
                                    source_split=split, source_entity=f'{fam}/{series}/{key}', transformation=label,
                                    seed=SEED, description=t, family=fams[fam]['canonical_' + lang.lower()], series=series))
    return out


def build_mixed_materials(splits):
    """Cross-language duplicate surfaces: mixed-language entities, report-only."""
    out = []
    for split in splits:
        if split == 'match_dev_v3':
            continue
        fams = {f['family_id']: f for f in read(split, 'material_families.csv')}
        mats = {m['MATNR']: m for m in read(split, 'materials.csv')}
        seen = set()
        for p in read(split, 'material_pairs.csv'):
            if p['difficulty'] != 'cross_language' or p['left_id'] in seen:
                continue
            seen.add(p['left_id'])
            m = mats[p['left_id']]
            eid = f'{PREFIX[split]}:mat:mixed:{m["family_id"]}:{m["series"]}:{m["key"]}'
            for i, (lang, t) in enumerate((('DE', p['left_text']), ('EN', p['right_text']))):
                out.append(dict(row_id=f'{PREFIX[split]}RM{sha(eid)[:14]}{i}', entity_id=eid, language=lang,
                                challenge='mixed_language', report_only='true', source_split=split,
                                source_entity=m['MATNR'], transformation='spent:cross_language', seed=SEED,
                                description=t, family=fams[m['family_id']]['canonical_' + lang.lower()], series=m['series']))
    return out


# --- report-only customer controls ---------------------------------------------------

CONTROLS = ['null_fields', 'invalid_email', 'changed_contact', 'kind_conflict', 'null_block', 'inconsistent_block']


def build_controls(core):
    out = []
    pool = [c for c in core if c['challenge'] == 'ordinary' and c['transformation'] in ('canonical', 'spent:canonical')]
    r = rng('controls')
    for i in range(0, min(len(pool), 120)):
        a, b = dict(pool[i]), dict(pool[i])
        kind = CONTROLS[i % len(CONTROLS)]
        for v in (a, b):
            v['entity_id'] = a['entity_id'] + ':ctl:' + kind
            v['report_only'] = 'true'
            v['challenge'] = kind
        a['row_id'] = a['row_id'] + 'c'
        b['row_id'] = a['row_id'] + 'x'
        b['transformation'] = 'control_' + kind
        if kind == 'null_fields':
            for k in ('email', 'phone', 'vat', 'iban', 'company', 'unit'):
                b[k] = ''
        elif kind == 'invalid_email':
            b['email'] = 'not-an-email'
        elif kind == 'changed_contact':
            b['email'] = email_changed(a['email'], r) if a['email'] else ''
            b['phone'] = '+49 170 1234567' if a['country'] == 'DE' else '+44 7700 900123'
        elif kind == 'kind_conflict':
            b['person'] = a['company'] or a['person']
            b['company'] = a['person']
        elif kind == 'null_block':
            b['country'] = ''
        else:
            b['country'] = 'US' if a['country'] != 'US' else 'DE'
        out += [a, b]
    return out


# --- driver -----------------------------------------------------------------------

def write_csv(name, rows, fields):
    with (OUT / name).open('w', newline='') as handle:
        w = csv.DictWriter(handle, fieldnames=fields, lineterminator='\n', extrasaction='ignore')
        w.writeheader()
        w.writerows(rows)


def with_hash(row, fields):
    """Row hash over the ordered output columns; the hash itself is excluded."""
    payload = '|'.join(f'{k}={row.get(k, "")}' for k in fields)
    return dict(row, output_hash=sha(payload))


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    locations = defaultdict(list)
    with (ROOT / 'tools/text_fixtures/vocab/locations.csv').open() as handle:
        for row in csv.DictReader(handle):
            locations[row['country']].append(row)
    parts = {part: load_customers(splits) for part, splits in SPLITS.items()}
    shared = overlap_audit(parts)
    counts, removed_all = {}, {}
    for part, splits in SPLITS.items():
        customers, removed = build_customers(part, splits, shared)
        removed_all[part] = removed
        if part == 'dev':
            # development only: keep a seeded 55% of entities so the file stays below 2 MB
            keep = {e for e in {c['entity_id'] for c in customers} if rng('devkeep', e).randrange(100) < 55}
            customers = [c for c in customers if c['entity_id'] in keep]
        stress_c = build_stress_customers(splits)
        vendors = build_vendors(splits, locations)
        stress_v = build_stress_vendors(splits, locations)
        materials = build_materials(splits)
        mixed = build_mixed_materials(splits)
        controls = build_controls(customers)
        files = {
            'customers': customers + stress_c + controls,
            'vendors': vendors + stress_v,
            'materials': materials + mixed,
        }
        for cohort, rows in files.items():
            fields = META + {'customers': CUSTOMER_FIELDS, 'vendors': VENDOR_FIELDS, 'materials': MATERIAL_FIELDS}[cohort]
            rows = [with_hash(r, fields) for r in rows]
            write_csv(f'{part}_{cohort}.csv', rows, fields + ['output_hash'])
            counts.setdefault(part, {})[cohort] = dict(
                rows=len(rows), core=sum(r['report_only'] == 'false' for r in rows),
                report_only=sum(r['report_only'] == 'true' for r in rows),
                entities=len({r['entity_id'] for r in rows if r['report_only'] == 'false'}),
                by_language=dict(Counter(r['language'] for r in rows if r['report_only'] == 'false')),
                by_challenge=dict(Counter(r['challenge'] for r in rows)),
                sizes=dict(sorted(Counter(Counter(r['entity_id'] for r in rows if r['report_only'] == 'false').values()).items())))
    audit = dict(seed=SEED, source_commits=SPLIT_COMMITS,
                 shared_keys=sorted(shared), removed={p: removed_all[p] for p in SPLITS})
    (OUT / 'overlap_audit.json').write_text(json.dumps(audit, indent=1, sort_keys=True) + '\n')
    (OUT / 'counts.json').write_text(json.dumps(counts, indent=1, sort_keys=True) + '\n')
    print(json.dumps({p: {c: v['rows'] for c, v in d.items()} for p, d in counts.items()}))


if __name__ == '__main__':
    main()
