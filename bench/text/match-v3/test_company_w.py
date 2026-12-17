import unittest
from rules16 import company_score

class CompanyW(unittest.TestCase):
    def test_components(self):
        jw=lambda a,b:float(a==b)
        a=company_score('Shalewater Operations Inc','Inc Shalewater Operations',1,jw)
        self.assertEqual(a['score'],1)
        self.assertEqual(a['components']['legal_jaccard'],1)
        b=company_score('Buchensteg Fertigung AG','Buchensteg Fertigung Bau AG',1,jw)
        self.assertEqual(b['components']['distinctive_penalty'],.1)
        c=company_score('Acme GmbH','Acme AG',1,jw)
        self.assertIn('legal_conflict',c['evidence']);self.assertGreater(c['score'],0)
        d=company_score('Alpha Beta Copper Ltd','ABC Ltd',1,jw)
        self.assertEqual(d['components']['initialism'],1)
        self.assertEqual(d['components']['core_monge_elkan'],1)

if __name__=='__main__':unittest.main()
