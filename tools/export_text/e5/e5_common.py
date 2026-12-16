"""Pinned constants and deterministic artifact metadata."""
import hashlib
import json
from pathlib import Path
REPO = 'intfloat/multilingual-e5-small'
REVISION = '614241f622f53c4eeff9890bdc4f31cfecc418b3'
ROOT = Path(__file__).resolve().parents[3]

def sha(path):
    with Path(path).open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()

def write(path, data):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data, sort_keys=True, ensure_ascii=False, indent=2, allow_nan=False)+'\n')
