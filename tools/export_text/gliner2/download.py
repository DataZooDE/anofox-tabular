"""Download only immutable, SHA-256 verified upstream files to local staging."""
import argparse
import json
from pathlib import Path
from urllib.request import urlopen
from reference import sha, REVISION

def verify(directory):
    pins = json.loads(Path(__file__).with_name('source.json').read_text())
    for name, digest in pins['files'].items():
        if sha(directory/name) != digest:
            raise ValueError(f'SHA-256 mismatch: {name}')
    return pins

def main():
    p = argparse.ArgumentParser()
    p.add_argument('directory', type=Path)
    a = p.parse_args()
    pins = json.loads(Path(__file__).with_name('source.json').read_text())
    for name, digest in pins['files'].items():
        target = a.directory/name
        if target.exists() and sha(target) == digest:
            continue
        target.parent.mkdir(parents=True, exist_ok=True)
        partial = target.with_suffix(target.suffix+'.partial')
        with urlopen(f'https://huggingface.co/fastino/gliner2-multi-v1/resolve/{REVISION}/{name}') as src, partial.open('wb') as out:
            while block := src.read(1024*1024):
                out.write(block)
        if sha(partial) != digest:
            raise ValueError(f'SHA-256 mismatch: {name}')
        partial.replace(target)
    verify(a.directory)

if __name__ == '__main__':
    main()
