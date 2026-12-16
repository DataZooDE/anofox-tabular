"""Structural and damaged-fixture checks; standard library only, no scoring."""
import csv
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

if __name__ == '__main__':
    unittest.main()
