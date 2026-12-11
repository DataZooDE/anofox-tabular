"""Synthetic scorer checks, without accessing any evaluation fixture or model."""
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from heldout2_report import measure, agreement


def test_paired_metrics_and_unseen_lexicon():
    unit=dict(label='unit',start=2,end=6,text='pcs.')
    row=dict(record_id='toy',language='EN',split='heldout2',text='3 pcs.',spans=[unit])
    valid=[dict(row,record_id='validation-toy',split='validation')]
    raw={'toy':[dict(unit,end=5)]}; on={'toy':[unit]}
    before=measure([row],valid,raw,['pcs']);after=measure([row],valid,on,['pcs'])
    def metric(data,kind,cohort='all'):
        return next(r for r in data['metrics'] if r['language']=='EN' and r['label']=='unit' and r['kind']==kind and r['cohort']==cohort)
    assert metric(before,'exact')['f1']==0
    assert metric(before,'relaxed')['f1']==1
    assert metric(after,'exact')['f1']==1
    # The truncated predicted surface is unseen even though the full gold unit is seen.
    assert metric(before,'exact','unseen_surface')['predicted']==1
    assert metric(before,'exact','unseen_surface')['expected']==0
    recall=next(r for r in after['recalls'] if r['language']=='EN' and r['slice']=='unit_abbreviation')
    assert recall['expected']==1 and recall['exact_recall']==1
    assert agreement(on,raw,[row],'EN')['agreement']==0


def test_dn_with_and_without_space_and_nonabbreviation_unit():
    text='DN50 DN 50 kg.'
    spans=[dict(label='dimension',start=0,end=4),dict(label='dimension',start=5,end=10),dict(label='unit',start=11,end=13)]
    row=dict(record_id='toy',language='DE',split='heldout2',text=text,spans=spans)
    result=measure([row],[],{'toy':spans[:1]},['pcs'])
    dn=next(r for r in result['recalls'] if r['language']=='DE' and r['slice']=='DN')
    unit=next(r for r in result['recalls'] if r['language']=='DE' and r['slice']=='unit_abbreviation')
    assert dn['expected']==2 and dn['exact_recall']==.5
    assert unit['expected']==0 and unit['exact_recall'] is None
