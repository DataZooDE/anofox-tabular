"""Pinned test corpora and character-offset BIO conversion."""
import hashlib
import json
import urllib.request
from pathlib import Path

CACHE = Path.home() / ".cache/anofox-ner-bench"
LANGUAGES = "ar de en es fr it lv nl pt zh".split()
TYPES = {"PER": "NAME", "ORG": "ORGANIZATION", "LOC": "LOCATION", "MISC": "MISC"}
SOURCES = {
    "wikiann": ("unimelb-nlp/wikiann", "f0a3be6dc5564c0cc4150bb660144800a1f539d4"),
    "conll2003": ("tomaarsen/conll2003", "3a0c0677d3177b6122fceed3239dda7a5de6a514"),
}


def sha256(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def bio_spans(tokens, tags):
    if len(tokens) != len(tags):
        raise ValueError("Token/tag length mismatch")
    spans, active, offset = [], None, 0
    for token, tag in zip(tokens, tags):
        prefix, _, label = tag.partition("-")
        entity_type = TYPES.get(label)  # DATE and other unsupported types are O.
        if active and (not entity_type or prefix == "B" or active["type"] != entity_type):
            spans.append(active)
            active = None
        if entity_type:
            if active is None:
                active = {"type": entity_type, "start": offset, "end": offset + len(token)}
            else:
                active["end"] = offset + len(token)
        offset += len(token) + 1
    if active:
        spans.append(active)
    return spans


def prepare(model, quick=False):
    import pyarrow.parquet as pq

    rows, provenance = [], []
    selections = [("wikiann", lang) for lang in (["en"] if model == "distilbert-en" else LANGUAGES)]
    if model == "distilbert-en":
        selections.append(("conll2003", "en"))
    for dataset, language in selections:
        repo, revision = SOURCES[dataset]
        remote_path = f"{language if dataset == 'wikiann' else 'data'}/test-00000-of-00001.parquet"
        url = f"https://huggingface.co/datasets/{repo}/resolve/{revision}/{remote_path}"
        path = CACHE / "corpora" / revision / remote_path
        path.parent.mkdir(parents=True, exist_ok=True)
        if not path.exists():
            print(f"Downloading {dataset}/{language}", flush=True)
            temporary = path.with_suffix(".partial")
            urllib.request.urlretrieve(url, temporary)
            temporary.replace(path)
        table = pq.read_table(path)
        metadata = json.loads(table.schema.metadata[b"huggingface"])
        labels = metadata["info"]["features"]["ner_tags"]["feature"]["names"]
        count = min(len(table), 20 if quick else 500 if dataset == "wikiann" else len(table))
        provenance.append(dict(dataset=dataset, language=language, url=url, sha256=sha256(path), sentences=count))
        for i, row in enumerate(table.slice(0, count).to_pylist()):
            tokens = row["tokens"]
            rows.append(dict(id=f"{dataset}/{language}/{i}", language=language, dataset=dataset,
                             text=" ".join(tokens), gold=bio_spans(tokens, [labels[t] for t in row["ner_tags"]])))
    serialized = "".join(json.dumps(row, ensure_ascii=False, sort_keys=True) + "\n" for row in rows)
    digest = hashlib.sha256(serialized.encode()).hexdigest()
    path = CACHE / "corpora" / f"{digest}.jsonl"
    # Hash and on-disk corpus bytes must agree on Windows as well as Unix.
    path.write_text(serialized, encoding="utf-8", newline="\n")
    return path, rows, provenance, digest
