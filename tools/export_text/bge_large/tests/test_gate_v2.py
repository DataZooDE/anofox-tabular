from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import pytest
from gate_v2 import parity, attach_groups, assess_v2


def rows(scores):
    return [dict(id=str(i),task='materials',group='q',score=s,cohort='EN',label=i==0,cross_language=False,material_group='original') for i,s in enumerate(scores)]


def test_swap_rule_inversions_and_first_hit():
    r=rows([.9,.5009,.5])
    assert parity(r,[.9,.5,.5009])['passed']
    assert not parity(rows([.501,.5]),[.5,.501])['passed']
    r=rows([.9,.504,.502,.5])
    assert not parity(r,[.9,.502,.502,.502])['passed'] # score error, no transitive allowance
    assert not parity(rows([.9,.51,.5]),[.9,.49,.5])['passed']
    assert parity(rows([.9,.5,.5]),[.9,.4999,.5001])['passed']
    with pytest.raises(ValueError):parity(rows([.9]),[float('nan')])


def test_cases_are_labels_only_and_unknown_kind_rejected():
    source=[dict(record_id='a',description='unchanged'),dict(record_id='b',description='also unchanged')]
    result=attach_groups(source,[dict(record_id='b',kind='messy_specification'),dict(record_id='a',kind='original')],{'original':'original','messy_specification':'messy_specification'})
    assert result[1]['material_group']=='messy_specification'
    assert result[1]['description']=='also unchanged' and 'material_group' not in source[1]
    with pytest.raises(ValueError):attach_groups(source,[dict(record_id='a',kind='unknown')],{})


def test_same_language_only_and_cross_is_report_only():
    import json
    from pathlib import Path
    gate=json.loads((Path(__file__).resolve().parents[4]/'bench/text/gates.json').read_text())['text_match_v2']
    data=[]
    for group in ('original','messy_specification'):
        for lang in ('EN','DE'):
            for cross in (False,True):
                data.append(dict(id=f'{group}{lang}{cross}',task='materials',group=f'{group}{lang}{cross}',cohort=lang,label=int(not cross),cross_language=cross,material_group=group,score=.5))
    for task in ('vendors','gleif'):
        for i in range(2):data.append(dict(id=f'{task}{i}',task=task,group=f'{task}{i}',cohort='DE',label=i,rename=False,score=float(i)))
    result=assess_v2(data,[r['score'] for r in data],gate)
    assert result['all_gates_pass']
    assert result['materials']['original']['cross']['all']['top1']==0
    assert all('.cross.' not in g['metric'] for g in result['gates'])

def test_reserved_split_guard_runs_before_any_input_access(monkeypatch):
    from once_v2 import frozen_gate
    def forbidden(*args,**kwargs):raise AssertionError('No file should be read before authorization')
    monkeypatch.setattr(Path,'read_text',forbidden)
    with pytest.raises(PermissionError):frozen_gate('not-a-commit',False)
    with pytest.raises(PermissionError):frozen_gate('',True)


def test_near_tie_bound_is_per_inversion_not_transitive():
    r=rows([.9,.504,.5025,.501])
    result=parity(r,[.9,.501,.5025,.504],score_limit=1.)
    assert not result['passed'] and len(result['disallowed_inversions'])==1
    assert parity(rows([.9,.502,.5]),[.9,.5,.502],score_limit=1.,swap_limit=.0021)['passed']

def test_model_card_metadata_matches_shipped_registry():
    import hashlib,json
    root=Path(__file__).resolve().parents[4]
    card=(root/'tools/export_text/bge_large/MODEL_CARD.md').read_bytes()
    digest=hashlib.sha256(card).hexdigest()
    manifest=json.loads((root/'tools/export_text/bge_large/manifest.json').read_text())
    assert manifest['files']['MODEL_CARD.md']=={'bytes':len(card),'sha256':digest}
    assert f'"MODEL_CARD.md", "{digest}", {len(card)}ULL' in (root/'src/anofox_match_registry.inc').read_text()

def test_future_hf_resume_keeps_group_labels_without_inference(tmp_path,monkeypatch):
    import json
    import once_reference
    from checkpoint import Checkpoints
    from reference import sha
    row=dict(id='synthetic',material_group='messy_specification')
    inputs=tmp_path/'pairs.json';inputs.write_text(json.dumps(dict(split='synthetic',records=[row])))
    plan=dict(inputs_sha256=sha(inputs),source_pins=sha(Path(once_reference.__file__).with_name('source.json')),batch_size=16)
    store=Checkpoints(tmp_path,'hf-bge',plan)
    store.write(0,dict(records=[dict(row,logit=0.,score=.5)]));store.close()
    def forbidden(*args):raise AssertionError('Saved pair must not be rescored')
    monkeypatch.setattr(once_reference,'load',forbidden)
    once_reference.hf(tmp_path,tmp_path,expected_split='synthetic')
    result=json.loads((tmp_path/'hf.json').read_text())
    assert result['split']=='synthetic' and result['records'][0]['material_group']=='messy_specification'
    with pytest.raises(FileExistsError):once_reference.hf(tmp_path,tmp_path,expected_split='synthetic')


def test_swap_gap_limit_inclusive():
    assert parity(rows([.9,.002,0.]),[.9,0.,.002],score_limit=1.)['passed']
    assert not parity(rows([.9,.002001,0.]),[.9,0.,.002001],score_limit=1.)['passed']

def test_freeze_requires_immutable_commit_id():
    from once_v2 import frozen_gate
    with pytest.raises(ValueError):frozen_gate('main',True)

def test_future_report_uses_saved_outputs_and_does_not_edit_gates(tmp_path):
    import json
    from types import SimpleNamespace
    from once_v2 import report
    root=Path(__file__).resolve().parents[4]
    gate_path=root/'bench/text/gates.json';before=gate_path.read_bytes()
    gate=json.loads(before)['text_match_v2'];gate['split']='synthetic'
    data=[]
    for group in ('original','messy_specification'):
        for lang in ('EN','DE'):
            data.append(dict(id=group+lang,task='materials',group=group+lang,material_group=group,cohort=lang,label=1,cross_language=False,score=.9))
    for task in ('vendors','gleif'):
        for i in range(2):data.append(dict(id=task+str(i),task=task,group=task+str(i),cohort='DE',label=i,rename=False,score=float(i)))
    for name,value in {'inputs.json':dict(split='synthetic',gleif_zero_overlap_counts={},no_match_materials=0),
                       'hf.json':dict(split='synthetic',records=data),
                       'ggml.json':dict(records=[dict(id=r['id'],score=r['score']) for r in data]),
                       'provenance.json':{},'ggml.exit.json':{},'pairs.json':{},'e5-rankings.json':{}}.items():
        (tmp_path/name).write_text(json.dumps(value))
    (tmp_path/'e5-vectors.npy').write_bytes(b'synthetic')
    for name in ('prepare','e5','hf-bge','ggml'):
        (tmp_path/(name+'.started')).write_text('{}')
        (tmp_path/(name+'.attempts.jsonl')).write_text('{}\n')
    report(SimpleNamespace(directory=tmp_path,freeze_commit='synthetic-test'),gate)
    assert json.loads((tmp_path/'report-v2.json').read_text())['passed']
    assert 'Cross-language diagnostics (not gated)' in (tmp_path/'report-v2.md').read_text()
    assert gate_path.read_bytes()==before
