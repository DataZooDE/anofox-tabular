"""Pinned, locally reviewed HF fp32 oracle and an exportable padded graph."""
import argparse
import hashlib
import importlib
import json
import sys
from pathlib import Path
import torch
from transformers import AutoTokenizer

HERE = Path(__file__).resolve().parent
PINS = json.loads((HERE / 'source.json').read_text())


def sha(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def write(path, value):
    Path(path).parent.mkdir(parents=True, exist_ok=True)
    Path(path).write_text(json.dumps(value, sort_keys=True, indent=2, ensure_ascii=False, allow_nan=False) + '\n')


def verify(source):
    for name, digest in PINS['files'].items():
        if sha(source / name) != digest:
            raise ValueError('source checksum mismatch: ' + name)
    for name, digest in PINS['code']['files'].items():
        if sha(source / 'gte_code' / name) != digest:
            raise ValueError('reviewed code checksum mismatch: ' + name)


def load(source):
    source = source.resolve()
    verify(source)
    # Explicit classes from the reviewed, checksum-verified local package. Never
    # resolve config.auto_map or use trust_remote_code, including at a moving ref.
    import types
    package = types.ModuleType('anofox_pinned_gte')
    package.__path__ = [str(source / 'gte_code')]
    sys.modules[package.__name__] = package
    config_class = importlib.import_module(package.__name__ + '.configuration').NewConfig
    model_class = importlib.import_module(package.__name__ + '.modeling').NewModel
    config = config_class.from_pretrained(source, local_files_only=True)
    config._attn_implementation = 'eager'
    config.unpad_inputs = False
    config.use_memory_efficient_attention = False
    model = model_class.from_pretrained(source, config=config, local_files_only=True).float().eval()
    tokenizer = AutoTokenizer.from_pretrained(source, local_files_only=True, trust_remote_code=False)
    assert config.hidden_size == 768 and config.vocab_size == 250048
    assert config.rope_scaling == {'factor': 8.0, 'type': 'ntk'}
    return model, tokenizer


class RotationTables(torch.nn.Module):
    def __init__(self, cos, sin):
        super().__init__()
        # Frequencies are taken AFTER upstream NTK initialization. Trimming the
        # cache must not reinitialize RoPE at the shorter export example length.
        self.register_buffer('cos', cos[:512].clone())
        self.register_buffer('sin', sin[:512].clone())

    def forward(self, input_ids):
        length = input_ids.shape[1]
        return (self.cos[:length][None, :, None, :], self.sin[:length][None, :, None, :])


class Graph(torch.nn.Module):
    def __init__(self, model):
        super().__init__()
        self.model = model
        rope = model.embeddings.rotary_emb
        self.rotation = RotationTables(rope.cos_cached, rope.sin_cached)

    def forward(self, input_ids, attention_mask, token_type_ids):
        embeddings = self.model.embeddings
        hidden = embeddings.word_embeddings(input_ids) + embeddings.token_type_embeddings(token_type_ids)
        hidden = embeddings.LayerNorm(hidden)
        bias = (1.0 - attention_mask[:, None, None, :].float()) * torch.finfo(torch.float32).min
        return self.model.encoder(hidden, attention_bias=bias, rope_embeds=self.rotation(input_ids)).last_hidden_state


def golden_inputs():
    texts = ['Send twelve stainless steel screws to London.',
             'Bitte zwölf Edelstahlschrauben nach München liefern.',
             'Müller Mu\u0308ller Straße ẞ İ ı 📦\u00a0ﬁ Ａ\u200b', '', ' \t\n',
             'a\x00b\r\n東京 <s> </s> <unk>']
    # Cover every bucket and adjacent lengths, including the 512-token limit.
    texts += ['steel ' * n for n in (5, 14, 15, 30, 31, 62, 63, 126, 127, 254, 255, 510, 700)]
    return [dict(record_id=f'gte-{i}-{kind}', text=text, kind=kind)
            for i, text in enumerate(texts) for kind in ('query', 'passage')]


def encode(model, tokenizer, records):
    result = []
    with torch.inference_mode():
        for start in range(0, len(records), 16):
            batch = records[start:start + 16]
            feed = tokenizer([r['text'] for r in batch], padding=True, truncation=True, max_length=512, return_tensors='pt')
            pooled = model(**feed).last_hidden_state[:, 0]
            vectors = torch.nn.functional.normalize(pooled, p=2, dim=1)
            for i, record in enumerate(batch):
                result.append(dict(record, ids=feed['input_ids'][i, :int(feed['attention_mask'][i].sum())].tolist(),
                                   pooled=pooled[i].tolist(), normalized=vectors[i].tolist()))
            print('HF', len(result), '/', len(records), flush=True)
    return result


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--validation', type=Path)
    args = parser.parse_args()
    torch.set_num_threads(4)
    torch.set_num_interop_threads(1)
    model, tokenizer = load(args.source)
    truth = None
    records = golden_inputs()
    if args.validation:
        if 'heldout' in str(args.validation).lower():
            raise ValueError('validation only')
        sys.path.insert(0, str(HERE.parent / 'e5'))
        from phase2_reference import inputs
        records, truth = inputs(args.validation)
    write(args.output, dict(model_revision=PINS['revision'], code_revision=PINS['code']['revision'],
                           oracle='HF fp32 padded eager; CLS; L2; no prefix',
                           records=encode(model, tokenizer, records), truth=truth))


if __name__ == '__main__':
    main()
