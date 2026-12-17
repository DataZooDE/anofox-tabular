"""Fixed preregistered material-v3 research transformations; no fitted vocabulary."""
import re, unicodedata
def normal(text):return unicodedata.normalize("NFKC",text).casefold()
ALIASES={
 'epdm':['ethylene propylene diene rubber','ethylen propylen dien kautschuk'],
 'nbr':['nitrile butadiene rubber','nitrilkautschuk'],
 'hnbr':['hydrogenated nitrile butadiene rubber','hydrierter nitrilkautschuk'],
 'fkm':['fluorocarbon rubber','fluorkautschuk','viton'],
 'ffkm':['perfluoro rubber','perfluorkautschuk'],
 'vmq':['methyl vinyl silicone rubber','silicone rubber','silikonkautschuk','silikon'],
 'fvmq':['fluorosilicone rubber','fluorsilikonkautschuk'],
}
# Independently authored from sources cited in the committed preregistration.
# German spellings are surface aliases, not quotations from a standard.
ALIAS_PATTERN=re.compile(r'(?<!\w)('+ '|'.join(re.escape(x).replace(r'\ ',r'[\s-]+') for x in sorted([a for aa in ALIASES.values() for a in aa],key=lambda x:(-len(x),x)))+r')(?!\w)',re.I)
LOOKUP={a:k for k,aa in ALIASES.items() for a in aa}
def aliases(text):
 return ALIAS_PATTERN.sub(lambda m:LOOKUP[re.sub(r'[\s-]+',' ',m[0].lower())],text)
def decimal(text):
 a,_,b=text.replace(',','.').partition('.')
 a=a.lstrip('0') or '0';b=b.rstrip('0')
 return a+('.'+b if b else '')
def normalize_material(text,mode):
 t=normal(text)
 if mode in ('seal aliases','both'):t=aliases(t)
 if mode in ('dimensions','both'):
  # Do not rewrite suffix lengths inside an x-tuple or a diameter expression.
  t=re.sub(r'(?P<protected>(?:[øØ]\s*\d+(?:[.,]\d+)?|\d+(?:[.,]\d+)?(?:\s*[x×]\s*\d+(?:[.,]\d+)?)+)\s*mm\b)|(?<![\w×xØø])(?:l\s*)?(?P<length>\d+(?:[.,]\d+)?)\s*mm\b',lambda m:m[0] if m['protected'] else decimal(m['length'])+'mm',t)
 return t
MASK=re.compile(r'\b(?:DN|PN)\s*\d+(?:[.,]\d+)?\b|\b(?:L|D|B|H)\s*\d+(?:[.,]\d+)?\s*(?:mm|cm|m)?\b|\b\d+(?:[.,]\d+)?(?:\s*[x×]\s*\d+(?:[.,]\d+)?)+(?:\s*mm)?|\b\d+(?:[.,]\d+)?\s*(?:mm|cm|m)\b|\b1\.\d{4}\b|\b(?:GGG?|C|S)\d+\b|\b\d+(?:\s+\d+/\d+|/\d+)?["″]',re.I)
def codes(text,alphabetic=False):
 original=text
 text=MASK.sub(' ',aliases(text))
 excluded=set(ALIASES)|{'ptfe','epm','mm','cm','kg','inch'}
 tokens=re.findall(r'(?<!\w)[A-Za-z0-9]+(?:-[A-Za-z0-9]+)*(?!\w)',text)
 return {t.casefold() for t in tokens if t.casefold() not in excluded and ((3<=len(t)<=24 and re.search('[A-Za-z]',t) and re.search('[0-9]',t)) or (alphabetic and re.search('[a-z]',original) and re.fullmatch('[A-Z]{5,12}',t)))}
def code_adjustment(score,a,b,treatment):
 conflict=bool(a and b and a.isdisjoint(b))
 if treatment=='veto' and conflict and len(a)==len(b)==1:return 0.
 penalty=0.
 if treatment.startswith('conflict:') and conflict:penalty=float(treatment.split(':')[1])
 if treatment.startswith('either:') and (conflict or bool(a)!=bool(b)):penalty=float(treatment.split(':')[1])
 return max(0.,min(1.,score-penalty))
CANDIDATES=[dict(normalization=n,cosine=c,alphabetic=a,treatment=t) for n in ['baseline','seal aliases','dimensions','both'] for c in ['original','normalized'] for a in [False,True] for t in ['none','conflict:.10','conflict:.20','conflict:.30','conflict:.40','veto','either:.10','either:.20']]
assert len(CANDIDATES)==128
