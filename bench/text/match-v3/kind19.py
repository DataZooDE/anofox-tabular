"""Development residual experiment; no product registration or model download."""
import re

def tokens(s):
    s=s.casefold().replace('kr-pumpe','pumpe').replace('kreiselpumpe','pumpe')
    return [w for w in re.findall(r'[^\W\d_]+',re.sub(r'\b\S*\d\S*\b',' ',s)) if w not in {'dn','pn','mm','gg','kr'}]

def consonants(s):return re.sub('[aeiouäöü]','',s)
def lexical(a,b):
    if a==b:return True
    if min(len(a),len(b))>=3:
        x,y=sorted((a,b),key=len)
        if y.startswith(x):return True
        c,d=consonants(x),consonants(y)
        it=iter(d)
        if len(c)>=3 and all(ch in it for ch in c):return True
        if len(x)==len(y) and sum(u!=v for u,v in zip(x,y))==2 and sorted(x)==sorted(y):return True
    return False

def residual(a,b,similar=None,tau=1.):
    aa,bb=tokens(a),tokens(b)
    # Pair-conditioned split only: another side's token supplies the stem.
    def split(xs,ys):
        out=[]
        for x in xs:
            pieces=None
            for y in sorted(ys,key=len,reverse=True):
                stem=y.rstrip('en') if len(y)>4 else y
                if len(stem)<4:continue
                if x.startswith(stem) and len(x)>len(stem)+2:
                    rest=x[len(stem):];rest=re.sub(r'^(en|es|n|s)','',rest)
                    if len(rest)>=3:pieces=[y,rest];break
                if x.endswith(y) and len(x)>len(y)+2:pieces=[x[:-len(y)],y];break
            out.extend(pieces or [x])
        return out
    aa,bb=split(aa,bb),split(bb,aa)
    # Set alignment supports compound/phrase expansion without arbitrary token order.
    if similar:
        eq=lambda x,y: lexical(x,y) or similar(x,y)>=tau
        return [x for x in aa if not any(eq(x,y) for y in bb)],[y for y in bb if not any(eq(x,y) for x in aa)]
    used=set();left=[]
    for x in aa:
        found=next((i for i,y in enumerate(bb) if i not in used and (lexical(x,y) or (similar and similar(x,y)>=tau))),None)
        if found is None:left.append(x)
        else:used.add(found)
    return left,[y for i,y in enumerate(bb) if i not in used]

def decide(a,b,similar=None,tau=1.,margin=None,mu=.1):
    l,r=residual(a,b,similar,tau);rules=[]
    role=lambda t:bool(re.match(r'^(ers|ersatz|verschlei|rep|spare|repl|wear|kpl|assy)',t) or t in {'satz','kit','et'})
    if l or r:
        lr,rr=any(map(role,l)),any(map(role,r))
        if lr!=rr:rules.append('R-role:closed-class')
        elif margin and max([margin(t) for t in l+r],default=-1)>=mu:rules.append('R-role:Granite')
        # Directional part evidence from a compound or a prepositional complement.
        for x,y in ((a,b),(b,a)):
            xt,yt=tokens(x),tokens(y)
            if any(len(w)>=4 and any(z.startswith(w.rstrip('en')) and len(z)>len(w)+2 for z in xt) for w in yt):
                if l or r:rules.append('R-partof:compound');break
            if re.search(r'\b(für|for|of|f)\b',x.casefold()) and l and r:
                before,after=re.split(r'\b(?:für|for|of|f)\b',x.casefold(),maxsplit=1)
                if any(lexical(u,v) for u in tokens(after) for v in yt):rules.append('R-partof:complement');break
    return dict(residual_left=l,residual_right=r,rules=sorted(set(rules)))
