import sys
from pathlib import Path
import pytest
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from validation_report import wilson_lower, auc_lower


def test_small_perfect_cohorts_have_wider_bounds():
    assert wilson_lower(10, 10) == pytest.approx(0.7224672)
    assert wilson_lower(10, 10) < wilson_lower(100, 100) < 1
    assert wilson_lower(0, 10) == 0
    assert wilson_lower(0, 0) is None


def test_stratified_auc_bootstrap_is_reproducible_and_keeps_classes():
    assert auc_lower([1, 2], [0, 1]) == auc_lower([1, 2], [0, 1])
    assert auc_lower([1, 2], [0, 1]) <= 0.875
    assert auc_lower([], [1]) is None
