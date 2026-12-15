"""Synthetic H5 proposal contracts; never load reserved fixtures or models."""
import importlib.util
import sys
from pathlib import Path
import numpy as np
import pytest
HERE = Path(__file__).parents[1]
sys.path.insert(0, str(HERE))
SPEC = importlib.util.spec_from_file_location('floors_h5', HERE / 'floors_h5.py')
h5 = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(h5)


def test_reserved_data_guard_has_no_general_h5_reader(tmp_path):
    with pytest.raises(ValueError, match='reserved'):
        h5.read_json(tmp_path / 'heldout5-scores.json')


def test_ragged_keys_are_resampled_not_padded():
    rows = [dict(key='a', dense=1, numbers=1), dict(key='b', dense=0, numbers=0),
            dict(key='b', dense=0, numbers=0)]
    values = h5.bootstrap_original(rows, 'same_EN', np.random.default_rng(42), 200)
    np.testing.assert_array_equal(values[:, 0], values[:, 1])
    assert abs(values[:, 0].mean() - .5) < .02


def test_vendor_positive_quota_and_cluster_negatives():
    clusters = [([1., 1., 1.], [0.]), ([], [.5])]
    p, n, draws = h5.draw_vendor(clusters, 201, np.random.default_rng(42))
    assert len(p) == 201 and len(n) >= 67 and draws >= 67
    assert h5.base.auc(p, n) == 1


def test_non_degenerate_pooled_alias_reference():
    a = [dict(source='exam', key='x', label=1, score=1., link='visible_link'),
         dict(source='exam', key='x', label=0, score=.5, link=None)]
    b = [dict(source='validation', key='x', label=1, score=.2, link='visible_link'),
         dict(source='validation', key='x', label=0, score=.3, link=None)]
    clusters = h5.alias_clusters(a + b)
    assert len(clusters) == 2
    assert h5.alias_auc(a + b, 'visible_link') < 1


def test_baseline_requires_every_request_not_just_average():
    h5.verify_baseline([0, 1], ['a', 'b'], [{'i': 0, 'match_id': 'a'}, {'i': 1, 'match_id': 'b'}])
    with pytest.raises(ValueError, match='baseline'):
        h5.verify_baseline([1, 0], ['a', 'b'], [{'i': 0, 'match_id': 'a'}, {'i': 1, 'match_id': 'b'}])


def test_design_only_reads_fixed_git_docs_and_name_projection(monkeypatch, tmp_path):
    doc = '## Reserved heldout5 matching gate\n'
    for group in ('original', 'messy_specification'):
        for direction in ('EN -> DE', 'DE -> EN', 'same EN', 'same DE'):
            doc += f'| {group} | {direction} | 120 | 77 |\n'
    doc += '| 400 | 521 | 60 | 201 | 135259 |\n'
    csv = 'legal_name,variant_name,is_match,is_rename,ignored_score\n'
    csv += ''.join(f'legal,{"visible" if i < 32 else "opaque"},true,false,999\n' for i in range(60))
    csv += 'negative,negative,false,false,999\n' * 214
    accessed, classified = [], []
    def git(args, cwd):
        accessed.append(args[-1])
        return (doc if args[-1].endswith('README.md') else csv).encode()
    class Rules:
        def alias_link(self, a, b):
            classified.append((a, b))
            return 'visible_link' if b == 'visible' else 'no_visible_link'
    monkeypatch.setattr(h5.subprocess, 'check_output', git)
    target = h5.design(tmp_path, Rules())
    assert target['visible_link_positive'] == 32
    assert target['no_visible_link_positive'] == 28
    assert target['alias_negative'] == 214 and target['vendor_positive'] == 201
    assert accessed == ['840f39b:test/data/text/README.md', '840f39b:test/data/text/gleif_de_pairs_heldout5.csv']
    assert len(classified) == 60 and all(a == 'legal' for a, _ in classified)


def test_vendor_final_cluster_is_trimmed_only_on_positive_side():
    p, n, draws = h5.draw_vendor([([1., 2., 3.], [.1, .2])], 5, np.random.default_rng(42))
    assert len(p) == 5 and len(n) == 4 and draws == 2


def test_pure_perfect_alias_bootstrap_is_degenerate():
    rng = np.random.default_rng(42)
    for _ in range(10):
        p, n = h5.base.draw_component_pairs([([1.], [0.])], 32, 214, rng)
        assert h5.base.auc(p, n) == 1.
