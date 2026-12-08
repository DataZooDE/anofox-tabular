"""Protect the A/B protocol against ordering and aggregation mistakes."""
import json
from pathlib import Path

import pytest

import interleaved


def test_alternates_fresh_workers_and_uses_medians(tmp_path, monkeypatch):
    before, after = tmp_path / 'old.extension', tmp_path / 'new.extension'
    before.write_bytes(b'old')
    after.write_bytes(b'new')
    corpus = tmp_path / 'corpus.jsonl'
    corpus.write_text('{}\n')
    monkeypatch.setattr(interleaved, 'prepare', lambda model: (corpus, [], [], 'corpus-hash'))
    monkeypatch.setattr(interleaved, 'machine', lambda: {'logical_cores': 32})
    visits = []
    rates = {'before': iter([10, 1000, 20]), 'after': iter([30, 40, 35])}

    def run(command, *, env, **kwargs):
        target = Path(command[command.index('--out') + 1])
        name = target.stem.split('-')[0]
        visits.append(name)
        assert env['ANOFOX_EXT_PATH'] == str(before if name == 'before' else after)
        assert env['ANOFOX_NER_PROFILE'] == '0'
        assert command[command.index('--threads') + 1] == '32'
        target.write_text(json.dumps({'texts_per_second': next(rates[name])}))

    monkeypatch.setattr(interleaved.subprocess, 'run', run)
    result = interleaved.compare('distilbert-en', before, after, tmp_path / 'run')
    assert visits == ['before', 'after', 'after', 'before', 'before', 'after']
    assert result['median_texts_per_second'] == {'before': 20, 'after': 35}
    assert result['after_over_before'] == 1.75
    assert result['passes']


def test_requires_three_repeats(tmp_path):
    with pytest.raises(ValueError, match='at least three'):
        interleaved.compare('distilbert-en', tmp_path / 'old', tmp_path / 'new', tmp_path, repeats=2)
