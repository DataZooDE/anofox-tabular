"""Immutable upstream download, with verification before atomic publication."""
import argparse
import hashlib
import json
from pathlib import Path
from urllib.request import urlopen

PINS = json.loads(Path(__file__).with_name('source.json').read_text())

def sha(path):
    with Path(path).open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()

def verify(directory):
    for name, digest in PINS['files'].items():
        if sha(directory/name) != digest:
            raise ValueError(f'SHA-256 mismatch: {name}')
    return PINS

def main():
    p=argparse.ArgumentParser();p.add_argument('directory',type=Path);a=p.parse_args()
    a.directory.mkdir(parents=True,exist_ok=True)
    for name,digest in PINS['files'].items():
        target=a.directory/name
        if target.exists() and sha(target)==digest: continue
        partial=target.with_suffix(target.suffix+'.partial')
        url=f"https://huggingface.co/{PINS['repository']}/resolve/{PINS['revision']}/{name}"
        with urlopen(url) as src,partial.open('wb') as out:
            while block:=src.read(1024*1024): out.write(block)
        if sha(partial)!=digest: raise ValueError(f'SHA-256 mismatch: {name}')
        partial.replace(target)
    verify(a.directory)

if __name__=='__main__':main()
