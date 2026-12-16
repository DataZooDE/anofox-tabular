"""Post-selection diagnostics only: strongest rejected B/OR; never alter freeze."""
from run17 import *
rows=load(STAGE.parent/'task16/materials.json');ev=load(STAGE/'evidence.json');grid=load(OUT/'grid.json')
base=np.array([0 if r['conflicts'] else .6*r['features']['C']+.1*r['features']['JW']+.3*r['features']['ME'] for r in rows])
out={}
for method in ('B','C_or_high'):
    best=max([c for c in grid if c['config']['method']==method],key=lambda c:c['mean']);cfg=best['config']
    score=np.array([min(b,cfg['cap']) if conflict(e,cfg) else b for e,b in zip(ev,base)])
    entry=dict(config=cfg,status='rejected diagnostic; not selected',cohorts={},groups={})
    for co in ('EN','DE','DE_EN'):
        ix=[i for i,r in enumerate(rows) if r['cohort']==co]
        if not ix:continue
        entry['cohorts'][co]=interval([rows[i] for i in ix],score[ix],base[ix])
        for d in sorted({rows[i]['difficulty'] for i in ix}):
            sub=[i for i in ix if rows[i]['difficulty']==d];rs=[rows[i] for i in sub]
            entry['groups'][co+'/'+d]=dict(score=mean_ci(rs,score[sub]),drop=mean_ci(rs,base[sub]-score[sub]),capped=int(sum(score[sub]<base[sub]-1e-10)))
            if not rs[0]['label']:
                union=[i for i in ix if rows[i]['label'] or rows[i]['difficulty']==d]
                entry['groups'][co+'/'+d]['auc']=interval([rows[i] for i in union],score[union],base[union])
    ix=[i for i,r in enumerate(rows) if r['label']];i=max(ix,key=lambda i:base[i]-score[i]);entry['worst_positive']=dict(a=rows[i]['a'],b=rows[i]['b'],before=float(base[i]),after=float(score[i]),evidence=ev[i])
    out[method]=entry;dump(OUT/'rejected-diagnostics.json',out)
print('rejected diagnostics complete')
