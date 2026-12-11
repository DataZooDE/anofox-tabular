"""Guard tests use synthetic temporary files only; no model or real split is run."""
import json
from pathlib import Path
import sys
import pytest
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from rule2_gate import claim_run, validate_inputs, validate_split, sha


def protocol(tmp_path):
    (tmp_path / 'rule.cpp').write_text('frozen implementation')
    p = tmp_path / 'rule2-protocol.json'
    p.write_text(json.dumps({'rule_sha256': 'toy', 'files': {'rule.cpp': sha(tmp_path / 'rule.cpp')}}))
    p.with_suffix('.md').write_text('validation only')
    return p


@pytest.mark.parametrize('name', ['heldout', 'validation', '../escape', '', 'new-split'])
def test_reject_legacy_or_invalid_split(name):
    with pytest.raises(ValueError):
        validate_split(name)


def test_once_only_even_with_different_output_directory(tmp_path):
    p = protocol(tmp_path)
    one, two = tmp_path / 'one', tmp_path / 'two'
    one.mkdir(); two.mkdir()
    ledger, data = claim_run(tmp_path, p, one, 'toy_split')
    assert ledger.name == 'rule2-toy_split-run.json'
    assert data['split'] == 'toy_split'
    with pytest.raises(FileExistsError):
        claim_run(tmp_path, p, two, 'toy_split')


def test_changed_rule_rejected_before_claim(tmp_path):
    p = protocol(tmp_path)
    (tmp_path / 'rule.cpp').write_text('changed')
    with pytest.raises(ValueError, match='Frozen rule2 file changed'):
        claim_run(tmp_path, p, tmp_path, 'toy_split')
    assert not (tmp_path / 'rule2-toy_split-run.json').exists()


def test_goldens_must_match_requested_split(tmp_path):
    notes, golden = tmp_path / 'notes.jsonl', tmp_path / 'goldens.json'
    row = dict(split='toy_split', record_id='toy', text='example')
    notes.write_text(json.dumps(row) + '\n')
    data = dict(split='toy_split', fixture_sha256=sha(notes), records=[row])
    golden.write_text(json.dumps(data))
    validate_inputs(notes, golden, 'toy_split')
    data['records'][0]['record_id'] = 'wrong'
    golden.write_text(json.dumps(data))
    with pytest.raises(ValueError, match='exactly the requested split IDs'):
        validate_inputs(notes, golden, 'toy_split')
