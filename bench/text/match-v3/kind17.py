"""Development-only head/prototype ablation; not a general linguistic parser."""
import re
from functools import lru_cache
PROTOTYPES={
 'assembly':['complete assembly, finished machine, pump unit','Baugruppe komplett, fertige Maschine, Pumpenaggregat'],
 'component':['single component, housing, seal, impeller','Einzelteil, Gehäuse, Dichtung, Laufrad'],
 'spare':['spare part or replacement kit','Ersatzteil, Ersatzsatz'],
 'raw':['raw material, stock material','Rohmaterial, Halbzeug']}
ROOTS=set('kreisel pumpe pump gehäuse dichtung ring gleit welle rad lauf motor ventil modul satz set teil lager rohr kupplung fitting muffe bogen housing seal impeller valve module kit unit assembly component pipe elbow tee flange flange coupling bearing sheet bar'.split())
ABBREVIATIONS={'glrd':'gleitringdichtung','kr-pumpe':'kreiselpumpe','c-pump':'pump','impell':'impeller','o-rg':'ring','mech':'mechanical'}

def product_phrase(text):
    words=re.findall(r'[\w.-]+',text.casefold())
    return ' '.join(w.strip('.') for w in words if not any(c.isdigit() for c in w) and w not in {'dn','pn','mm','cm','kw','v','stk','pc','pcs'})

@lru_cache(None)
def split_compound(word):
    if word in ROOTS:return [word]
    for first in sorted(ROOTS,key=lambda x:(-len(x),x)):
        if word.startswith(first):
            rest=word[len(first):]
            for link in ('','en','es','er','n','s','e'):
                if rest.startswith(link) and len(rest)>len(link):
                    tail=split_compound(rest[len(link):])
                    if tail:return [first]+tail
    return None

def head(text,language):
    tokens=[ABBREVIATIONS.get(w,w) for w in product_phrase(text).split()]
    anchors=[]
    for token in tokens:
        if token in {'for','of','with','für','mit'}:break
        parts=split_compound(token.replace('-',''))
        if parts:anchors.append(parts[-1])
    if anchors:return dict(head=anchors[-1],evidence='lexical head; compounds segmented')
    return dict(head=None,evidence='abstain: no recognised head')

def conflict(x,cfg):
    a=x['head_available'] and x['head_similarity']<cfg.get('head_threshold',0)
    b=x['prototype_mismatch'] and x['prototype_margin']>=cfg.get('margin',1)
    method=cfg['method']
    if method=='A':return a
    if method=='B':return b
    if method=='C_and':return a and b
    if method=='C_or_high':
        return (a and x['head_similarity']<cfg['head_threshold']-.1) or (b and x['prototype_margin']>=cfg['margin']+.05)
    return False
