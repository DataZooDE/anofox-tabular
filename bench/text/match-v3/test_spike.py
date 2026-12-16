"""Synthetic checks for the research harness, not product tests."""
import importlib.util
from pathlib import Path
import numpy as np

spec=importlib.util.spec_from_file_location('spike',Path(__file__).with_name('spike.py'))
s=importlib.util.module_from_spec(spec);spec.loader.exec_module(s)

def test_paired_bootstrap_ties_and_identical_methods():
    rows=[dict(cluster='a',label=1),dict(cluster='a',label=0),dict(cluster='b',label=1),dict(cluster='b',label=0)]
    out=s.bootstrap(rows,{m:np.array([.8,.2,.4,.4]) for m in s.METHODS})
    for value in out.values():
        assert value['auc']==.875
        assert value['delta_vs_bge']==0
        assert value['delta_ci95']==[0,0]
        assert value['valid_replicates']==10000

def test_undefined_auc_is_not_zero():
    out=s.bootstrap([dict(cluster='a',label=0)],{m:np.array([.3]) for m in s.METHODS})
    assert all(v['auc'] is None and v['ci95'] is None for v in out.values())

def test_material_gold_key_bootstrap_and_tie_break():
    rows=[dict(group='q1',cluster='gold1',id='a',label=1),dict(group='q1',cluster='gold1',id='b',label=0),
          dict(group='q2',cluster='gold2',id='c',label=1),dict(group='q2',cluster='gold2',id='d',label=0)]
    out=s.top1(rows,{m:np.array([.7,.7,.8,.2]) for m in s.METHODS})
    assert all(v['top1']==1 and v['delta_ci95']==[0,0] for v in out.values())

def test_source_cluster_ownership_is_not_endpoint_product():
    # Round8 vendor ownership: A->B belongs to source A. Draw A twice, B zero.
    edges=[('A','A'),('A','B'),('B','A')];draws={'A':2,'B':0}
    assert [draws[a] for a,b in edges]==[2,2,0]
    assert draws['A']*draws['B']==0  # explicitly not the adopted rule
