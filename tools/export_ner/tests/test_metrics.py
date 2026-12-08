"""Verify the agreement metrics independently of real-model predictions."""
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import numpy as np
import pytest
from check import entities, agreement


def test_orphan_i_and_entity_boundaries():
    assert entities(["O", "I-PER", "I-PER", "B-PER", "O"],
                    [[0,0], [0,4], [5,10], [11,14], [0,0]], [1,0,0,0,1]) == {
                        ("PER", 0,10), ("PER",11,14)}


def test_special_tokens_do_not_inflate_agreement():
    reference = np.array([[[1.,0.], [0.,1.], [1.,0.]]], np.float32)
    candidate = np.array([[[1.,0.], [1.,0.], [1.,0.]]], np.float32)
    rows = [dict(id="test", offsets=[[0,0], [0,4], [0,0]], special_tokens_mask=[1,0,1])]
    result = agreement([reference], [candidate], rows, {0:"O",1:"B-PER"})
    assert result["label_agreement"] == 0
    assert result["all_token_agreement"] == pytest.approx(2/3)
    assert result["entity_f1"] == 0
    assert result["reference_entities"] == 1
    assert result["candidate_entities"] == 0
    candidate[0,0,0] = np.nan
    with pytest.raises(ValueError, match="Invalid logits"):
        agreement([reference], [candidate], rows, {0:"O",1:"B-PER"})
