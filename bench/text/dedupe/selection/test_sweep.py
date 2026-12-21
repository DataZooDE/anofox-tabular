"""Offline sweep checks: edge rule, cluster labels, pooled counts and Selection v2."""
import sys
import unittest
from fractions import Fraction
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
sys.path.insert(0, str(Path(__file__).parents[1]))
import sweep  # noqa: E402
from reference import Counts, components  # noqa: E402


def _counts(p, r):
    """Exact non-negative Counts(tp, fp, fn) matching rational precision p and recall r."""
    fp_frac = Fraction(str(p))
    fn_frac = Fraction(str(r))
    tp = fp_frac.numerator * fn_frac.numerator
    fp = (fp_frac.denominator - fp_frac.numerator) * fn_frac.numerator
    fn = fp_frac.numerator * (fn_frac.denominator - fn_frac.numerator)
    return Counts(tp, fp, fn)


def _point(k, t, default_pr=(0.98, 0.96), overrides=None):
    """Build a grid point matching sweep.grid_points() with consistent aggregates."""
    overrides = overrides or {}
    per_unit = {}
    for unit in sweep.CORE:
        val = overrides.get(unit, default_pr)
        c = val if isinstance(val, Counts) else _counts(*val)
        per_unit[unit] = {'counts': c, 'ref': []}
    overall = sweep.sum_counts(per_unit[u]['counts'] for u in sweep.CORE)
    by_language = {
        lang: sweep.sum_counts(per_unit[u]['counts'] for u in sweep.CORE if u[1] == lang)
        for lang in ('EN', 'DE')
    }
    return dict(block_k=k, threshold=t, overall=overall, by_language=by_language, per_unit=per_unit)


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

    def test_passes_requires_defined_ratios_language_and_per_cohort_floors(self):
        self.assertTrue(sweep.passes(_point(10, .9, (0.95, 0.85))))
        self.assertFalse(sweep.passes(_point(10, .9, (0.949, 0.90))))
        self.assertFalse(sweep.passes(_point(10, .9, (0.96, 0.849))))

        # Undefined overall ratios fail.
        self.assertFalse(sweep.passes(_point(10, .9, Counts(0, 0, 0))))

        # Language aggregate failure (DE fails while EN passes).
        de_fail_p = {('customers', 'DE'): (0.90, 0.95), ('vendors', 'DE'): (0.90, 0.95), ('materials', 'DE'): (0.90, 0.95)}
        self.assertFalse(sweep.passes(_point(10, .9, (0.99, 0.99), overrides=de_fail_p)))

        # Selection v2 per_unit hard guard: overall, EN, and DE all pass, yet one core cohort fails.
        p_single_cohort_p_fail = _point(20, .93, (0.99, 0.98), overrides={('materials', 'DE'): (0.94, 0.98)})
        self.assertGreaterEqual(p_single_cohort_p_fail['overall'].precision, 0.95)
        self.assertGreaterEqual(p_single_cohort_p_fail['by_language']['DE'].precision, 0.95)
        self.assertFalse(sweep.passes(p_single_cohort_p_fail))

        p_single_cohort_r_fail = _point(20, .93, (0.99, 0.98), overrides={('materials', 'EN'): (0.99, 0.84)})
        self.assertGreaterEqual(p_single_cohort_r_fail['overall'].recall, 0.85)
        self.assertGreaterEqual(p_single_cohort_r_fail['by_language']['EN'].recall, 0.85)
        self.assertFalse(sweep.passes(p_single_cohort_r_fail))

        p_single_cohort_undef = _point(20, .93, (0.99, 0.98), overrides={('vendors', 'DE'): Counts(0, 0, 0)})
        self.assertFalse(sweep.passes(p_single_cohort_undef))

    def test_choose_uses_normalized_worst_floor_margin(self):
        # Point A has higher recall (0.99 vs 0.94), but much worse precision margin (0.10 vs 0.60).
        p_high_r_thin_p = _point(50, .89, (0.955, 0.99))
        p_balanced = _point(10, .93, (0.98, 0.94))
        # Failing cohort point must be excluded from passing count and choice.
        p_cohort_fail = _point(10, .88, (0.99, 0.99), overrides={('materials', 'DE'): (0.94, 0.99)})

        best, n = sweep.choose([p_high_r_thin_p, p_balanced, p_cohort_fail])
        self.assertEqual(n, 2)
        self.assertEqual((best['block_k'], best['threshold']), (10, .93))

        # Normalized margin ((P-0.95)/0.05 vs (R-0.85)/0.15) vs unnormalized min(P-0.95, R-0.85):
        # C: norm = min(0.02/0.05, 0.06/0.15) = min(0.40, 0.40) = 0.40; unnorm = 0.02
        # D: norm = min(0.025/0.05, 0.04/0.15) = min(0.50, 0.2667) = 0.2667; unnorm = 0.025
        p_c = _point(20, .90, (0.97, 0.91))
        p_d = _point(20, .91, (0.975, 0.89))
        best_norm, n_norm = sweep.choose([p_d, p_c])
        self.assertEqual(n_norm, 2)
        self.assertEqual((best_norm['block_k'], best_norm['threshold']), (20, .90))

        # Bottleneck comes from the worst single core cohort, not overall/EN/DE aggregates:
        # E has higher overall P/R (5 cohorts at 0.99/0.98), but materials_DE at 0.955 -> margin 0.10.
        # F has all cohorts at 0.97/0.94 -> margin 0.40 > 0.10.
        p_e = _point(20, .92, (0.99, 0.98), overrides={('materials', 'DE'): (0.955, 0.98)})
        p_f = _point(20, .93, (0.97, 0.94))
        best_bot, _ = sweep.choose([p_e, p_f])
        self.assertEqual((best_bot['block_k'], best_bot['threshold']), (20, .93))

        self.assertIsNone(sweep.choose([_point(10, .5, (0.5, 0.5)), p_cohort_fail]))

    def test_choose_margin_band_tie_breakers(self):
        # Within 0.001 margin band of max_margin (0.4000 vs 0.3996, diff=0.0004 <= 0.001):
        # smaller block_k (20) beats k=50.
        p_k50 = _point(50, .93, (0.98, 0.98), overrides={('materials', 'DE'): (0.9700, 0.98)})
        p_k20_in_band = _point(20, .93, (0.98, 0.98), overrides={('materials', 'DE'): (0.96998, 0.98)})
        best, _ = sweep.choose([p_k50, p_k20_in_band])
        self.assertEqual((best['block_k'], best['threshold']), (20, .93))

        # Outside 0.001 margin band (0.4000 vs 0.3980, diff=0.0020 > 0.001):
        # higher margin (k=50) wins.
        p_k20_out_band = _point(20, .93, (0.98, 0.98), overrides={('materials', 'DE'): (0.9699, 0.98)})
        best_out, _ = sweep.choose([p_k50, p_k20_out_band])
        self.assertEqual((best_out['block_k'], best_out['threshold']), (50, .93))

        # Within 0.001 band (max_margin = 0.4005 at k=50), smallest k=20 wins;
        # between k=20 candidates in the band, higher margin (0.4000 at t=0.93) beats higher t (0.3996 at t=0.94).
        p_k50_top = _point(50, .95, (0.98, 0.98), overrides={('materials', 'DE'): (0.970025, 0.98)})
        p_k20_higher_m = _point(20, .93, (0.98, 0.98), overrides={('materials', 'DE'): (0.9700, 0.98)})
        p_k20_higher_t = _point(20, .94, (0.98, 0.98), overrides={('materials', 'DE'): (0.96998, 0.98)})
        best_m, _ = sweep.choose([p_k50_top, p_k20_higher_t, p_k20_higher_m])
        self.assertEqual((best_m['block_k'], best_m['threshold']), (20, .93))

        # Same block_k and same margin -> higher threshold wins.
        p_t92 = _point(20, .92, (0.97, 0.98))
        p_t94 = _point(20, .94, (0.97, 0.98))
        best_t, _ = sweep.choose([p_t92, p_t94])
        self.assertEqual((best_t['block_k'], best_t['threshold']), (20, .94))


if __name__ == '__main__':
    unittest.main()
