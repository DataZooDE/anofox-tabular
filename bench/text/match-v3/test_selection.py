"""Synthetic tests for development selection; no models or fixture files needed."""
import importlib.util
from pathlib import Path
import numpy as np
import pytest

spec = importlib.util.spec_from_file_location('selection', Path(__file__).with_name('selection.py'))
s = importlib.util.module_from_spec(spec)
spec.loader.exec_module(s)


def rows():
    return [dict(id=f'{g}-{y}', partition='dev', cluster=str(g), cohort='names', label=y,
                 features={'C': .9 if y else .1, 'JW': .9 if y else .1})
            for g in range(12) for y in (0, 1)]


def test_grid_is_exact_simplex_in_twentieths():
    grid = s.grid(3)
    assert len(grid) == 231
    assert all(sum(w) == 20 and min(w) >= 0 for w in grid)
    assert (7, 8, 5) in grid


@pytest.mark.parametrize('partition', ['check', 'boundary', 'heldout6', ''])
def test_rejects_non_development_rows(partition):
    data = rows()
    data[0]['partition'] = partition
    with pytest.raises(ValueError, match='development'):
        s.validate(data, ['C', 'JW'])


def test_no_cluster_crosses_a_fold_and_order_does_not_change_folds():
    data = rows()
    plans = s.folds(data, repeats=3, count=3, seed=14)
    reverse = s.folds(list(reversed(data)), repeats=3, count=3, seed=14)
    assert plans == reverse
    for plan in plans:
        assert set(plan) == {r['cluster'] for r in data}
        assert set(plan.values()) == {0, 1, 2}


def test_one_class_or_impossible_grouping_fails_closed():
    data = rows()
    for r in data:
        r['cluster'] = 'all'
    with pytest.raises(ValueError, match='group'):
        s.folds(data, repeats=3, count=3, seed=14)


def test_redundant_component_gets_zero_and_result_is_preparation_only():
    result = s.select(rows(), ['C', 'JW'], repeats=3, count=3, seed=14)
    assert result['selected']['weights'] == {'C': 1.0, 'JW': 0.0}
    assert result['status'] == 'tooling rehearsal; not frozen weights'
    assert result['selected']['mean_auc'] == 1


def test_complementary_components_can_both_help():
    data = []
    # Each component fails on one negative; the weighted sum separates both.
    for g in range(12):
        for i, (y, c, j) in enumerate([(1, .6, .6), (0, .9, .1), (0, .1, .9)]):
            data.append(dict(id=f'{g}-{i}', partition='dev', cluster=str(g),
                             cohort='names', label=y, features={'C': c, 'JW': j}))
    result = s.select(data, ['C', 'JW'], repeats=3, count=3, seed=14)
    assert all(w > 0 for w in result['selected']['weights'].values())
    assert result['selected']['weights'] != {'C':.5, 'JW':.5}
    assert result['selected']['mean_auc'] == 1
    assert all(x['mean_gain'] > x['paired_se'] for x in result['selected']['inclusion'].values())


def test_round_weight_preference():
    assert s.simplicity((12, 8)) < s.simplicity((13, 7))
    assert s.simplicity((20, 0)) < s.simplicity((12, 8))


def test_one_standard_error_uses_best_error_and_excludes_unadmitted():
    weights = [(20, 0), (12, 8), (13, 7)]
    best, eligible, chosen = s.one_se_choice([.96, .975, .98], [.9, .005, .01], weights, [0,1,2])
    assert best == 2 and eligible == [1,2] and chosen == 1
    assert s.one_se_choice([.99, .975, .98], [.01]*3, weights, [1,2])[2] == 1


def test_empty_fields_do_not_change_record_score_or_required_count():
    base = [dict(filled=True, score=.8, weight=.6, status='ok'),
            dict(filled=True, score=.4, weight=.4, status='ok')]
    result = s.record(base)
    extra = s.record(base + [dict(filled=False, score=None, weight=.9, status='missing')] * 8)
    assert result['score'] == extra['score'] == pytest.approx(.64)
    assert extra['compared'] == 2 and extra['coverage'] == .2
    assert extra['status'] == 'ok'
    assert s.record(base[:1])['status'] == 'insufficient'
    assert s.record([])['score'] is None


def test_invalid_filled_value_is_not_silently_removed_as_empty():
    result = s.record([dict(filled=True, score=.8, weight=.6, status='ok'),
                       dict(filled=True, score=None, weight=.4, status='invalid')])
    assert result['status'] == 'invalid' and result['score'] is None


def test_null_nonfinite_and_out_of_range_features_fail_closed():
    for value in (None, float('nan'), 1.2):
        data = rows()
        data[0]['features']['C'] = value
        with pytest.raises(ValueError, match='feature'):
            s.validate(data, ['C', 'JW'])


def test_preparer_ignores_check_scores_before_access_and_audits_cosine_roundoff():
    spec = importlib.util.spec_from_file_location('prepare', Path(__file__).with_name('prepare_selection.py'))
    p = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(p)
    data = dict(rows=[dict(partition='dev', task='vendors', group='v1', cluster='c1', label=1),
                      dict(partition='check')], scores={'C':[1.0000001], 'JW':[1.]})
    out = p.prepare(data)
    assert len(out['rows']) == 1 and out['rows'][0]['features']['C'] == 1
    assert out['provenance']['cosine_upper_clamps'] == 1
