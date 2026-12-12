"""Synthetic-only phase-two contracts: never read the mixed-split fixture files."""
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from phase2_evaluate import auc, retrieval, metric_values

def test_top50_and_auc():
    assert retrieval([1,10,50,51])==dict(n=4,recall_at_1=.25,recall_at_10=.5,recall_at_50=.75)
    assert auc([1.,2.],[0.,1.])==.875

def test_all_quality_metrics_are_frozen():
    metrics={'materials':{'all':retrieval([1,50]),'excluded_no_match':1},'vendors':{'all':retrieval([10])},'gleif':{'all':{'auc':.75}}}
    values=metric_values(metrics)
    assert len(values)==7
    assert values['materials.all.recall_at_50']==1
    assert values['gleif.all.auc']==.75

def test_q8_requires_absolute_floors_and_every_cohort_drop():
    import copy
    from phase2_report import verdict
    m={'materials':{'all':retrieval([1,1]),'cross_language':retrieval([1])},'vendors':{},'gleif':{},'minimum_cosine':1.}
    metrics={'st':m,'f32':m,'q8':copy.deepcopy(m)}
    assert verdict(metrics,{'materials.all.recall_at_10':.98},1.)['q8']['passed']
    metrics['q8']['materials']['cross_language']['recall_at_10']=.99
    assert not verdict(metrics,{'materials.all.recall_at_10':.98},1.)['q8']['passed']
    assert not verdict({'st':m,'f32':m,'q8':m},{},.994)['q8']['passed']
