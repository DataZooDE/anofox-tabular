"""Pinned sources shared by the exporter and independent numerical checks."""
import hashlib
import json
import os
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CACHE = Path.home() / ".cache/anofox-ner-bench/export_ner"
CACHE.mkdir(parents=True, exist_ok=True)
os.environ.setdefault("HF_HOME", str(Path.home() / ".cache/anofox-ner-bench/huggingface"))
os.environ.setdefault("HF_HUB_DISABLE_TELEMETRY", "1")
os.environ.setdefault("HF_HUB_DISABLE_XET", "1")
os.environ.setdefault("TOKENIZERS_PARALLELISM", "false")
os.environ.setdefault("TMPDIR", str(CACHE))
MODELS = {
    "distilbert-en": ("elastic/distilbert-base-cased-finetuned-conll03-english", "ac68e05b23b29ba32563ab18b633bb1423d859f8", "Apache-2.0"),
    "distilbert-multi": ("Davlan/distilbert-base-multilingual-cased-ner-hrl", "d421f57d5b1d36b375408588669e9340f9b11a89", "AFL-3.0"),
    "bert-multi": ("Davlan/bert-base-multilingual-cased-ner-hrl", "e756de7f7b8f64fea0c3d7c3872f1322fab747b1", "AFL-3.0"),
}
FILES = ["graph.onnx", "model.q8_0.safetensors", "tensor_map.json", "vocab.txt", "config.json", "LICENSE", "README.md"]


def write_json(path, value):
    Path(path).write_text(json.dumps(value, indent=2, sort_keys=True, ensure_ascii=False) + "\n")


def sha256(path):
    with Path(path).open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def load_source(name):
    import torch
    from huggingface_hub import snapshot_download
    from transformers import AutoModelForTokenClassification, AutoTokenizer
    repo, revision, _ = MODELS[name]
    path = Path(snapshot_download(repo, revision=revision, allow_patterns=[
        "config.json", "model.safetensors", "pytorch_model.bin", "tokenizer*", "vocab.txt", "special_tokens_map.json"]))
    torch.manual_seed(0)
    torch.set_num_threads(1)
    torch.set_float32_matmul_precision("highest")
    torch.use_deterministic_algorithms(True)
    model = AutoModelForTokenClassification.from_pretrained(path, local_files_only=True,
        dtype=torch.float32, attn_implementation="eager").cpu().eval()
    tokenizer = AutoTokenizer.from_pretrained(path, local_files_only=True, use_fast=True, fix_mistral_regex=False)
    assert tokenizer.do_lower_case is False
    return model, tokenizer, path
