"""Development/synthetic tests only; never open a reserved fixture."""
import hashlib
from pathlib import Path
import pytest
import heldout5 as exam


def test_frozen_module():
    assert hashlib.sha256((exam.HERE/'scoring_rules.py').read_bytes()).hexdigest() == exam.RULES_SHA


def test_missing_floors_fail_closed_before_marker(monkeypatch):
    monkeypatch.setattr(exam.sys,'argv',['exam','--split','heldout5','--go'])
    monkeypatch.setattr(exam,'read_json',lambda _: {})
    monkeypatch.setattr(exam.ExamRun,'__enter__',lambda _: pytest.fail('exam marker created'))
    with pytest.raises(RuntimeError,match='floors not frozen'):
        exam.main()


def test_complete_floors_and_report_only_rejection():
    raw={e:dict(model=exam.MODEL,revision=exam.REVISION,floors=dict.fromkeys(names,.5)) for e,names in exam.REQUIRED.items()}
    assert not exam.prepared_gates(raw)[1]
    raw[exam.ENTRIES[0]]['floors']['gleif.no_visible_link.auc']=.5
    with pytest.raises(ValueError,match='unsupported'):
        exam.prepared_gates(raw)


def test_placeholders_cannot_pass():
    gates, missing = exam.prepared_gates({})
    metrics={e:{m:dict(value=1.,n=10,keys=2) for m in names} for e,names in exam.REQUIRED.items()}
    result=exam.verdict(gates,metrics,{k:dict(passed=True) for k in ('vectors','dense','mapping')})
    assert len(missing)==18 and result['verdict']=='BLOCKED'
    assert not any(r['passed'] for r in result['floors'])


def test_alias_split_reuses_all_negatives_and_collapses_orientations():
    pairs=[]; scores=[]
    for i,(a,b,label,rename,score) in enumerate([
        ('Amberstone Pumps GmbH','Amberstone Valves AG',1,False,.9),
        ('Aster GmbH','Cedar AG',1,False,.1),
        ('Old GmbH','New GmbH',1,True,.8),
        ('Same GmbH','Same AG',0,False,.5), # visible NEGATIVE still included in both strata
        ('Pine GmbH','Oak AG',0,False,.2)]):
        for suffix in ('ab','ba'):
            pairs.append(dict(task='gleif',group=str(i),id=str(i)+':'+suffix,a=a,b=b,label=label,rename=rename,key=str(i)))
            scores.append(score)
    result=exam.identity_metrics(pairs,scores)
    assert result['gleif.visible_link.auc']==dict(value=1.,n=3,keys=3,positive=1,negative=2)
    assert result['gleif.no_visible_link.auc']==dict(value=0.,n=3,keys=3,positive=1,negative=2)
    assert result['gleif.alias.auc']['value']==.5


def test_tversky_not_jaccard():
    data=dict(catalogue=[dict(canonical_en='DN32 PN16 S1',canonical_de='')],materials=[dict(description='DN32')])
    assert exam.numeric_scores(None,data)[0,0]==pytest.approx(2/3)
