"""Download immutable model/code files, checking reviewed SHA-256 pins."""
import argparse
from pathlib import Path
from urllib.request import urlopen
from gte_reference import PINS, sha, verify


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('directory', type=Path)
    args = parser.parse_args()
    for repo, revision, files, root in (
        (PINS['repository'], PINS['revision'], PINS['files'], args.directory),
        (PINS['code']['repo'], PINS['code']['revision'], PINS['code']['files'], args.directory / 'gte_code'),
    ):
        for name, digest in files.items():
            path = root / name
            if path.exists() and sha(path) == digest:
                continue
            path.parent.mkdir(parents=True, exist_ok=True)
            partial = path.with_suffix(path.suffix + '.partial')
            with urlopen(f'https://huggingface.co/{repo}/resolve/{revision}/{name}', timeout=120) as source, partial.open('wb') as out:
                while block := source.read(1024 * 1024):
                    out.write(block)
            if sha(partial) != digest:
                raise ValueError('checksum mismatch: ' + name)
            partial.replace(path)
    verify(args.directory)


if __name__ == '__main__':
    main()
