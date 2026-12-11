import json
from pathlib import Path
import sys
import pytest
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from rule_gate import claim_run, sha


def protocol(tmp_path):
    (tmp_path / 'rule.cpp').write_text('frozen implementation')
    p = tmp_path / 'protocol.json'
    p.write_text(json.dumps({'files': {'rule.cpp': sha(tmp_path / 'rule.cpp')}}))
    p.with_suffix('.md').write_text('frozen validation scores')
    return p


def test_heldout_cannot_be_claimed_twice(tmp_path):
    p = protocol(tmp_path)
    claim_run(tmp_path, p, tmp_path)
    with pytest.raises(FileExistsError):
        claim_run(tmp_path, p, tmp_path)


def test_changed_rule_rejected_before_claim(tmp_path):
    p = protocol(tmp_path)
    (tmp_path / 'rule.cpp').write_text('modified after freeze')
    with pytest.raises(ValueError, match='Frozen protocol file changed'):
        claim_run(tmp_path, p, tmp_path)
    assert not (tmp_path / 'heldout-run.json').exists()
