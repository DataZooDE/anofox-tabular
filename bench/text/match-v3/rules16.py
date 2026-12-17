"""Research-only explicit evidence rules; never read sidecar truth as features."""
import re,unicodedata

def normal(s):return unicodedata.normalize('NFKC',s).casefold()

def address_evidence(text):
    t=normal(text);out={}
    country=re.search(r'(?:,|\s)\s*(gb|de)\s*$',t)
    if country:out['country']=country[1]
    unit=re.search(r'\b(?:flat|apt|apartment|unit|wohnung|whg|suite|app)\.?\s*([0-9]+[a-z]?)\b',t)
    if unit:out['unit']=unit[1]
    street=t.split(',')[0]
    designator=r'(?:street|st\.?|road|rd\.?|lane|ln\.?|avenue|ave\.?|way|drive|dr\.?|close|platz|straße|strasse|str\.?|weg|ring|allee|gasse)'
    if re.search(designator+r'\b',street):
        house=re.search(r'^\s*([0-9]+[a-z]?)\b',street) or re.search(r'\b([0-9]+[a-z]?)\s*$',street)
        if house:out['house_number']=house[1]
    if 'house_number' in out:
        road=re.sub(r'^\s*[0-9]+[a-z]?\s+|\s+[0-9]+[a-z]?\s*$','',street)
        road=re.sub(r'\bst\.?\b','street',road).replace('.','')
        out['_street']=' '.join(road.split())
        if 'unit' not in out:
            unit=re.search(r'^[^,]+,\s*([0-9]{1,4}[a-z]?)\s*,',t)
            if unit:out['unit']=unit[1]
    floor=re.search(r'\b([0-9]+)\.?\s*og\b',t) or re.search(r'\bog\.?\s*([0-9]+)\b',t)
    if floor:out['level']=floor[1]
    elif 'level' not in out and re.search(r'\beg\b',t):out['level']='0'
    if out.get('country')=='gb':
        p=re.search(r'\b[a-z]{1,2}[0-9][a-z0-9]?\s*[0-9][a-z]{2}\b',t)
    elif out.get('country')=='de':p=re.search(r'\b[0-9]{5}\b',t)
    else:p=None
    if p:out['postcode']=re.sub(r'\s','',p[0])
    for key,pattern in [('level',r'\b(?:floor|level|stock)\s*([0-9]+)\b'),('entrance',r'\b(?:entrance|eingang)\s*([a-z0-9]+)\b'),('staircase',r'\b(?:staircase|stiege)\s*([a-z0-9]+)\b')]:
        m=re.search(pattern,t)
        if m:out[key]=m[1]
    return out

def address_conflicts(a,b):
    return sorted(k for k in ('house_number','postcode','unit','level','entrance','staircase') if a.get(k) and b.get(k) and a[k]!=b[k] and (k not in ('unit','level') or all(a.get(c) and a.get(c)==b.get(c) for c in ('_street','house_number','postcode'))))

def attributes(text):
    t=normal(text).replace('×','x');out={}
    t=re.sub(r'\bhydrierter nitrilkautschuk\b','hnbr',t)
    t=re.sub(r'\bperfluorkautschuk\b','ffkm',t)
    t=re.sub(r'\bnitrilkautschuk\b','nbr',t)
    t=re.sub(r'\bfluorkautschuk\b','fkm',t)
    t=re.sub(r'\bpolytetrafluorethylen\b','ptfe',t)
    t=re.sub(r'\bsilikonkautschuk\b','vmq',t)
    def collect(key,pattern,fn=lambda m:m[1]):
        values={fn(m) for m in re.finditer(pattern,t)}
        if values:out[key]=values
    def num(x):
        parts=x.replace(',','.').split('.')
        whole=parts[0].lstrip('0') or '0'
        fraction=parts[1].rstrip('0') if len(parts)>1 else ''
        return whole+('.'+fraction if fraction else '')
    collect('dn',r'\bdn\s*([0-9]+(?:[.,][0-9]+)?)\b',lambda m:num(m[1]))
    collect('pn',r'\bpn\s*([0-9]+(?:[.,][0-9]+)?)\b',lambda m:num(m[1]))
    collect('mm',r'\b(?:l\s*)?([0-9]+(?:[.,][0-9]+)?(?:\s*x\s*[0-9]+(?:[.,][0-9]+)?)*)\s*mm\b',lambda m:'x'.join(num(x.strip()) for x in m[1].split('x')))
    collect('diameter',r'(?:\bd|ø)\s*([0-9]+)\b')
    collect('dimensions',r'\b([0-9]+(?:[.,][0-9]+)?\s*x\s*[0-9]+(?:[.,][0-9]+)?)\b',lambda m:'x'.join(num(x.strip()) for x in m[1].split('x')))
    collect('inch',r'\b([0-9]+\s+[0-9]+/[0-9]+|[0-9]+/[0-9]+|[0-9]+(?:[.,][0-9]+)?)\s*(?:"|″|′′)',lambda m:num(m[1]) if "/" not in m[1] else m[1])
    collect('grade',r'\b(1\.[0-9]{4}|gg[0-9]+)\b')
    # Practice profile only: the data card declares Viton75/FKM75 equivalence.
    collect('rubber',r'\b(nbr|fkm|viton|epdm|vmq|ptfe|silicone|silikon|silikonkautschuk|hnbr|ffkm)\s*([0-9]*)',lambda m:'fkm' if m[1]=='viton' else 'vmq' if m[1] in ('silicone','silikon','silikonkautschuk') else m[1])
    collect('hardness',r'\b(?:nbr|fkm|viton|epdm|vmq|ptfe|silicone|silikon|silikonkautschuk|hnbr|ffkm)\s*([0-9]+)\b')
    collect('kw',r'\b([0-9]+(?:[.,][0-9]+)?)\s*kw\b',lambda m:num(m[1]))
    collect('blades',r'\bz\s*([0-9]+)\b')
    collect('efficiency',r'\bie\s*([0-9]+)\b')
    collect('poles',r'\b([0-9]+)\s*(?:polig|pole|pol|poles)\b')
    return out

def attribute_conflicts(a,b):
    # Missing/ambiguous multi-values do not establish an explicit contradiction.
    return sorted(k for k in a.keys()&b.keys() if len(a[k])==len(b[k])==1 and a[k]!=b[k])

def attribute_tokens(attrs):return {k+':'+v for k,values in attrs.items() for v in values}

def attribute_agreement(a,b):
    x,y=attribute_tokens(a),attribute_tokens(b)
    return len(x&y)/len(x|y) if x or y else 0.

# Phase W: fixed full-development selection; performance is the phase V nested estimate.
def company_score(a,b,cosine,jaro_winkler):
    import importlib.util,sys
    from pathlib import Path
    name='_anofox_frozen_company_legal'
    if name not in sys.modules:
        spec=importlib.util.spec_from_file_location(name,Path(__file__).resolve().parents[3]/'tools/export_text/granite/scoring_rules.py')
        module=importlib.util.module_from_spec(spec);sys.modules[name]=module;spec.loader.exec_module(module)
    resource=sys.modules[name]
    legal=resource.LEGAL_TOKENS|resource.LEGAL_ABBREVIATIONS
    stop=resource.GENERIC_TOKENS
    ta,tb=company_tokens(a,resource),company_tokens(b,resource)
    def extract(tokens):
        connective={'und','mit','für','co','e','v','k','&'}
        forms=set();core=[]
        for i,t in enumerate(tokens):
            phrase=(t in ('&','und') and i>0 and tokens[i-1] in legal and tokens[i+1:i+3]==('co','kg')) or (t=='co' and tokens[i+1:i+2]==('kg',)) or (t=='e' and tokens[i+1:i+2] in [('v',),('k',)]) or (t in ('v','k') and i>0 and tokens[i-1]=='e') or (t=='mit' and i>0 and tokens[i-1]=='gesellschaft' and tokens[i+1:i+3]==('beschränkter','haftung'))
            if (t in legal or t=='&') and (t not in connective or phrase):forms.add(t)
            else:core.append(t)
        return forms,core
    la,x=extract(ta);lb,y=extract(tb)
    if not x:x=ta
    if not y:y=tb
    pairs={(t,u):jaro_winkler(t,u) for t in set(x) for u in set(y)}
    left=[max((pairs[t,u] for u in y),default=0) for t in x]
    right=[max((pairs[t,u] for t in x),default=0) for u in y]
    me=(sum(left)/len(x)+sum(right)/len(y))/2 if x and y else 0
    def acronym(x,y):
        if len(x)==1 and len(y)>1 and x[0]==''.join(t[0] for t in y):return True
        x=[t for t in x if t not in stop];y=[t for t in y if t not in stop]
        return len(x)==1 and len(y)>1 and x[0]==''.join(t[0] for t in y)
    initialism=acronym(x,y) or acronym(y,x)
    unmatched=0 if initialism else sum(t not in stop and v<.9 for t,v in zip(x,left))+sum(t not in stop and v<.9 for t,v in zip(y,right))
    core=max(me,float(initialism));legal_jaccard=len(la&lb)/len(la|lb) if la and lb else .5
    penalty=min(.6,.1*unmatched)
    evidence=[]
    if la and lb and la!=lb:evidence.append('legal_conflict')
    if unmatched:evidence.append('unmatched_distinctive_token')
    return dict(score=max(0.,min(1.,.10*max(0.,min(1.,cosine))+.85*core+.05*legal_jaccard-penalty)),components=dict(cosine=cosine,core_monge_elkan=core,legal_jaccard=legal_jaccard,initialism=float(initialism),unmatched_distinctive=float(unmatched),distinctive_penalty=penalty),evidence=evidence)

def company_tokens(text,resource):
    return tuple(token for part in re.split("(&)",normal(text)) for token in (("&",) if part=="&" else resource.legal_name_tokens(part)))

# Material-v3 selection (7dbb28a protocol): both normalizations, normalized
# Granite input, alphabetic code detection, .10 conflict penalty. Weights fixed.
def material_measure_text(text):
    from material_v3_candidates import normalize_material
    return normalize_material(text, 'both')

def material_score(a, b, cosine, whole_jw, token_me):
    from material_v3_candidates import codes, code_adjustment
    conflicts = attribute_conflicts(attributes(a), attributes(b))
    left, right = codes(a, True), codes(b, True)
    code_conflict = bool(left and right and left.isdisjoint(right))
    base = .6 * max(0., min(1., cosine)) + .1 * whole_jw + .3 * token_me
    score = 0. if conflicts else code_adjustment(base,left,right,'conflict:.10')
    return dict(score=score, components=dict(code_conflict=float(code_conflict),
                code_penalty=.1 if code_conflict else 0.),
                evidence=list(conflicts)+(['material_code_conflict'] if code_conflict else []))
