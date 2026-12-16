"""uv run --no-project tools/test_text_catalogue_matrix.py"""
import math
import unittest
from check_text_catalogue_matrix import score_bits

class MatrixTests(unittest.TestCase):
    def test_digest_detects_one_bit_or_either_key(self):
        row = dict(request_index=0,match_id='a',match_runner_up_id='b',match_score=1.,match_runner_up_score=.5)
        original = score_bits([row])
        for field in ('match_score','match_runner_up_score'):
            self.assertNotEqual(original, score_bits([dict(row, **{field:math.nextafter(row[field],2.)})]))
        for field in ('match_id','match_runner_up_id'):
            self.assertNotEqual(original, score_bits([dict(row, **{field:'changed'})]))
        self.assertEqual(original, score_bits([dict(row)]))

if __name__ == '__main__':
    unittest.main()
