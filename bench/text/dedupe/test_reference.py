"""Independent, small-population checks for final component pair metrics."""
import itertools
import unittest

from reference import Row, pair_counts, components


def enumerated(rows):
    tp = fp = fn = 0
    for a, b in itertools.combinations(rows, 2):
        if a.execution != b.execution:
            continue
        truth, predicted = a.entity == b.entity, a.cluster == b.cluster
        tp += truth and predicted
        fp += predicted and not truth
        fn += truth and not predicted
    return tp, fp, fn


class ReferenceTests(unittest.TestCase):
    def test_false_merge(self):
        rows = [Row('a', 'x', 'one'), Row('b', 'x', 'one'), Row('c', 'y', 'one')]
        result = pair_counts(rows)
        self.assertEqual((result.tp, result.fp, result.fn), (1, 2, 0))
        self.assertEqual(result.precision, 1 / 3)
        self.assertEqual(result.recall, 1)

    def test_split(self):
        result = pair_counts([Row('a', 'x', 'one'), Row('b', 'x', 'two'), Row('c', 'x', 'two')])
        self.assertEqual((result.tp, result.fp, result.fn), (1, 0, 2))
        self.assertEqual(result.precision, 1)
        self.assertEqual(result.recall, 1 / 3)

    def test_singletons_are_undefined(self):
        result = pair_counts([Row('a', 'x', 'a'), Row('b', 'y', 'b')])
        self.assertIsNone(result.precision)
        self.assertIsNone(result.recall)
        self.assertIsNone(pair_counts([]).precision)

    def test_language_projection_keeps_parent_components(self):
        rows = [Row('a', 'x', 'one', language='EN'), Row('b', 'y', 'one', language='DE'),
                Row('c', 'z', 'one', language='EN')]
        result = pair_counts(rows, language='EN')
        self.assertEqual((result.tp, result.fp, result.fn), (0, 1, 0))
        self.assertEqual(pair_counts(rows, language='DE').fp, 0)
        self.assertEqual(pair_counts(rows, mixed=True).fp, 2)

    def test_executions_never_cross(self):
        rows = [Row('a', 'x', 'one', execution='first'), Row('a', 'x', 'one', execution='second')]
        self.assertEqual(pair_counts(rows).tp, 0)

    def test_bridge_requires_prefilter(self):
        edges = [('a', 'x'), ('x', 'b')]
        core = components(['a', 'b'], edges)
        joint = components(['a', 'b', 'x'], edges)
        self.assertNotEqual(core['a'], core['b'])
        self.assertEqual(joint['a'], joint['b'])
        self.assertEqual(pair_counts([Row(k, k, core[k]) for k in ('a', 'b')]).fp, 0)
        self.assertEqual(pair_counts([Row(k, k, joint[k]) for k in ('a', 'b')]).fp, 1)

    def test_contingencies_against_exhaustive_enumeration(self):
        for truth in itertools.product(range(3), repeat=4):
            for prediction in itertools.product(range(3), repeat=4):
                rows = [Row(str(i), t, p) for i, (t, p) in enumerate(zip(truth, prediction))]
                result = pair_counts(rows)
                self.assertEqual((result.tp, result.fp, result.fn), enumerated(rows))

    def test_duplicate_row_rejected(self):
        with self.assertRaisesRegex(ValueError, 'duplicate'):
            pair_counts([Row('a', 'x', 'one'), Row('a', 'x', 'one')])


if __name__ == '__main__':
    unittest.main()
