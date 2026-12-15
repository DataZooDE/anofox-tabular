"""Synthetic bootstrap contracts: no evaluation fixtures or model inference."""
import importlib.util
from pathlib import Path
import numpy as np
import pytest

SPEC=importlib.util.spec_from_file_location('granite_floors',Path(__file__).parents[1]/'floors.py')
floors=importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(floors)

def test_prohibited_filename_rejected_before_io(tmp_path):
    p=tmp_path/'never-heldout4-read.json'
    with pytest.raises(ValueError,match='forbidden'):
        floors.read_json(p)

def test_exact_achievable_fraction_and_strict_failure():
    assert floors.lower_floor(np.array([2/3]*100),3)==2/3
    assert floors.lower_floor(np.array([.51]*100),10)==.5
    assert floors.failure_probability(np.array([.5,.4,.6]),.5)==1/3

def test_original_multiplicities():
    assert floors.multiplicities(300,100).tolist()==[3]*100
    m=floors.multiplicities(300,200)
    assert len(m)==200 and m.sum()==300 and (m==1).sum()==(m==2).sum()==100

def test_second_stage_resamples_requests_not_only_cluster_means():
    draws=floors.draw_requests(np.random.default_rng(42),np.array([[0,1],[0,1]]),np.full(2000,0),1)
    assert set(draws.tolist())=={0,1}

def test_joint_probability_uses_paired_replicates():
    a=np.array([0.,1.,0.,1.]);b=a.copy()
    assert floors.joint_failure([a,b],[.5,.5])==.5
    assert floors.joint_failure([a,1-a],[.5,.5])==1.

def test_auc_ties_and_discrete_grid():
    assert floors.auc([1,1],[1,1])==.5
    assert floors.auc([2],[1,2])==.75
    assert floors.auc_floor(np.array([.755]*100),2,3)==.75

def test_seed_is_deterministic():
    outcomes=np.array([[0,1,1],[1,1,1]])
    a=floors.draw_requests(np.random.default_rng(7),outcomes,np.arange(30)%2,3)
    b=floors.draw_requests(np.random.default_rng(7),outcomes,np.arange(30)%2,3)
    np.testing.assert_array_equal(a,b)


def test_original_bootstrap_preserves_paired_outcomes():
    outcomes = np.array([[[0, 0], [1, 1]], [[1, 1], [1, 1]]])
    values = floors.bootstrap_original(outcomes, 'EN_to_DE', np.random.default_rng(42), 2000)
    np.testing.assert_array_equal(values[:, 0], values[:, 1])
    assert abs(values[:, 0].mean() - .75) < .01
    assert values[:, 0].std() > .02


def test_original_all_success_stays_one():
    values = floors.bootstrap_original(np.ones((4, 3, 2)), 'same_EN', np.random.default_rng(42), 10)
    np.testing.assert_array_equal(values, np.ones((10, 2)))


def test_guard_rejects_symlink_alias(tmp_path):
    link = tmp_path / 'alias.json'
    link.symlink_to(tmp_path / 'forbidden-heldout4.json')
    with pytest.raises(ValueError, match='forbidden'):
        floors.read_json(link)


def test_pair_collapse_uses_max_and_validates_orientations():
    rows = [dict(id='x:ab', group='x', label=1), dict(id='x:ba', group='x', label=1)]
    assert floors.collapse_pairs(rows, {'x:ab': .1, 'x:ba': .2})[0]['score'] == .2
    with pytest.raises(ValueError, match='orientations'):
        floors.collapse_pairs(rows[:1], {'x:ab': .1})


def test_messy_balanced_kinds_and_fallback_stays_in_key():
    rows = [dict(key='a', kind='a', dense=1, numbers=0)]
    values, audit = floors.bootstrap_messy(rows, 78, np.random.default_rng(42), 20)
    np.testing.assert_array_equal(values, np.tile([1., 0.], (20, 1)))
    assert audit['fallback_requests'] == 20 * 90
    assert audit['requested_per_kind'] == dict.fromkeys('abcd', 20 * 30)
    assert audit['keys_once'] == 36 and audit['keys_twice'] == 42


def test_vendor_scaling_keeps_negative_only_clusters():
    clusters = [([1.], [0.]), ([], [2.])]
    values, counts = floors.bootstrap_vendor(clusters, np.random.default_rng(1), 100)
    assert counts['positive_min'] == counts['positive_max'] == 60
    assert counts['negative_min'] >= 60
    assert counts['negative_max'] > 60
    assert (values < 1).all()


def test_component_draw_reaches_exact_quota():
    rng = np.random.default_rng(42)
    positive, negative = floors.draw_component_pairs([([1., 2.], []), ([], [-1.]), ([3.], [-2.])], 30, 74, rng)
    assert len(positive) == 30 and len(negative) == 74
    assert set(positive) <= {1., 2., 3.}
    assert set(negative) <= {-1., -2.}


def test_proposed_gates_preserve_other_entries():
    old = {'text_embed': {'floors': {'x': .42}}, 'text_embed_gte': {'status': 'FAIL'}}
    updated = floors.merge_gates(old, {'text_embed_granite': {'status': 'proposed'}, 'text_map_to_catalogue': {}})
    assert updated['text_embed'] == old['text_embed']
    assert updated['text_embed_gte'] == old['text_embed_gte']
    assert set(old) == {'text_embed', 'text_embed_gte'}


def test_component_pair_draw_keeps_labels_coupled_until_quota():
    rng = np.random.default_rng(42)
    for _ in range(20):
        p, n = floors.draw_component_pairs([([1.], [1.]), ([0.], [0.])], 30, 30, rng)
        assert len(p) == len(n) == 30
        assert floors.auc(p, n) == .5


def test_frozen_proposal_cannot_be_overwritten():
    with pytest.raises(ValueError, match='non-proposed'):
        floors.merge_gates({'text_embed_granite': {'status': 'frozen'}},
                          {'text_embed_granite': {}, 'text_map_to_catalogue': {}})


def test_joint_quantile_search_respects_lattice_and_next_step():
    a = np.arange(100) / 100
    specs = [floors.prepare_floor(a, 100), floors.prepare_floor(a[::-1], 100)]
    result = floors.calibrate_quantile([a, a[::-1]], specs, .05)
    assert result['failure_probability'] <= .05
    assert result['next_failure_probability'] > .05
    assert result['failure_probability'] == .04
    assert result['floors'] == [.02, .02]


def test_independent_check_uses_frozen_floors():
    train = np.arange(100) / 100
    spec = floors.prepare_floor(train, 100)
    selected = floors.calibrate_quantile([train], [spec], .05)
    check = np.zeros(100)
    assert floors.joint_failure([check], selected['floors']) == 1
    assert selected['failure_probability'] == .05


def test_vendor_quantile_uses_selected_replicates_lattice():
    spec = floors.prepare_floor(np.array([.5, .75, 1.]), counts=(np.array([2, 2, 1]), np.array([3, 2, 1])))
    assert floors.floor_at_quantile(spec, .5) == .75


def test_joint_quantile_all_perfect():
    a = np.ones(20)
    selected = floors.calibrate_quantile([a], [floors.prepare_floor(a, 10)], .05)
    assert selected['q'] == 1 and selected['failure_probability'] == 0
    assert selected['next_failure_probability'] is None
