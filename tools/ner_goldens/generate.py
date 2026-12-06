#!/usr/bin/env python3
"""Record public OpenVINO entities and independent original-HF fp32 token argmax."""
import argparse
import hashlib
import json
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CACHE = Path.home() / ".cache/anofox-ner-bench"
os.environ["HF_HOME"] = str(CACHE / "huggingface")
os.environ["HF_HUB_DISABLE_TELEMETRY"] = "1"
os.environ["HF_HUB_DISABLE_XET"] = "1"
os.environ["TOKENIZERS_PARALLELISM"] = "false"
sys.path.insert(0, str(ROOT / "bench/ner"))
from runtime import connect, detect, require_loaded, extension_path

MODELS = {
    "distilbert-en": ("elastic/distilbert-base-cased-finetuned-conll03-english", "ac68e05b23b29ba32563ab18b633bb1423d859f8"),
    "distilbert-multi": ("Davlan/distilbert-base-multilingual-cased-ner-hrl", "d421f57d5b1d36b375408588669e9340f9b11a89"),
    "bert-multi": ("Davlan/bert-base-multilingual-cased-ner-hrl", "e756de7f7b8f64fea0c3d7c3872f1322fab747b1"),
}


def sha256(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--model", choices=MODELS, required=True)
    parser.add_argument("--download-only", action="store_true")
    parser.add_argument("--out-dir", type=Path, default=ROOT / "test/data/ner_goldens")
    args = parser.parse_args()
    from huggingface_hub import snapshot_download
    repo, revision = MODELS[args.model]
    snapshot = Path(snapshot_download(repo, revision=revision,
        allow_patterns=["config.json", "model.safetensors", "pytorch_model.bin", "tokenizer*", "vocab.txt", "special_tokens_map.json"]))
    if args.download_only:
        print(snapshot)
        return
    import torch
    import transformers
    from transformers import AutoModelForTokenClassification, AutoTokenizer
    torch.manual_seed(0)
    torch.set_num_threads(1)
    torch.set_float32_matmul_precision("highest")
    torch.use_deterministic_algorithms(True)
    # Transformers 4.57.6 can misidentify a local >100k WordPiece vocabulary
    # without transformers_version metadata as Mistral. Never apply its regex
    # rewrite to BERT; verify fast-tokenizer IDs against the original slow path.
    tokenizer = AutoTokenizer.from_pretrained(snapshot, local_files_only=True, use_fast=True, fix_mistral_regex=False)
    slow_tokenizer = AutoTokenizer.from_pretrained(snapshot, local_files_only=True, use_fast=False)
    assert tokenizer.backend_tokenizer.model.__class__.__name__ == "WordPiece"
    model = AutoModelForTokenClassification.from_pretrained(snapshot, local_files_only=True,
        dtype=torch.float32, attn_implementation="eager").cpu().eval()
    assert all(p.dtype == torch.float32 for p in model.parameters())
    connection = connect(args.model)
    fixtures = json.loads(Path(__file__).with_name("sentences.json").read_text())
    examples = [(lang, text) for lang, texts in fixtures.items()
                for text in (texts if args.model == "distilbert-en" else texts[:3])
                if args.model != "distilbert-en" or lang == "en"]
    records = []
    for i, (language, text) in enumerate(examples):
        encoded = tokenizer(text, return_tensors="pt", return_offsets_mapping=True, return_special_tokens_mask=True)
        offsets = encoded.pop("offset_mapping")[0].tolist()
        special = encoded.pop("special_tokens_mask")[0].tolist()
        with torch.inference_mode():
            logits = model(**encoded).logits
        assert logits.dtype == torch.float32
        labels = [model.config.id2label[label] for label in logits.argmax(-1)[0].tolist()]
        ids = encoded["input_ids"][0].tolist()
        assert ids == slow_tokenizer(text)["input_ids"], f"Fast/slow tokenization mismatch: {text}"
        predictions = detect(connection, text)
        for entity in predictions:
            entity["confidence"] = round(entity["confidence"], 3)
        records.append(dict(id=f"{language}/{i}", language=language, text=text,
            entities=predictions, reference=dict(token_ids=ids, tokens=tokenizer.convert_ids_to_tokens(ids),
                offsets=offsets, special_tokens_mask=special, argmax_labels=labels,
                reported_labels=[label if label == "O" or label[2:] in ("PER", "ORG", "LOC", "MISC") else "O" for label in labels])))
    state = require_loaded(connection)
    args.out_dir.mkdir(parents=True, exist_ok=True)
    output = args.out_dir / f"{args.model}.jsonl"
    output.write_text("".join(json.dumps(row, ensure_ascii=False) + "\n" for row in records))
    metadata = dict(model=args.model, hf_repository=repo, hf_revision=revision, dtype="float32", device="cpu",
        torch_version=torch.__version__, transformers_version=transformers.__version__, sentences=len(records),
        tokenizer_class=tokenizer.__class__.__name__, slow_tokenizer_ids_verified=True,
        entity_offsets="unicode_characters", reference_offsets="unicode_characters; special tokens [0,0]",
        git_sha=subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip(),
        extension_sha256=sha256(extension_path()), output_sha256=sha256(output),
        generator_sha256=sha256(__file__), sentences_sha256=sha256(Path(__file__).with_name("sentences.json")),
        sql_loader_sha256=sha256(ROOT / "bench/ner/runtime.py"),
        source_files={p.name: sha256(p) for p in sorted(snapshot.iterdir()) if p.is_file()},
        onnx_sha256=sha256(state["model_path"]))
    output.with_suffix(".meta.json").write_text(json.dumps(metadata, indent=2) + "\n")
    print(f"Wrote {len(records)} examples to {output}")


if __name__ == "__main__":
    main()
