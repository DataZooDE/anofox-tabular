# /// script
# requires-python = ">=3.11"
# dependencies = ["phonenumbers==9.0.43"]
# ///
"""Independent pinned oracle: every populated development phone is intended valid."""
import csv
from pathlib import Path
import unittest
import phonenumbers as phone

ROOT = Path(__file__).resolve().parents[2]

def valid(value, region):
    try:
        return phone.is_valid_number_for_region(phone.parse(value, region), region)
    except phone.NumberParseException:
        return False

class PhoneFixtures(unittest.TestCase):
    def test_all_intended_valid(self):
        self.assertEqual(phone.__version__, '9.0.43')
        with (ROOT / 'test/data/text/match_dev_v3/customers.csv').open() as stream:
            rows = [r for r in csv.DictReader(stream) if r['phone']]
        self.assertEqual(len(rows), 1050)
        failures = [(r['record_id'], r['country'], r['phone']) for r in rows
                    if not valid(r['phone'], r['country'])]
        self.assertEqual(failures, [])
        with (ROOT / 'test/data/text/match_dev_v3/customers_truth.csv').open() as stream:
            entities = {r['record_id']: r['entity_id'] for r in csv.DictReader(stream)}
        owners = {}
        for r in rows:
            canonical = phone.format_number(phone.parse(r['phone'], r['country']),
                                            phone.PhoneNumberFormat.E164)
            owners.setdefault(canonical, set()).add(entities[r['record_id']])
        self.assertTrue(all(len(ids) == 1 for ids in owners.values()),
                        'phone generation must not introduce unrelated-entity collisions')
        # National and international forms must denote the same valid number.
        for r in rows:
            n = phone.parse(r['phone'], r['country'])
            for fmt in (phone.PhoneNumberFormat.E164, phone.PhoneNumberFormat.NATIONAL):
                self.assertEqual(phone.parse(phone.format_number(n, fmt), r['country']), n)

    def test_rejects_audited_invalid_range(self):
        self.assertFalse(valid('0114 7933153', 'GB'))
        self.assertFalse(valid('+441146315571', 'GB'))

if __name__ == '__main__':
    unittest.main()
