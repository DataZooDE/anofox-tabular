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

# Round 6 portable API. The numeric extractor above is the unchanged Round 4b
# extractor. No model, evaluation data, filesystem access or third-party imports.
import unicodedata

RULE_VERSION = 'round6-v1'
ORTHOGRAPHIC_THRESHOLD = 0.90
# Verbatim legal-form/stopword token list from Round 3 diagnostics.py.
LEGAL_TOKENS = frozenset('gmbh co kg ag mbh und gesellschaft für haftung beschränkter mit se ug haftungsbeschränkt e v k gbr ohg'.split())
LEGAL_ABBREVIATIONS = frozenset('llc llp plc ltd inc'.split())
LEGAL_EXPANSIONS = {
    ('aktiengesellschaft',): ('ag',),
    ('unternehmergesellschaft',): ('ug',),
    ('kommanditgesellschaft',): ('kg',),
    ('offene','handelsgesellschaft'): ('ohg',),
    ('gesellschaft','bürgerlichen','rechts'): ('gbr',),
    ('eingetragener','verein'): ('e','v'),
    ('eingetragener','kaufmann'): ('e','k'),
    ('societas','europaea'): ('se',),
    ('limited','liability','company'): ('llc',),
    ('limited','liability','partnership'): ('llp',),
    ('public','limited','company'): ('plc',),
    ('limited',): ('ltd',),
    ('incorporated',): ('inc',),
}
# Fixed general business/function words; not derived from evaluated pairs.
GENERIC_TOKENS = frozenset('the a an and of for in on at to de der die das den dem des von zu zur zum company companies corporation corp incorporated inc limited ltd llc llp plc sa sarl bv nv group gruppe holding holdings international national global services service dienstleistungen consulting beratung management investment investments verwaltung vermögensverwaltung handel trading industrie industries industrial solutions'.split())

def coverage(request, catalogue):
    """|Q intersect C| / |Q| for texts or typed-token iterables; empty Q => 0."""
    q = tokens(request) if isinstance(request, str) else set(request)
    c = tokens(catalogue) if isinstance(catalogue, str) else set(catalogue)
    return len(q & c) / len(q) if q else 0.0

def coverage_score(cosine, request, catalogue, weight):
    """Granite cosine + explicit caller-supplied weight * request coverage.

    Rank the entire catalogue in descending order, using ascending material key
    as the stable tie order. The selected weight is supplied as configuration;
    this module never reads a study-specific file.
    """
    return float(cosine) + float(weight) * coverage(request, catalogue)

def name_tokens(name):
    return re.findall(r'\w+', unicodedata.normalize('NFKC', name).casefold())

def legal_name_tokens(name):
    words = name_tokens(name)
    out, i = [], 0
    phrases = sorted(LEGAL_EXPANSIONS, key=lambda x: (-len(x), x))
    while i < len(words):
        phrase = next((p for p in phrases if tuple(words[i:i+len(p)]) == p), None)
        if phrase:
            out.extend(LEGAL_EXPANSIONS[phrase]); i += len(phrase)
        else:
            out.append(words[i]); i += 1
    return tuple(out)

def normalized_name_tokens(name):
    """Preserve order and repeats; remove the published fixed token lists."""
    return tuple(t for t in legal_name_tokens(name) if t not in LEGAL_TOKENS | LEGAL_ABBREVIATIONS | GENERIC_TOKENS)

def orthographic_similarity(a, b):
    """Symmetric 1 - unit-cost Unicode Levenshtein distance / max length."""
    if not a or not b:
        return 0.0
    previous = list(range(len(b) + 1))
    for i, ca in enumerate(a, 1):
        current = [i]
        for j, cb in enumerate(b, 1):
            current.append(min(current[-1] + 1, previous[j] + 1,
                               previous[j - 1] + (ca != cb)))
        previous = current
    return 1.0 - previous[-1] / max(len(a), len(b))

def alias_link_reasons(a, b):
    """Return all applicable lexical reasons in fixed order; never use labels."""
    aa, bb = normalized_name_tokens(a), normalized_name_tokens(b)
    if not aa or not bb:
        return ()
    reasons = []
    def initials(words):
        return ''.join(t[0] for t in words) if len(words) >= 2 and all(t[0].isalpha() for t in words) else None
    if initials(aa) in bb or initials(bb) in aa:
        reasons.append('acronym')
    # Require a non-generic core above, then remove legal tokens only here.
    la = tuple(t for t in legal_name_tokens(a) if t not in LEGAL_TOKENS | LEGAL_ABBREVIATIONS)
    lb = tuple(t for t in legal_name_tokens(b) if t not in LEGAL_TOKENS | LEGAL_ABBREVIATIONS)
    if la == lb:
        reasons.append('legal_form_only_or_identical')
    if any(len(t) >= 3 and any(c.isalpha() for c in t) for t in set(aa) & set(bb)):
        reasons.append('shared_distinctive_token')
    if orthographic_similarity(' '.join(aa), ' '.join(bb)) >= ORTHOGRAPHIC_THRESHOLD:
        reasons.append('orthographic')
    return tuple(reasons)

def alias_link(a, b):
    """Return visible_link or no_visible_link, independent of pair truth/score."""
    return 'visible_link' if alias_link_reasons(a, b) else 'no_visible_link'


# Round 7 append-only addition. All earlier module bytes remain unchanged.
def tversky(q, c, beta):
    """Typed-set Tversky ratio with request-only penalty 1, catalogue-only beta.

    Inputs may be texts or typed-token iterables. Empty Q contributes zero.
    beta=0 equals coverage; beta=1 equals Jaccard. beta must be finite >=0.
    """
    import math
    beta = float(beta)
    if not math.isfinite(beta) or beta < 0:
        raise ValueError('beta must be finite and nonnegative')
    q = tokens(q) if isinstance(q, str) else set(q)
    c = tokens(c) if isinstance(c, str) else set(c)
    if not q:
        return 0.0
    overlap = len(q & c)
    return overlap / (overlap + len(q - c) + beta * len(c - q))


def tversky_score(cos, request, catalogue_text, beta, weight):
    """Granite cosine plus explicit weight times typed numeric Tversky score."""
    return float(cos) + float(weight) * tversky(request, catalogue_text, beta)
