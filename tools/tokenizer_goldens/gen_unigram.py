# /// script
# requires-python = ">=3.11"
# dependencies = ["tokenizers==0.22.1", "huggingface-hub==0.36.0", "transformers==4.57.3", "sentencepiece==0.2.1", "protobuf==6.33.2"]
# ///
"""Download pinned tokenizers and generate byte-offset parity fixtures (uv run this file)."""

import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import time
import tempfile

os.environ["TOKENIZERS_PARALLELISM"] = "false"
from huggingface_hub import hf_hub_download
from tokenizers import Tokenizer

MODELS = [
    "intfloat/multilingual-e5-small",
    "sentence-transformers/paraphrase-multilingual-MiniLM-L12-v2",
    "cross-encoder/mmarco-mMiniLMv2-L12-H384-v1",
    "microsoft/mdeberta-v3-base",
]
SHORT_EDGES = [
    "",
    " ",
    "  ",
    " hello",
    "hello ",
    "  hello  world  ",
    "\t\nhello\rworld",
    "ß Straße ÄÖÜ äöü",
    "A\u0308 O\u0308 u\u0308 e\u0301",
    "\u0301\u0308abc",
    "😀 👩‍👩‍👧‍👦 🏳️‍🌈",
    "中文 日本語 한국어",
    "ＡＢＣ１２３　㎏ ﬁ ﬃ ① ㍑",
    "\x00a\x01b\x1ec\x7fd\u200be\ufeff",
    "a\r\n\t   b",
    "DN50",
    "6204-2RS",
    "35x52 mm",
    "<s>hello</s><unk><pad><mask>",
    "[CLS]hello[SEP][MASK][UNK][PAD]",
    "hello <mask> world",
    "a\u00adb\u200dc",
    "İ Σ ΟΣ",
    "™\x1eg",
    "\x1e™g",
]


LONG_EDGES = ["x" * 3000, "Straße 東京 DN50 😀 " * 200]
# Keep historical golden order: long inputs follow the 18 basic Unicode cases.
EDGES = SHORT_EDGES[:18] + LONG_EDGES + SHORT_EDGES[18:]


def corpus(root):
    # Balanced sampling avoids allowing a large vendor file to crowd out notes/materials.
    groups = []
    for name in [
        "vendors.csv",
        "materials_messy.csv",
        "materials_catalogue.csv",
        "order_notes.jsonl",
        "febrl1.csv",
        "gleif_de_sample.csv",
    ]:
        path = root / name
        if not path.exists():
            raise FileNotFoundError(f"Required text fixture: {path}")
        if path.suffix == ".jsonl":
            values = [
                json.loads(line)["text"]
                for line in path.read_text(encoding="utf-8").splitlines()
            ]
        else:
            rows = list(csv.DictReader(path.open(encoding="utf-8")))
            cols = [
                k
                for k in rows[0]
                if any(
                    s in k.lower()
                    for s in [
                        "name",
                        "street",
                        "city",
                        "description",
                        "text",
                        "canonical",
                    ]
                )
            ]
            if not cols:
                raise ValueError(f"No text fields in {path}: {list(rows[0])}")
            values = [r[k] for r in rows for k in cols if r[k]]
        groups.append(values)
    result = []
    for i in range(max(map(len, groups))):
        for group in groups:
            if i < len(group):
                result.append(group[i])
                if len(result) == 5000:
                    return result
    raise ValueError(f"Only {len(result)} corpus strings; need 5000")


def encode(tok, a, b):
    enc = tok.encode(a, b)
    maps = []
    for s in [a, b or ""]:
        m = [0]
        for c in s:
            m.append(m[-1] + len(c.encode("utf-8")))
        maps.append(m)
    offsets = [
        (0, 0) if seq is None else (maps[seq][start], maps[seq][end])
        for (start, end), seq in zip(enc.offsets, enc.sequence_ids)
    ]
    return dict(ids=enc.ids, type_ids=enc.type_ids, offsets=offsets)


def synthetic(output):
    from tokenizers import (
        AddedToken,
        Regex,
        models,
        normalizers,
        pre_tokenizers,
        processors,
    )

    vocab = [("<unk>", 0), ("[CLS]", 0), ("[SEP]", 0), ("[PAD]", 0)]
    vocab += [(c, -5.0) for c in "▁abcdefghijklmnopqrstuvwxyz0123456789ßäöüσi̇中😀"]
    vocab += [("ab", -4.0), ("bc", -4.0), ("abc", -9.0), ("▁hello", -1.0)]
    samples = (
        EDGES[:18]
        + EDGES[20:]
        + [
            "abc abcbc zz",
            "A TAG b tag Tag",
            "x<tag>  hello",
            "abc TAGGED TAG!",
            "zz é🦊𐀀 zz",
            "xy",
            "   [MASK]  x",
            "hello<special>world",
            "a  b",
            "a\u2003b",
        ]
    )
    for i, scheme in enumerate(["always", "first", "never", "always"]):
        pieces = vocab + (
            [(f"<0x{v:02X}>", -8.0) for v in range(256)] if i == 3 else []
        )
        tok = Tokenizer(models.Unigram(pieces, unk_id=0, byte_fallback=i == 3))
        tok.normalizer = normalizers.Sequence(
            [
                normalizers.Strip(),
                normalizers.Lowercase(),
                normalizers.Replace("xy", "ab"),
                normalizers.Replace(Regex(" {2,}"), " "),
            ]
        )
        tok.pre_tokenizer = pre_tokenizers.Sequence(
            [
                pre_tokenizers.WhitespaceSplit(),
                pre_tokenizers.Metaspace(prepend_scheme=scheme, split=i != 3),
            ]
        )
        tok.add_tokens(
            [
                AddedToken("TAG", single_word=True, normalized=True),
                AddedToken("<tag>", lstrip=True, rstrip=True, normalized=False),
            ]
        )
        tok.add_special_tokens(
            [
                AddedToken("[MASK]", lstrip=True, rstrip=True, normalized=False),
                AddedToken("<special>", normalized=False),
            ]
        )
        tok.post_processor = processors.TemplateProcessing(
            single="[CLS] $A [SEP]",
            pair="[CLS] $A [SEP] $B:1 [SEP]:1",
            special_tokens=[("[CLS]", 1), ("[SEP]", 2)],
        )
        tok.save(str(output / f"synthetic-{i}.json"))
        with (output / f"synthetic-golden-{i}.jsonl").open("w", encoding="utf-8") as f:
            for limit in [0, 16, 512]:
                tok.no_truncation() if limit == 0 else tok.enable_truncation(
                    limit, strategy="longest_first"
                )
                for j, a in enumerate(samples):
                    for b in [None, samples[(j + 3) % len(samples)]]:
                        f.write(
                            json.dumps(
                                dict(a=a, b=b, max_length=limit, **encode(tok, a, b)),
                                ensure_ascii=False,
                            )
                            + "\n"
                        )


def ensure_asset(repo, record, dest):
    """Publish verified bytes with an atomic rename; never expose partial downloads."""

    def canonicalize(data):
        if record["source"] == "tokenizer.json":
            return data
        # Rust map iteration order is not a reproducible serialized format.
        return json.dumps(
            json.loads(data), ensure_ascii=False, sort_keys=True, separators=(",", ":")
        ).encode("utf-8")

    def verify(data):
        digest = hashlib.sha256(data).hexdigest()
        if digest != record["sha256"]:
            raise ValueError(f"Tokenizer hash mismatch: {repo}: {digest}")

    if dest.exists():
        try:
            verify(dest.read_bytes())
        except ValueError:
            dest.unlink()  # A corrupt cached asset must not be consumed by C++ tests.
            raise
        return

    from huggingface_hub.errors import EntryNotFoundError

    try:
        source = hf_hub_download(repo, "tokenizer.json", revision=record["revision"])
        data = Path(source).read_bytes()
    except EntryNotFoundError:
        if record["source"] == "tokenizer.json":
            raise
        from transformers import AutoTokenizer

        tokenizer = AutoTokenizer.from_pretrained(
            repo, revision=record["revision"], use_fast=True
        )
        data = tokenizer.backend_tokenizer.to_str().encode("utf-8")
    data = canonicalize(data)
    verify(data)
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(
            dir=dest.parent, suffix=".tmp", delete=False
        ) as out:
            temporary = Path(out.name)
            out.write(data)
        temporary.replace(dest)
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--output", type=Path, default=Path("test/data/tokenizer_unigram"))
    p.add_argument(
        "--corpus",
        type=Path,
        help="Text fixture directory (required for golden generation)",
    )
    p.add_argument(
        "--benchmark", action="store_true", help="Generate goldens, then benchmark them"
    )
    p.add_argument("--synthetic-only", action="store_true")
    p.add_argument(
        "--benchmark-only",
        action="store_true",
        help="Benchmark existing assets/corpus without regenerating goldens",
    )
    args = p.parse_args()
    if not args.corpus and not (args.benchmark_only or args.synthetic_only):
        p.error("--corpus is required for golden generation")
    if args.synthetic_only and (args.benchmark or args.benchmark_only):
        p.error("--synthetic-only cannot be combined with benchmark options")
    args.output.mkdir(parents=True, exist_ok=True)
    if not args.benchmark_only:
        synthetic(args.output)
    if args.synthetic_only:
        return
    if args.benchmark_only:
        texts = json.loads((args.output / "corpus.json").read_text(encoding="utf-8"))
    else:
        texts = corpus(args.corpus) + EDGES
        (args.output / "corpus.json").write_text(
            json.dumps(texts, ensure_ascii=False), encoding="utf-8"
        )
    manifest = json.loads(
        Path(__file__).with_name("models.json").read_text(encoding="utf-8")
    )
    for index, repo in enumerate(MODELS):
        revision = manifest[repo]["revision"]
        dest = args.output / f"model-{index}.json"
        ensure_asset(repo, manifest[repo], dest)
        tok = Tokenizer.from_file(str(dest))
        print(repo, revision, manifest[repo]["source"], flush=True)
        if not args.benchmark_only:
            write_goldens(args.output / f"golden-{index}.jsonl", tok, texts)
        if args.benchmark or args.benchmark_only:
            benchmark(tok, texts, index)


def write_goldens(path, tok, texts):
    with path.open("w", encoding="utf-8") as f:
        for limit in [0, 16, 512]:
            tok.no_truncation() if limit == 0 else tok.enable_truncation(
                limit, strategy="longest_first"
            )
            for i, a in enumerate(texts):
                for b in [None, texts[(i + 17) % len(texts)]]:
                    case = dict(a=a, b=b, max_length=limit, **encode(tok, a, b))
                    f.write(
                        json.dumps(case, ensure_ascii=False, separators=(",", ":"))
                        + "\n"
                    )


def benchmark(tok, texts, index):
    tok.no_truncation()
    for s in texts:
        tok.encode(s)
    start = time.perf_counter()
    n = sum(len(tok.encode(s).ids) for _ in range(5) for s in texts)
    seconds = time.perf_counter() - start
    print(
        json.dumps(
            dict(model=index, tokens=n, seconds=seconds, tokens_per_second=n / seconds)
        ),
        flush=True,
    )


if __name__ == "__main__":
    main()
