import unittest
from material_v3_candidates import normalize_material, codes, code_adjustment
class Candidates(unittest.TestCase):
 def test_alias_uppercase(self):
  self.assertEqual(normalize_material('VENTIL L275mm EPDM','both'),normalize_material('VENTIL 275 mm Ethylen-Propylen-Dien-Kautschuk','both'))
 def test_family(self):
  a=codes('Befeuchter QUERNP DN25 PN16 L275mm 1.4404 EPDM',True)
  b=codes('Entfeuchter QUERNQ DN25 PN16 L275mm 1.4404 EPDM',True)
  self.assertEqual(a,{'quernp'});self.assertEqual(b,{'quernq'})
  self.assertEqual(code_adjustment(.95,a,b,'veto'),0)
  self.assertEqual(code_adjustment(.95,a,a,'veto'),.95)
  self.assertEqual(code_adjustment(.95,a,set(),'veto'),.95)
 def test_preserve_tuples_and_diameters(self):
  for text in ['20 x 50 mm','Ø 50 mm']:
   self.assertEqual(normalize_material(text,'dimensions'),text.casefold())
 def test_dimensions(self):
  self.assertFalse(codes('DN25 PN16 L275mm 1.4404 EPDM',True))
  self.assertEqual(codes('VALVE QUERNP DN25',True),set())
if __name__=='__main__':unittest.main()
