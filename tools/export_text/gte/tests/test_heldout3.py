"""Synthetic only: never opens a real evaluation fixture."""
import copy
import sys
from pathlib import Path
import pytest
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from heldout3 import paired, exact_mcnemar, checked_records, assess, atomic, digest


def test_paired_strict_improvement_and_exact_two_sided_p():
    result = paired([1,1,1,11], [11,11,1,1])
    assert (result['gte_only'], result['e5_only'], result['both'], result['neither']) == (2,1,1,0)
    assert result['passed'] and result['exact_mcnemar_p'] == 1
    assert not paired([1,11], [11,1])['passed']
    assert exact_mcnemar(6,0) == 0.03125
    assert exact_mcnemar(0,0) == 1


def fixture():
    truth = dict(catalogue=[dict(material_no='c')],
        materials=[dict(record_id='m',material_no='c',language='DE',cross_language='true')],
        vendors=[dict(record_id=str(i),country='DE') for i in range(2)],
        vendor_truth=[dict(record_id=str(i),entity_id='one') for i in range(2)],
        pairs=[dict(pair_id=str(i),is_match='true' if i<2 else 'false',is_rename='true' if i==0 else 'false') for i in range(3)])
    ids=['cat:c','mat:m','vendor:0','vendor:1']+[str(i)+':'+s for i in range(3) for s in ('legal_name','variant_name')]
    predictions={b:dict(records=[dict(record_id=i,normalized=[1.]+[0.]*(d-1),ids=[0,2]) for i in ids])
                 for b,d in [('hf',768),('f32',768),('q8',768),('e5',384)]}
    return predictions,truth


def test_every_floor_parity_and_pairing_are_required():
    p,t=fixture()
    gates=dict(fp32_cosine_min=.999,floors={'materials.DE_to_EN.recall_at_10':1.,'gleif.all.auc':.5})
    result=assess(p,t,gates)
    assert all(r['passed']['f32'] for r in result['floors'])
    assert result['parity']['f32']['passed']
    assert not result['fp32_passed']  # equal baseline is not strict improvement
    assert not result['q8']['passed']
    gates['floors']['gleif.all.auc']=.500001
    assert not assess(p,t,gates)['floors'][1]['passed']['f32']
    p['q8']['records'][0]['ids']=[0,7,2]
    assert not assess(p,t,gates)['parity']['q8']['passed']


def test_checkpoint_coverage_and_checksum(tmp_path):
    p,_=fixture(); rows=p['f32']['records']
    target=tmp_path/'saved.json'
    atomic(target,dict(records=rows,records_sha256=digest(rows)))
    assert checked_records(p['f32'],rows,768)==rows
    with pytest.raises(ValueError):checked_records(p['f32'],rows[::-1],768)
    with pytest.raises(ValueError):checked_records(p['f32'],rows,384)
