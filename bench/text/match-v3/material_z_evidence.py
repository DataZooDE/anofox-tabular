"""Independent diagnostic role evidence oracle; offsets follow SQL UTF-8 bytes."""
import re
import unicodedata

def role_evidence(a, b):
    def tokens(text):
        spans=[];start=None
        for i,c in enumerate(text+' '):
            if unicodedata.category(c).startswith('L'):
                if start is None:start=i
            elif start is not None:
                word=text[start:i]
                if not ((start and text[start-1] in '0123456789') or (i<len(text) and text[i] in '0123456789')) and word not in {'dn','pn','mm','gg','kr'}:
                    spans.append((word.lower(),len(text[:start].encode()),len(text[:i].encode())))
                start=None
        return spans
    def lexical(a,b):
        a,b=a.encode(),b.encode()
        if a==b:return True
        if len(a)>len(b):a,b=b,a
        if len(a)<3:return False
        if b.startswith(a) or (len(b)>len(a)+2 and b.endswith(a)):return True
        x=re.sub('[aeiouäöü]','',a.decode()).encode();y=re.sub('[aeiouäöü]','',b.decode()).encode()
        it=iter(y)
        if len(x)>=3 and all(c in it for c in x):return True
        return len(a)==len(b) and sum(x!=y for x,y in zip(a,b))==2 and sorted(a)==sorted(b)
    def residual(own,other):
        return [t for t in own if (t[0].startswith(('ers','ersatz','verschlei','rep','spare','repl','wear','kpl','assy')) or t[0] in {'satz','kit','et'}) and not any(lexical(t[0],u[0]) for u in other)]
    left,right=tokens(a),tokens(b);l,r=residual(left,right),residual(right,left)
    if bool(l)==bool(r):return []
    side='a' if l else 'b'
    return [f'role_asymmetry:{side}:{t[1]}:{t[2]}' for t in l or r]
