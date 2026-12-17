import json,unittest
from pathlib import Path
from rules16 import attributes,attribute_conflicts,address_evidence,address_conflicts,company_score
class PhaseX(unittest.TestCase):
 def test_fixtures(self):
  for r in json.loads(Path(__file__).with_name('phase-x-fixtures.json').read_text()):
   with self.subTest(pair=r):
    if r['kind']=='material_text':self.assertEqual(bool(attribute_conflicts(attributes(r['a']),attributes(r['b']))),r['check'].endswith('1'))
    elif r['kind']=='address':self.assertEqual('unit' in address_conflicts(address_evidence(r['a']),address_evidence(r['b'])),r['check'].endswith('1'))
    elif r['kind']=='company_name':self.assertGreaterEqual(company_score(r['a'],r['b'],1,lambda a,b:float(a==b))['score'],.95)
 def test_owner(self):
  for a,b in [('IBM','International Business Machines'),('AIG','American International Group')]:self.assertEqual(company_score(a,b,1,lambda a,b:float(a==b))['components']['initialism'],1)
  r=company_score('Müller und Söhne GmbH','Müller & Söhne GmbH',1,lambda a,b:float(a==b));self.assertNotIn('legal_conflict',r['evidence'])
  self.assertEqual(company_score('Acme Ltd','Acme Ltd',-1,lambda a,b:float(a==b))['score'],.9)
if __name__=='__main__':unittest.main()
