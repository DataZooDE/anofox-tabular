"""Offline sweep checks: edge rule, cluster labels, pooled counts and floors."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
sys.path.insert(0, str(Path(__file__).parents[1]))
import sweep  # noqa: E402
from reference import Counts, components  # noqa: E402


class SweepTests(unittest.TestCase):
    def test_clusters_at_matches_reference_components_and_min_label(self):
        pairs = [('a', 'b', .9), ('b', 'c', .95), ('d', 'e', .7)]
        labels = sweep.clusters_at({'a', 'b', 'c', 'd', 'e', 'f'}, pairs, .8)
        expected = components(['a', 'b', 'c', 'd', 'e', 'f'], [(x, y) for x, y, s in pairs if s >= .8])
        groups = {}
        for row, root in expected.items():
            groups.setdefault(root, set()).add(row)
        self.assertEqual({frozenset(v) for v in groups.values()},
                         {frozenset(r for r in labels if labels[r] == l) for l in set(labels.values())})
        self.assertEqual(labels['a'], 'a')
        self.assertEqual(labels['f'], 'f')
        self.assertEqual(sweep.clusters_at({'a', 'b'}, [('a', 'b', .9)], .91), {'a': 'a', 'b': 'b'})

    def test_sum_counts_materialises_generators(self):
        counts = sweep.sum_counts(c for c in (Counts(1, 2, 3), Counts(4, 5, 6)))
        self.assertEqual((counts.tp, counts.fp, counts.fn), (5, 7, 9))

    def test_passes_requires_defined_ratios_and_language_floors(self):
        def point(p, r, en=None, de=None):
            en, de = en or p, de or p
            return dict(block_k=10, threshold=.9, overall=Counts(*p), by_language={'EN': Counts(*en), 'DE': Counts(*de)})
        self.assertTrue(sweep.passes(point((100, 0, 0), (60, 0, 0), (40, 0, 0))))
        self.assertFalse(sweep.passes(point((100, 6, 0), (60, 0, 0), (40, 0, 0))))  # precision 0.943
        self.assertFalse(sweep.passes(point((100, 0, 18), (60, 0, 0), (40, 0, 18))))  # DE recall 0.69
        self.assertFalse(sweep.passes(point((0, 0, 0), (0, 0, 0), (0, 0, 0))))  # undefined

    def test_choose_prefers_min_recall_then_precision_then_smaller_k_then_higher_t(self):
        def point(k, t, p, r):
            c = Counts(int(r * 100), int(p * 100) - int(r * 100) if p else 0, 100 - int(r * 100))
            return dict(block_k=k, threshold=t, overall=c, by_language={'EN': c, 'DE': c})
        best, n = sweep.choose([point(50, .89, .96, .99), point(10, .93, .98, .97), point(50, .90, .97, .99), point(20, .89, .96, .99)])
        self.assertEqual(n, 4)
        self.assertEqual((best['block_k'], best['threshold']), (20, .89))
        self.assertIsNone(sweep.choose([point(10, .5, .5, .5)]))


if __name__ == '__main__':
    unittest.main()
