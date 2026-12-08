"""Reference cache integrity is independent of torch and the compiled helper."""
import hashlib
import json

import pytest

from corpus import sha256
from reference_fp32 import read_raw, write_raw


def fixture(cache):
    row = dict(id="tiny/en/0", dataset="tiny", language="en", text="Ada", gold=[])
    corpus_hash = hashlib.sha256((json.dumps(row, ensure_ascii=False, sort_keys=True) + "\n").encode()).hexdigest()
    row["predicted"] = [dict(type="NAME", start=0, end=3, confidence=.99)]
    path = cache / "runs" / "reference" / "predictions.jsonl.gz"
    path.parent.mkdir(parents=True)
    write_raw(path, [row])
    result = dict(protocol=dict(corpus_sha256=corpus_hash), raw_predictions=dict(sha256=sha256(path)))
    return path, row, result


def test_raw_reference_is_deterministic_and_found_by_hash(tmp_path):
    path, row, result = fixture(tmp_path)
    assert read_raw(result, tmp_path) == [row]
    another = tmp_path / "different-filename.jsonl.gz"
    write_raw(another, [row])
    assert another.read_bytes() == path.read_bytes()


def test_changed_prediction_bytes_cannot_reuse_agreement(tmp_path):
    path, row, result = fixture(tmp_path)
    row["predicted"] = []
    write_raw(path, [row])
    with pytest.raises(ValueError, match="Raw predictions.*missing"):
        read_raw(result, tmp_path)


def test_valid_prediction_hash_does_not_hide_changed_corpus(tmp_path):
    path, row, result = fixture(tmp_path)
    row["text"] = "Eve"
    write_raw(path, [row])
    result["raw_predictions"]["sha256"] = sha256(path)
    with pytest.raises(ValueError, match="Corpus hash mismatch"):
        read_raw(result, tmp_path)
