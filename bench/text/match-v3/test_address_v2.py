import unittest
from rules16 import address_evidence, address_conflicts

class Units(unittest.TestCase):
    def test_postcode_is_not_bare_unit(self):
        a=address_evidence('Hauptstrasse 12, 10115, Berlin, DE')
        b=address_evidence('Hauptstrasse 12, Whg. 2, 10115, Berlin, DE')
        self.assertNotIn('unit',a)
        self.assertNotIn('unit',address_conflicts(a,b))
    def test_surface_forms(self):
        base='Victoria Street 136, {}, SW1A 1AA, London, GB'
        for a,b in [('2','1'),('Flat 2','Apt. 1'),('Unit 2','Whg. 1'),('App. 2','App. 1'),('OG 2','EG 1')]:
            with self.subTest(a=a):
                self.assertIn('unit',address_conflicts(address_evidence(base.format(a)),address_evidence(base.format(b))))
                self.assertNotIn('unit',address_conflicts(address_evidence(base.format(a)),address_evidence(base.format(''))))
    def test_english_order_and_floors(self):
        a=address_evidence('136 Victoria St., Flat 2, SW1A 1AA, London, GB')
        b=address_evidence('Victoria Street 136, Flat 1, SW1A 1AA, London, GB')
        self.assertIn('unit',address_conflicts(a,b))
        a=address_evidence('Hauptstrasse 12, 2. OG, 10115, Berlin, DE')
        b=address_evidence('Hauptstrasse 12, EG, 10115, Berlin, DE')
        self.assertIn('unit',address_conflicts(a,b))
    def test_corroboration_required(self):
        a=address_evidence('Victoria Street 136, Flat 2, SW1A 1AA, London, GB')
        for b in ['Other Street 136, Flat 1, SW1A 1AA, London, GB', 'Victoria Street 137, Flat 1, SW1A 1AA, London, GB', 'Victoria Street 136, Flat 1, GB']:
            self.assertNotIn('unit',address_conflicts(a,address_evidence(b)))

if __name__=='__main__': unittest.main()
