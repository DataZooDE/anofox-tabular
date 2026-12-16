"""Structural and damaged-fixture checks; pinned phone oracle plus structural checks, no scoring."""
import csv
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
sys.dont_write_bytecode = True
import classify_aliases_dev_v3 as classifier
import frozen_alias_rule as rule
ROOT = Path(__file__).resolve().parents[2]
SQL = (ROOT / 'tools/text_fixtures/check_match_dev_v3.sql').read_bytes()

def check(root):
    return subprocess.run(['duckdb', '-no-agent'], input=SQL, cwd=root,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT)

def alter_csv(path, change):
    with path.open(newline='', encoding='utf-8') as stream:
        reader = csv.DictReader(stream)
        fields, rows = reader.fieldnames, list(reader)
    fields, rows = change(fields, rows)
    with path.open('w', newline='', encoding='utf-8') as stream:
        writer = csv.DictWriter(stream, fieldnames=fields, lineterminator='\n')
        writer.writeheader(); writer.writerows(rows)

class DevelopmentFixtures(unittest.TestCase):
    def test_structural_green(self):
        result = check(ROOT)
        self.assertEqual(result.returncode, 0, result.stdout.decode()[-4000:])

    def test_phone_oracle(self):
        result = subprocess.run(['uv', 'run', '--script',
                                 'tools/text_fixtures/test_dev_v3_phones.py'],
                                cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.assertEqual(result.returncode, 0, result.stdout.decode())

    def test_frozen_labels(self):
        with (classifier.DATA / 'company_link_truth.csv').open(newline='', encoding='utf-8') as stream:
            self.assertEqual(list(csv.DictReader(stream)), classifier.classified_rows())

    def test_frozen_rule_boundaries(self):
        cases = [
            ('Aster Birch Cedar GmbH', 'ABC AG', 'visible_link'),
            ('The Aster Birch Cedar GmbH', 'ABC AG', 'visible_link'),
            ('XY GmbH', 'XY Gesellschaft mit beschränkter Haftung', 'visible_link'),
            ('XY AG', 'XY Aktiengesellschaft', 'visible_link'),
            ('XY OHG', 'XY offene Handelsgesellschaft', 'visible_link'),
            ('XY LLC', 'XY Limited Liability Company', 'visible_link'),
            ('Amberstone Pumps GmbH', 'Amberstone Valves AG', 'visible_link'),
            ('ABCDEFGHIJ GmbH', 'ABCDEFGHIK AG', 'visible_link'),
            ('ABCDEFGHX GmbH', 'ABCDEFGHY AG', 'no_visible_link'),
            ('Global Trading GmbH', 'Global Trading AG', 'no_visible_link'),
            ('GmbH', 'AG', 'no_visible_link'), ('', '', 'no_visible_link'),
            ('Aster GmbH', 'Cedar AG', 'no_visible_link'),
            ('2024 Aster GmbH', '2024 Cedar AG', 'no_visible_link'),
            ('Ａmberstone GmbH', 'Amberstone AG', 'visible_link'),
            ('Aster Birch GmbH', 'XABY AG', 'no_visible_link'),
        ]
        for left, right, expected in cases:
            with self.subTest(left=left, right=right):
                self.assertEqual(rule.alias_link(left, right), expected)
                self.assertEqual(rule.alias_link(right, left), expected)
        self.assertEqual(rule.orthographic_similarity('abcdefghij', 'abcdefghik'), .9)
        self.assertLess(rule.orthographic_similarity('abcdefghx', 'abcdefghy'), .9)

    def test_damage_is_rejected(self):
        with tempfile.TemporaryDirectory(prefix='match-dev-v3-test-') as name:
            root = Path(name)
            fixtures = root / 'tools/text_fixtures'
            fixtures.mkdir(parents=True)
            for path in (ROOT / 'tools/text_fixtures').iterdir():
                if path.name != 'sources': (fixtures / path.name).symlink_to(path, target_is_directory=path.is_dir())
            sources = fixtures / 'sources'; sources.mkdir()
            for path in (ROOT / 'tools/text_fixtures/sources').iterdir():
                if path.name == 'match_dev_v3': shutil.copytree(path, sources / path.name)
                else: (sources / path.name).symlink_to(path, target_is_directory=path.is_dir())
            text = root / 'test/data/text'; text.mkdir(parents=True)
            for path in (ROOT / 'test/data/text').iterdir():
                if path.name == 'match_dev_v3': shutil.copytree(path, text / path.name)
                else: (text / path.name).symlink_to(path, target_is_directory=path.is_dir())
            data = text / 'match_dev_v3'
            probes = [
                ('vendor schema', 'vendors_en.csv', lambda f, r: (f + ['unexpected'], [dict(x, unexpected='bad') for x in r]), 'vendor loader schema'),
                ('vendor gold', 'vendor_en_pairs.csv', lambda f, r: (f, [dict(r[0], is_match='false')] + r[1:]), '46 positive and 138 negative'),
                ('vendor ledger', 'exclusions.csv', lambda f, r: (f, [x for x in r if x['entity_id']!='D3VEN0000']), 'vendor exclusion ledger complete'),
                ('vendor endpoint', 'vendor_en_pairs.csv', lambda f, r: (f, [dict(r[0], left_text='wrong company')] + r[1:]), 'vendor endpoints and gold agree'),
                ('missing row', 'customers.csv', lambda f, r: (f, r[1:]), '1500 unique'),
                ('schema', 'customers.csv', lambda f, r: (f + ['unexpected'], [dict(x, unexpected='bad') for x in r]), 'customer loader schema'),
                ('wrong customer gold', 'customer_pairs.csv', lambda f, r: (f, [dict(r[0], is_match='false' if r[0]['is_match']=='true' else 'true')] + r[1:]), 'candidate'),
                ('wrong apartment gold', 'address_pairs.csv', lambda f, r: (f, [dict(x, is_match='true') if x['difficulty']=='same_address_different_unit' else x for x in r]), 'address gold'),
                ('missing ledger entry', 'exclusions.csv', lambda f, r: (f, r[1:]), 'reserved for heldout6'),
            ]
            for title, file, change, error in probes:
                with self.subTest(probe=title):
                    path = data / file; original = path.read_bytes()
                    alter_csv(path, change)
                    result = check(root)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn(error.encode(), result.stdout)
                    path.write_bytes(original)
            # Inject a previously held-out LEI into an unused reference row so
            # endpoint/alias coverage stays valid until the disjointness check.
            used = set()
            with (data / 'company_pairs.csv').open() as stream:
                for r in csv.DictReader(stream): used.update((r['lei'], r['other_lei']))
            path = sources / 'match_dev_v3/gleif_candidates.jsonl'
            original = path.read_bytes(); rows = [json.loads(x) for x in original.splitlines()]
            old = json.loads((ROOT / 'tools/text_fixtures/sources/gleif_de_heldout5.jsonl').read_text().splitlines()[0])['lei']
            next(r for r in rows if r['lei'] not in used)['lei'] = old
            path.write_text(''.join(json.dumps(r, ensure_ascii=False)+'\n' for r in rows))
            result = check(root)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn(b'disjoint from every earlier source', result.stdout)
            path.write_bytes(original)
            self.assertEqual(check(root).returncode, 0)

    def test_product_kind_hash_freeze(self):
        data = ROOT / 'test/data/text/match_dev_v3'
        hashes = dict(line.split(maxsplit=1)[::-1]
                      for line in (data / 'SHA256SUMS').read_text().splitlines())
        for path in data.glob('product_kind_*.csv'):
            with self.subTest(file=path.name):
                self.assertEqual(hashlib.sha256(path.read_bytes()).hexdigest(),
                                 hashes.get(str(path.relative_to(ROOT))))

    def test_product_kind_damage_is_rejected(self):
        sql = (ROOT / 'tools/text_fixtures/check_product_kind_dev_v3.sql').read_bytes()
        with tempfile.TemporaryDirectory(prefix='product-kind-dev-v3-') as name:
            root = Path(name)
            (root / 'tools').symlink_to(ROOT / 'tools', target_is_directory=True)
            text = root / 'test/data/text'; text.mkdir(parents=True)
            for path in (ROOT / 'test/data/text').iterdir():
                if path.name == 'match_dev_v3': shutil.copytree(path, text / path.name)
                else: (text / path.name).symlink_to(path, target_is_directory=path.is_dir())
            data = text / 'match_dev_v3'
            probes = [
                ('series mismatch', 'product_kind_pairs.csv',
                 lambda f, r: (f, [dict(x, left_text=x['left_text'].replace('VARO','OTHER')) for x in r]),
                 'same series and exact attributes'),
                ('attribute mismatch', 'product_kind_pairs.csv',
                 lambda f, r: (f, [dict(x, left_text=x['left_text'].replace('DN50','DN65')) for x in r]),
                 'same series and exact attributes'),
                ('positive gold', 'product_kind_pairs.csv',
                 lambda f, r: (f, [dict(x, is_match='false') if x['is_match']=='true' else x for x in r]),
                 'gold agrees with identity'),
                ('AUC contamination', 'product_kind_cases.csv',
                 lambda f, r: (f, [dict(x, include_in_auc='true') if x['cohort']=='d' else x for x in r]),
                 'MTART conflicts are report only'),
                ('family fold leakage', 'product_kind_cases.csv',
                 lambda f, r: (f, [dict(r[0], fold=str((int(r[0]['fold'])+1)%5))]+r[1:]),
                 'semantic families never cross folds'),
                ('template hash', 'product_kind_cases.csv',
                 lambda f, r: (f, [dict(r[0], template_id='wrong')]+r[1:]),
                 'template hashes recompute'),
                ('missing reservation', 'exclusions.csv',
                 lambda f, r: (f, [x for x in r if x['entity_domain']!='product_kind_family']),
                 'reserved for heldout6'),
                ('inflated template count', 'product_kind_audit.csv',
                 lambda f, r: (f, [dict(r[0], distinct_templates='999')]+r[1:]),
                 'audit matches payload'),
            ]
            for title, file, change, error in probes:
                with self.subTest(probe=title):
                    path = data / file; original = path.read_bytes()
                    alter_csv(path, change)
                    result = subprocess.run(['duckdb', '-no-agent'], input=sql, cwd=root,
                                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn(error.encode(), result.stdout, result.stdout.decode()[-1500:])
                    path.write_bytes(original)

    def test_material_damage_is_rejected(self):
        material_sql = (ROOT / 'tools/text_fixtures/check_materials_dev_v3.sql').read_bytes()
        with tempfile.TemporaryDirectory(prefix='material-dev-v3-test-') as name:
            root = Path(name)
            (root / 'tools').symlink_to(ROOT / 'tools', target_is_directory=True)
            text = root / 'test/data/text'; text.mkdir(parents=True)
            for path in (ROOT / 'test/data/text').iterdir():
                if path.name == 'match_dev_v3': shutil.copytree(path, text / path.name)
                else: (text / path.name).symlink_to(path, target_is_directory=path.is_dir())
            data = text / 'match_dev_v3'
            originals = {p.name: p.read_bytes() for p in data.glob('*.csv')}
            def run():
                return subprocess.run(['duckdb', '-no-agent'], input=material_sql, cwd=root,
                                      stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            def mutate(file, change):
                alter_csv(data / file, lambda f, r: (f, change(r)))
            def overlength():
                mutate('material_makt.csv', lambda r: [dict(r[0], MAKTX='X'*41, MAKTG='X'*41)] + r[1:])
            def wrong_grade():
                with (data / 'material_makt.csv').open() as stream:
                    row = next(r for r in csv.DictReader(stream) if '1.4301' in r['MAKTX'])
                def change(rows):
                    return [dict(r, MAKTX=r['MAKTX'].replace('1.4301','1.4571'), MAKTG=r['MAKTG'].replace('1.4301','1.4571'))
                            if r['MATNR']==row['MATNR'] and r['SPRAS']==row['SPRAS'] and r.get('variant','canonical')=='canonical' else r for r in rows]
                mutate('material_makt.csv', change)
                mutate('material_observations.csv', change)
            def self_bom():
                with (data / 'material_mast.csv').open() as stream:
                    parents = {r['STLNR']:r['MATNR'] for r in csv.DictReader(stream)}
                mutate('material_stpo.csv', lambda r: [dict(r[0], IDNRK=parents[r[0]['STLNR']])] + r[1:])
            def fake_bom_label():
                with (data / 'material_pairs.csv').open() as stream:
                    key = next(r['pair_id'] for r in csv.DictReader(stream) if r['difficulty']=='easy')
                mutate('material_pairs.csv', lambda rows: [dict(r,difficulty='bom_parent_component') if r['pair_id']==key else r for r in rows])
            def missing_material_exclusion():
                with (data / 'exclusions.csv').open() as stream:
                    key = next(r['entity_id'] for r in csv.DictReader(stream) if r['entity_domain']=='material')
                mutate('exclusions.csv', lambda rows: [r for r in rows if r['entity_id']!=key])
            def old_request():
                with (ROOT / 'test/data/text/materials_messy_heldout5.csv').open() as stream:
                    old = next(csv.DictReader(stream))['description']
                mutate('materials_messy.csv', lambda rows: [dict(rows[0],description=old)]+rows[1:])
            def wrong_projection():
                with (data / 'materials_messy.csv').open() as stream:
                    row = next(r for r in csv.DictReader(stream) if r['cross_language']=='true' and r['language']=='EN')
                with (data / 'material_makt.csv').open() as stream:
                    body = next(r['MAKTX'] for r in csv.DictReader(stream) if r['MATNR']==row['material_no'] and r['SPRAS']=='E')
                mutate('materials_catalogue.csv', lambda rows: [dict(r,canonical_en=body) if r['material_no']==row['material_no'] else r for r in rows])
            probes = [(overlength,'MAKT bilingual keys'), (wrong_grade,'all specification values survive'),
                      (self_bom,'cannot self-reference'), (fake_bom_label,'BOM hard negatives are real'),
                      (missing_material_exclusion,'all MATNRs and text families'),
                      (old_request,'surfaces never reuse earlier fixtures'), (wrong_projection,'cross-language exposure')]
            for mutate_files, message in probes:
                with self.subTest(probe=mutate_files.__name__):
                    mutate_files()
                    result = run()
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn(message.encode(), result.stdout, result.stdout.decode()[-1500:])
                    for file, contents in originals.items(): (data / file).write_bytes(contents)
            result = run()
            self.assertEqual(result.returncode, 0, result.stdout.decode()[-1500:])

if __name__ == '__main__':
    unittest.main()
