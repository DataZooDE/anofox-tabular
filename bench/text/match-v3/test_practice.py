"""Synthetic tests for the task-15 research harness; no fixture/model reads."""
import sys
from pathlib import Path
import numpy as np
import pytest
sys.path.insert(0,str(Path(__file__).parent))
from practice import token_score
from analyze_practice import record_grid
from selection import select


def test_symmetric_token_component_handles_word_order_and_rejects_empty_agreement():
    original=[dict(l=i,r=j,jw=1. if i==j else .2) for i in range(2) for j in range(2)]
    swapped=[dict(l=i,r=j,jw=1. if i!=j else .2) for i in range(2) for j in range(2)]
    assert token_score(original,2,2)==token_score(swapped,2,2)==1
    assert token_score([],0,2)==0
    uneven=[dict(l=0,r=0,jw=1),dict(l=0,r=1,jw=.2)]
    reverse=[dict(l=v['r'],r=v['l'],jw=v['jw']) for v in uneven]
    assert token_score(uneven,1,2)==token_score(reverse,2,1)==.8


def test_record_grid_weights_each_strict_field_and_ignores_absent_fields():
    total=np.array([[.8,.2,.5,2.]])
    counts=np.array([[1.,1.,1.,3.]])
    scores=record_grid(total,counts,[(10,6,2,2)],[1])
    assert scores[0,0]==pytest.approx(.71/1.2)
    # Company missing: neither zero disagreement nor a weight in denominator.
    total[0,1]=0;counts[0,1]=0
    assert record_grid(total,counts,[(10,6,2,2)],[1])[0,0]==pytest.approx(.65/.9)


def test_unavailable_reduced_support_is_penalized_only_in_evaluation():
    total=np.zeros((2,2));counts=np.zeros((2,2))
    assert record_grid(total,counts,[(20,0)],[1,0]).tolist()==[[-2.],[2.]]


def test_record_prediction_factory_uses_each_outer_fold():
    rows=[]
    for group in range(12):
        for i,(y,c,j) in enumerate([(1,.6,.6),(0,.9,.1),(0,.1,.9)]):
            rows.append(dict(id=f'{group}-{i}',partition='dev',cluster=str(group),cohort='test',label=y,features={'C':c,'JW':j}))
    x=np.array([[r['features'][k] for k in ('C','JW')] for r in rows]);calls=[]
    def factory(weights,repeat,fold):
        calls.append((repeat,fold));return x@(np.array(weights).T/20)
    result=select(rows,['C','JW'],repeats=3,count=3,prediction_factory=factory,positive_weights_only=True)
    assert sorted(calls)==[(r,f) for r in range(3) for f in range(3)]
    assert all(v>0 for v in result['selected']['weights'].values())
    assert all(v['mean_gain']>v['paired_se'] for v in result['selected']['inclusion'].values())
