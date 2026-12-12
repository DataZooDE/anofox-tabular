"""Download only immutable, SHA-256 verified upstream files to local staging."""
import argparse
import json
from pathlib import Path
from urllib.request import urlopen
from e5_common import sha, REVISION, REPO

def verify(directory, model="small"):
    pins = json.loads(Path(__file__).with_name('source-base.json' if model == 'base' else 'source.json').read_text())
    for name, digest in pins['files'].items():
        if sha(directory/name) != digest:
            raise ValueError(f'SHA-256 mismatch: {name}')
    return pins

def main():
    p = argparse.ArgumentParser()
    p.add_argument('directory', type=Path)
    p.add_argument('--model', choices=['small','base'], default='small')
    a = p.parse_args()
    pins = json.loads(Path(__file__).with_name('source-base.json' if a.model == 'base' else 'source.json').read_text())
    for name, digest in pins['files'].items():
        target = a.directory/name
        if target.exists() and sha(target) == digest:
            continue
        target.parent.mkdir(parents=True, exist_ok=True)
        partial = target.with_suffix(target.suffix+'.partial')
        with urlopen(f'https://huggingface.co/{pins['repository']}/resolve/{pins['revision']}/{name}') as src, partial.open('wb') as out:
            while block := src.read(1024*1024):
                out.write(block)
        if sha(partial) != digest:
            raise ValueError(f'SHA-256 mismatch: {name}')
        partial.replace(target)
    verify(a.directory, a.model)

if __name__ == '__main__':
    main()
