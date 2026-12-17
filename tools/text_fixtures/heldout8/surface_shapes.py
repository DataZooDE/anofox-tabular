"""Independent, fail-closed surface predicates; labels alone never prove presence."""
import re

def present(label, row):
 a,b=row['left_text'],row['right_text'];text=a+' '+b
 if '__' in label:
  return all(present(part,row) for part in label.split('__'))
 def has(pattern,s=text):return bool(re.search(pattern,s,re.I))
 literal={
 'hyphen_code':['QX-12','QX12'], 'underscore_code':['QX_12','QX12'],
 'dimension_as_code':['M12x50','M12 x 50'], 'decimal_thread':['M20×1,5','M20 x 1,5'],
 'uppercase_umlaut':['KÜHLGEHÄUSE'], 'attached_units':['4kW','230V','16bar','50Hz'],
 'seal_hardness':['Viton75','FKM75'], 'nitrile_trade_name':['NITRIL','PERBUNAN'],
 'shared_grade_stainless':['X5CrNi18-10'], 'shared_grade_steel':['S235JR'],
 'masked_code':['C100'], 'slash_code_conflict':['AB12/34'],
 'multiple_code_shared':['QX12','AB12/34'], 'multiple_code_disjoint':['QX12','AB12/34'],
 }
 if label in literal:return all(x.casefold() in text.casefold() for x in literal[label])
 if label=='seal_spelled_out':return has(r'ethylene propylene diene rubber|ethylen propylen dien kautschuk')
 if label=='seal_spelled_out_hyphen':return has(r'ethylene-propylene-diene-rubber|ethylen-propylen-dien-kautschuk')
 if label=='equal_code':return has(r'\bQX12\b',a) and has(r'\bQX12\b',b)
 if label=='missing_code':return has(r'\bQX12\b',a) and not has(r'QX12|ZEFYR',b)
 if label=='uppercase_lowercase_mm':return 'mm' in text and bool(re.search(r'[A-ZÄÖÜ]{3,}',text))
 if label in ['single_length','length']:return has(r'L\d+\s*mm',a) and has(r'(?<![A-Za-z])\d+ mm',b)
 if label=='product_and_series_conflict':
  x=re.search(r'ZEFYR[A-Z]',a,re.I);y=re.search(r'ZEFYR[A-Z]',b,re.I)
  return bool(x and y and x[0].lower()!=y[0].lower() and a[:x.start()].lower()!=b[:y.start()].lower())
 if label=='spelled_out_vs_abbreviation_seal_negative':return has(r'ethylene propylene diene rubber',a) and has(r'\bNBR\b',b)
 if label=='diameter':return 'Ø25' in a and has(r'(diameter|Durchmesser) 25',b)
 if label=='inch_fraction':return '1/2 inch' in a and '0.5 inch' in b
 if label=='width_height':return 'B20×H30' in a and has(r'B 20[,.]0 x H 30[,.]0',b)
 if label=='absent_one_side':return has(r'L200mm',a) and not has(r'L200mm',b)
 if label=='ambiguous_multiple':return 'L200mm / L300mm' in a and 'L200mm' in b
 if label.startswith('seal_'):return has(r'\b'+re.escape(label[5:])+r'\b',a) and has(r'\b(seal|Dichtung)\b',b)
 if label=='ordinary_address':return ',' in a and ',' in b and has(r'\d',a) and has(r'\d',b)
 if label=='bare_unit':return has(r', \d+,')
 if label=='abbreviated_street':return has(r'St\.|str\.')
 if label=='apartment':return has(r'\b(Apt|App) \d+')
 if label=='labelled_unit':return has(r'\bUnit \d+')
 if label=='floor_prefix':return has(r'\bOG \d+')
 if label=='floor_suffix':return has(r'\d+ OG\b')
 if label=='ground_floor':return has(r'\bEG \d+')
 if label=='matching_unit':return a==b and has(r'(Flat|Whg) \d+')
 if label=='missing_unit':return has(r'(Flat|Whg) \d+',a) and not has(r'(Flat|Whg) \d+',b)
 if label=='different_street':return ('Copperwillow' in a and 'Copperglass' in b) or ('Wacholderbogen' in a and 'Wacholderquell' in b)
 if label=='different_house':return a.split(',')[0]!=b.split(',')[0] and has(r'\d+,',a) and has(r'\d+,',b)
 if label=='different_postcode':return ('BS1 4ST' in a and 'BS8 1TH' in b) or ('53111' in a and '53113' in b)
 if label=='bare_postcode':return ('Bristol' in a and 'Bristol' not in b) or ('Bonn' in a and 'Bonn' not in b)
 raise AssertionError('Undefined surface predicate: '+label)
