"""Apply task-16 mandatory Granite constraint to an unchanged CV grid."""
import math
import numpy as np
from selection import simplicity,se

def constrained(grid):
    names=list(grid[0]['weights']);cache={}
    def choose(minimum,force):
        admitted=[];evidence={}
        for i,row in enumerate(grid):
            w=row['weights'];active=tuple(k for k in names if w[k]>0)
            if w['C']<minimum or (len(active)>1 and len({w[k] for k in active})==1):continue
            inc={}
            for name in active:
                if len(active)==1:continue
                # Forced C is exempt from gain admission, but its cost is reported.
                reduced=tuple(k for k in active if k!=name)
                key=(reduced,0 if name=='C' else minimum)
                if key not in cache:
                    ix=[j for j,r in enumerate(grid) if all(not v or k in reduced for k,v in r['weights'].items()) and r['weights']['C']>=key[1]]
                    cache[key]=max(ix,key=lambda j:grid[j]['mean_auc'])
                baseline=cache[key];delta=np.array(row['repeat_auc'])-grid[baseline]['repeat_auc']
                inc[name]=dict(mean_gain=float(delta.mean()),paired_se=se(delta),exempt=force and name=='C')
            if all(v['exempt'] or v['mean_gain']>v['paired_se']+1e-12 for v in inc.values()):admitted.append(i);evidence[i]=inc
        if not admitted:raise ValueError('no admissible fixed weights')
        simple=lambda i:simplicity(tuple(round(grid[i]['weights'][k]*20) for k in names))
        best=min(admitted,key=lambda i:(-grid[i]['mean_auc'],simple(i)))
        eligible=[i for i in admitted if grid[i]['mean_auc']>=grid[best]['mean_auc']-grid[best]['se']-1e-12]
        selected=min(eligible,key=simple)
        return dict(best=grid[best],selected=grid[selected],inclusion=evidence[selected],index=selected)
    free=choose(0,False);five=choose(.05,True);ten=choose(.1,True)
    use_ten=ten['best']['mean_auc']>=five['best']['mean_auc']-five['best']['se']-1e-12
    picked=ten if use_ten else five
    delta=np.array(picked['selected']['repeat_auc'])-free['best']['repeat_auc'];sd=se(delta)
    return dict(**picked,minimum_c=.1 if use_ten else .05,
      unconstrained=free,minimum_005=five,minimum_010=ten,
      practical_equality='best C>=.10 within one SE of best C>=.05; then apply one-SE simplification in chosen feasible set',
      cost_vs_unconstrained_best=dict(delta=float(delta.mean()),paired_split_se=sd,paired_split95=[float(delta.mean()-2.776445*sd),float(delta.mean()+2.776445*sd)]))
