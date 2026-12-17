"""Dependency-free typed numeric normalization: no catalogue values or vocabulary."""
import re
from functools import lru_cache
from decimal import Decimal
# Nominal NPS/DN designations, NOT physical inch/mm conversion. ASME nominal table.
NPS_DN={'1/8':6,'1/4':8,'3/8':10,'1/2':15,'3/4':20,'1':25,'1 1/4':32,'1 1/2':40,'2':50,'2 1/2':65,'3':80,'3 1/2':90,'4':100,'5':125,'6':150,'8':200,'10':250,'12':300,'14':350,'16':400,'18':450,'20':500,'22':550,'24':600}
NUM=r'\d+(?:[.,]\d+)?'
UNITS={'mm':('length',1),'cm':('length',10),'m':('length',1000),'w':('power',1),'kw':('power',1000),'v':('voltage',1),'kv':('voltage',1000),'bar':('pressure',1),'kpa':('pressure','.01'),'mpa':('pressure',10)}
def number(s,factor=1):
 return format(Decimal(s.replace(',','.'))*Decimal(str(factor)),'f').rstrip('0').rstrip('.') if '.' in format(Decimal(s.replace(',','.'))*Decimal(str(factor)),'f') else format(Decimal(s.replace(',','.'))*Decimal(str(factor)),'f')
@lru_cache(maxsize=20000)
def fields(text):
 s=text.lower().replace('×','x');out=[];used=[]
 def add(pattern,parse):
  for m in re.finditer(pattern,s):
   if any(m.start()<b and m.end()>a for a,b in used):continue
   token=parse(m)
   if token is not None:out.append(dict(start=m.start(),end=m.end(),raw=text[m.start():m.end()],token=token));used.append((m.start(),m.end()))
 add(r'\bnps\s*(\d+(?:\s+\d+/\d+|/\d+)?)\s*(?:inch|in\b|["″])?',lambda m:'dn:'+str(NPS_DN[m[1]]) if m[1] in NPS_DN else None)
 add(r'\bdn[\s-]*('+NUM+r')\b',lambda m:'dn:'+number(m[1]))
 add(r'\bpn[\s-]*('+NUM+r')\b',lambda m:'pressure:'+number(m[1]))
 add(r'\b(?:'+NUM+r'\s*x\s*){1,3}'+NUM+r'\s*(mm|cm|m)\b',lambda m:'tuple:length:'+','.join(number(x,UNITS[m[1]][1]) for x in re.findall(NUM,m[0])))
 add(r'\b(din|iso|en)\s*[- ]?\s*(\d+(?:[-:]\d+)*)\b',lambda m:'standard:'+m[1]+':'+m[2])
 add(r'\b(\d{3,}-[a-z0-9]*[a-z][a-z0-9]*)\b',lambda m:'code:'+m[1])
 add(r'\b('+NUM+r')\s*(kw|kv|kpa|mpa|bar|mm|cm|w|v|m)\b',lambda m:UNITS[m[2]][0]+':'+number(m[1],UNITS[m[2]][1]))
 add(r'\b(\d+)\s*-?\s*(?:pole|polig|poles)\b',lambda m:'poles:'+number(m[1]))
 add(r'\b([a-z]{1,3})(\d+(?:[.,]\d+)?)\b',lambda m:'code:'+m[1]+':'+number(m[2]))
 return sorted(out,key=lambda x:x['start'])
def tokens(text):return set(f['token'] for f in fields(text))
def agreement(a,b,mode='jaccard'):
 a=tokens(a) if isinstance(a,str) else a;b=tokens(b) if isinstance(b,str) else b
 den=len(a|b) if mode=='jaccard' else len(a)
 return len(a&b)/den if den else 0.
