import unittest
from rules16 import attributes, attribute_conflicts

class MaterialV2(unittest.TestCase):
    def test_explicit_sizes(self):
        for a,b in [('L200mm','L225mm'),('200 mm','225 mm'),('Ø50','Ø60'),('1/2"','3/4"'),('20×30','20×40')]:
            with self.subTest(a=a,b=b):
                self.assertTrue(attribute_conflicts(attributes(a),attributes(b)))
                self.assertFalse(attribute_conflicts(attributes(a),attributes('valve')))
    def test_german_seals(self):
        for name, code in [('Nitrilkautschuk','NBR'),('Fluorkautschuk','FKM'),('Perfluorkautschuk','FFKM'),('hydrierter Nitrilkautschuk','HNBR'),('Polytetrafluorethylen','PTFE'),('Silikonkautschuk','VMQ')]:
            with self.subTest(name=name):
                self.assertEqual(attributes(name)['rubber'],{code.lower()})
                self.assertTrue(attribute_conflicts(attributes(name),attributes('EPDM')))
    def test_seals(self):
        for a in ['EPDM','NBR','FKM','PTFE','silicone','HNBR','FFKM','Silikon']:
            with self.subTest(a=a):
                self.assertTrue(attribute_conflicts(attributes(a),attributes('VMQ' if a not in ['silicone','Silikon'] else 'EPDM')))
        self.assertFalse(attribute_conflicts(attributes('Viton'),attributes('FKM')))
        self.assertFalse(attribute_conflicts(attributes('Silikon'),attributes('VMQ')))

if __name__ == '__main__': unittest.main()
