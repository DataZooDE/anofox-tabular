"""Research-only explicit evidence rules; never read sidecar truth as features."""
import re,unicodedata

def normal(s):return unicodedata.normalize('NFKC',s).casefold()

def address_evidence(text):
    t=normal(text);out={}
    country=re.search(r'(?:,|\s)\s*(gb|de)\s*$',t)
    if country:out['country']=country[1]
    unit=re.search(r'\b(?:flat|apt|apartment|unit|wohnung|whg|suite|app|og|eg)\.?\s*([0-9]+[a-z]?)\b',t)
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
    if floor:out['unit']='floor:'+floor[1]
    elif 'unit' not in out and re.search(r'\beg\b',t):out['unit']='floor:0'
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
    return sorted(k for k in ('house_number','postcode','unit','level','entrance','staircase') if a.get(k) and b.get(k) and a[k]!=b[k] and (k!='unit' or all(a.get(c) and a.get(c)==b.get(c) for c in ('_street','house_number','postcode'))))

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
    def num(x):return format(float(x.replace(',','.')),'g')
    collect('dn',r'\bdn\s*([0-9]+(?:[.,][0-9]+)?)\b',lambda m:num(m[1]))
    collect('pn',r'\bpn\s*([0-9]+(?:[.,][0-9]+)?)\b',lambda m:num(m[1]))
    collect('mm',r'\b(?:l\s*)?([0-9]+(?:[.,][0-9]+)?(?:\s*x\s*[0-9]+(?:[.,][0-9]+)?)*)\s*mm\b',lambda m:'x'.join(num(x.strip()) for x in m[1].split('x')))
    collect('diameter',r'(?:\bd|ø)\s*([0-9]+)\b')
    collect('dimensions',r'\b([0-9]+(?:[.,][0-9]+)?\s*x\s*[0-9]+(?:[.,][0-9]+)?)\b',lambda m:'x'.join(num(x.strip()) for x in m[1].split('x')))
    collect('inch',r'\b([0-9]+/[0-9]+|[0-9]+(?:[.,][0-9]+)?)\s*["″]')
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
