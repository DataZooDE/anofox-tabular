"""Synthetic exam tests: never access a reserved fixture."""
import importlib.util
import json
from pathlib import Path
import numpy as np
import pytest

spec = importlib.util.spec_from_file_location('exam', Path(__file__).parents[1] / 'heldout4.py')
exam = importlib.util.module_from_spec(spec)
spec.loader.exec_module(exam)


def test_guard_and_resume(tmp_path):
    report = tmp_path / 'result.json'
    with exam.ExamRun(report, resume=False) as run:
        run.cache('vectors', lambda: {'v': [1, 0]})
    with pytest.raises(RuntimeError):
        exam.ExamRun(report, resume=False).__enter__()
    with exam.ExamRun(report, resume=True) as run:
        assert run.cache('vectors', lambda: pytest.fail('recomputed')) == {'v': [1, 0]}
        run.once('score', lambda: {'verdict': 'PASS'})
    with exam.ExamRun(report, resume=True) as run:
        assert run.once('score', lambda: pytest.fail('rescored')) == {'verdict': 'PASS'}
    report.write_text('{}')
    with pytest.raises(RuntimeError):
        exam.ExamRun(report, resume=True).__enter__()


def test_uncertain_scoring_fails_closed(tmp_path):
    report = tmp_path / 'result.json'
    with exam.ExamRun(report, False) as run:
        with pytest.raises(ZeroDivisionError):
            run.once('score', lambda: 1 / 0)
    with exam.ExamRun(report, True) as run:
        with pytest.raises(RuntimeError, match='uncertain'):
            run.once('score', lambda: pytest.fail('rescored'))


def test_concurrent_resume_refused(tmp_path):
    report = tmp_path / 'result.json'
    with exam.ExamRun(report, False):
        with pytest.raises(RuntimeError):
            with exam.ExamRun(report, True):
                pass


def test_resume_binding(tmp_path):
    with exam.ExamRun(tmp_path / 'result.json', False) as run:
        run.bind({'model': 'a'})
    with exam.ExamRun(tmp_path / 'result.json', True) as run:
        with pytest.raises(ValueError):
            run.bind({'model': 'b'})


def test_verdict_missing_nan_boundary_and_comparison():
    gates = {'text_embed_granite': {'floors': {'x': .9}},
             'text_map_to_catalogue': {'floors': {'y': .8}}}
    values = {'text_embed_granite': {'x': {'value': .9, 'n': 10, 'keys': 2}},
              'text_map_to_catalogue': {'y': {'value': .8, 'n': 10, 'keys': 2}}}
    assert exam.verdict(gates, values, {k: {'passed': True} for k in ('vectors', 'dense', 'mapping')})['verdict'] == 'PASS'
    assert exam.verdict(gates, values, {'vectors': {'passed': False}})['verdict'] == 'FAIL'
    del values['text_map_to_catalogue']['y']
    assert exam.verdict(gates, values, {'vectors': {'passed': True}})['verdict'] == 'FAIL'
    values['text_embed_granite']['x']['value'] = float('nan')
    assert exam.verdict(gates, values, {})['verdict'] == 'FAIL'


def test_parity_ties_and_distant_key():
    reference = np.array([[1., .999, .1], [1., .997, .1]])
    assert exam.hit_parity(reference, [1, 0])['passed']
    assert not exam.hit_parity(reference, [1, 1])['passed']
    assert not exam.hit_parity(reference, [2, 0])['passed']
    assert exam.hit_parity(np.array([[1., 1.]]), [1])['near_ties'] == 1


def test_auc_ties_and_strata():
    assert exam.auc([1, 0], [1, 0]) == .5
    pairs = [dict(task='gleif', group='g1', label=1, rename=False, key='a'),
             dict(task='gleif', group='g2', label=1, rename=True, key='b'),
             dict(task='gleif', group='g3', label=0, rename=False, key='c')]
    result = exam.identity_metrics(pairs, [.9, .1, .5])
    assert result['gleif.alias.auc']['value'] == 1
    assert result['gleif.rename.auc']['value'] == 0
    assert result['gleif.all.auc']['value'] == .5


def test_dev_path_guard(tmp_path):
    with pytest.raises(ValueError):
        exam.read_json(tmp_path / 'heldout4.json', split='dev')


def test_report_order(tmp_path):
    report = {'verdict': 'FAIL', 'floors': [], 'parity': {}, 'comparison': {}, 'not_run': ['exam']}
    exam.write_report(tmp_path / 'result.json', report)
    assert json.loads((tmp_path / 'result.json').read_text())['verdict'] == 'FAIL'
    md = (tmp_path / 'result.md').read_text()
    assert md.index('FAIL') < md.index('Floor') < md.index('Parity') < md.index('Comparison') < md.index('Not run')


def test_missing_parity_is_not_pass():
    gates = {k: {'floors': {'x': .5}} for k in exam.ENTRIES}
    values = {k: {'x': {'value': 1., 'n': 1, 'keys': 1}} for k in exam.ENTRIES}
    assert exam.verdict(gates, values, {'vectors': {'passed': True}})['verdict'] == 'FAIL'


def test_groups_no_match_and_unique_keys():
    data = {'catalogue': [{'material_no': 'a'}, {'material_no': 'b'}],
            'materials': [dict(material_no='a', group='original', cohort='EN_to_DE'),
                          dict(material_no='a', group='original', cohort='EN_to_DE'),
                          dict(material_no='', group='original', cohort='EN_to_DE'),
                          dict(material_no='b', group='messy', cohort='EN_to_DE')]}
    scores = exam.material_metrics(data, [0, 1, 0, 1])
    assert scores['materials.original.EN_to_DE.recall_at_1'] == dict(value=.5, n=2, correct=1, keys=1)
    assert scores['materials.messy.EN_to_DE.recall_at_1'] == dict(value=1., n=1, correct=1, keys=1)


def test_comparison_requires_published_verdict(tmp_path):
    with exam.ExamRun(tmp_path / 'result.json', False) as run:
        with pytest.raises(RuntimeError, match='published'):
            exam.comparison(None, run, {}, [])


def test_vectors_reject_nonfinite():
    with pytest.raises(ValueError, match='vectors'):
        exam.matrices({}, [{'record_id': 'a'}], np.full((1, 768), np.nan))


def test_reserved_design_from_documented_counts_only():
    rows = []
    for group, counts in {'original': [(300,100),(300,100),(300,200),(300,200)],
                          'messy': [(120,78),(120,77),(120,88),(120,85)]}.items():
        for cohort, (n, keys) in zip(exam.COHORTS, counts):
            rows += [dict(material_no=str(i % keys), group=group, cohort=cohort) for i in range(n)]
    rows += [dict(material_no='', group='original', cohort='same_EN')] * 60
    vendors = [{}] * 521
    truth = [dict(entity_id=str(i % 400)) for i in range(521)]
    gleif = ([dict(is_match='true', is_rename='false')] * 30 +
             [dict(is_match='true', is_rename='true')] * 44 +
             [dict(is_match='false', is_rename='false')] * 74)
    exam.validate_reserved_design(rows, vendors, truth, gleif)
    with pytest.raises(ValueError, match='denominator'):
        exam.validate_reserved_design(rows[1:], vendors, truth, gleif)


def test_development_vector_reuse_refuses_exam(tmp_path):
    source = tmp_path / 'old'
    source.mkdir()
    manifest = dict(split='dev', sources={}, extension='x', feed_sha256='a')
    (source / 'manifest.json').write_text(json.dumps(manifest))
    with exam.ExamRun(tmp_path / 'result.json', False) as run:
        with pytest.raises(ValueError):
            exam.reuse_dev_vectors(run, source, dict(manifest, split='heldout4'), 0)
        with pytest.raises(ValueError):
            exam.reuse_dev_vectors(run, source, dict(manifest, feed_sha256='b'), 0)


def test_vendor_retrieval_country_block_and_duplicate_only():
    data = dict(vendors=[dict(record_id='a', country='DE'),dict(record_id='b', country='DE'),dict(record_id='c', country='GB')],
                vendor_truth=[dict(record_id='a', entity_id='x'),dict(record_id='b', entity_id='x'),dict(record_id='c', entity_id='z')])
    records = [dict(record_id='vendor:' + key) for key in 'abc']
    metrics = exam.vendor_retrieval(data, records, np.array([[1.,0.],[1.,0.],[1.,0.]]))
    assert metrics['vendors.all.recall_at_1'] == dict(value=1., n=2, keys=1)
    assert 'vendors.EN.recall_at_1' not in metrics


def test_reserved_cli_requires_go_before_any_input(monkeypatch):
    monkeypatch.setattr(exam.sys, 'argv', ['exam', '--split', 'heldout4'])
    monkeypatch.setattr(exam, 'load_data', lambda _: pytest.fail('read reserved input'))
    monkeypatch.setattr(exam.ExamRun, '__enter__', lambda _: pytest.fail('created exam marker'))
    with pytest.raises(SystemExit) as exc:
        exam.main()
    assert exc.value.code == 2


def test_reserved_cli_rejects_development_cache(monkeypatch):
    monkeypatch.setattr(exam.sys, 'argv', ['exam', '--split', 'heldout4', '--go', '--dev-vectors', '/tmp/dev'])
    monkeypatch.setattr(exam.ExamRun, '__enter__', lambda _: pytest.fail('created exam marker'))
    with pytest.raises(SystemExit) as exc:
        exam.main()
    assert exc.value.code == 2


def test_exact_gap_boundary():
    assert exam.hit_parity(np.array([[.002, 0., -1.]]), [1])['passed']
