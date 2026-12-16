"""Offline tests: uv run --no-project tools/test_benchmark_text_catalogue_scale.py."""
import unittest
from pathlib import Path
from unittest.mock import patch
import benchmark_text_catalogue_scale as benchmark

class ScaleTests(unittest.TestCase):
    def test_workspace_counters_enforce_spill_cost_and_budget(self):
        log = 'catalogue_metrics path=spill budget_bytes=1000000 block_count=3 request_batches=2 block_loads=6 request_decodes=9 peak_block_bytes=200000 peak_reserved_bytes=800000'
        self.assertEqual(benchmark.catalogue_metrics(log, 9)['block_loads'], 6)
        for invalid in (log.replace('block_loads=6','block_loads=48'),
                        log.replace('request_decodes=9','request_decodes=27'),
                        log.replace('peak_reserved_bytes=800000','peak_reserved_bytes=8000000'), ''):
            with self.assertRaises(ValueError):
                benchmark.catalogue_metrics(invalid, 9)

    def test_phase_union(self):
        log = 'catalogue_phase scoring 0 1000000000\ncatalogue_phase scoring 500000000 2000000000\ncatalogue_phase scoring 3000000000 4000000000'
        self.assertEqual(benchmark.phase_times(log)['scoring'],3)

    def test_unique_variants_preserve_development_wording(self):
        data = '{"truth":{"materials":[{"description":"Pumpe DN32 PN16 Grauguss","dev_split":"dev-confirm"}],"catalogue":[{"material_no":"1","canonical_en":"steel flange DN32","canonical_de":"Stahlflansch DN32"}]}}'
        with patch.object(Path,'read_text',return_value=data):
            for request in (False,True):
                texts=benchmark.development_texts(Path('dev-confirm.json'),10000,request)
                self.assertEqual(len(set(texts)),10000)
                self.assertTrue(all('DN32' in text for text in texts))
                self.assertIn('Länge 100.00 mm',texts[0])

    def test_refuse_exam_sources_before_read(self):
        with patch.object(Path,'read_text',side_effect=AssertionError('must not read')):
            with self.assertRaises(ValueError):
                benchmark.development_texts(Path('heldout5/dev-confirm.json'),1)
            with self.assertRaises(ValueError):
                benchmark.development_texts(Path('other.json'),1)

    def test_estimates_use_measured_forward_rates_and_are_separate(self):
        measured = dict(descriptions=10000, requests=10000, threads=4,
                        wall_seconds=112, phase_seconds=dict(model_load=2,
                        catalogue_embedding=40, query_embedding=60,
                        embedding=100, scoring=8, output=1))
        estimate = benchmark.estimate_larger_catalogue(measured, 100000)
        self.assertEqual(estimate['kind'], 'estimate')
        self.assertEqual(estimate['phase_seconds']['catalogue_embedding'], 400)
        self.assertEqual(estimate['phase_seconds']['query_embedding'], 60)
        self.assertEqual(estimate['phase_seconds']['embedding'], 460)
        self.assertEqual(estimate['phase_seconds']['scoring'], 80)
        self.assertEqual(estimate['wall_seconds'], 544)
        self.assertNotIn('peak_rss_bytes', estimate)
        self.assertEqual(measured['phase_seconds']['embedding'], 100)

if __name__=='__main__': unittest.main()
