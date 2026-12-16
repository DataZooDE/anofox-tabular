"""Pinned stock XLM-R fp32 oracle: model-card CLS pooling and L2, no prompts."""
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


def load(source):
    from transformers import AutoModel
    verify(source)
    config = json.loads((source / 'config.json').read_text())
    assert config['model_type'] == 'xlm-roberta' and 'auto_map' not in config
    model = AutoModel.from_pretrained(source, local_files_only=True, trust_remote_code=False,
                                     attn_implementation='eager', add_pooling_layer=False).float().eval()
    tokenizer = AutoTokenizer.from_pretrained(source, local_files_only=True, trust_remote_code=False)
    assert model.config.hidden_size == 768 and model.config.vocab_size == 250002
    assert model.config.max_position_embeddings == 514 and tokenizer.pad_token_id == 1
    assert model.pooler is None
    return model, tokenizer


class Graph(torch.nn.Module):
    def __init__(self, model):
        super().__init__()
        self.model = model

    def forward(self, input_ids, attention_mask, token_type_ids):
        return self.model(input_ids=input_ids, attention_mask=attention_mask,
                          token_type_ids=token_type_ids).last_hidden_state


def golden_inputs(tokenizer):
    texts = ['Send twelve stainless steel screws to London.',
             'Bitte zwölf Edelstahlschrauben nach München liefern.',
             'Müller Mu\u0308ller Straße ẞ İ ı 📦\u00a0ﬁ Ａ\u200b', '', ' \t\n',
             'a\x00b\r\n東京 <s> </s> <unk>']
    # Cover every bucket and adjacent lengths, including the 512-token limit.
    texts += ['a ' * n for n in (13, 14, 15, 29, 30, 31, 61, 62, 63, 125, 126, 127, 253, 254, 255, 509, 510, 511, 700)]
    assert {15, 16, 17, 31, 32, 33, 63, 64, 65, 127, 128, 129, 255, 256, 257, 511, 512, 513} <= {len(tokenizer(t)['input_ids']) for t in texts}
    return [dict(record_id=f'granite-{i}-{kind}', text=text, kind=kind)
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
    records = golden_inputs(tokenizer)
    if args.validation:
        if 'heldout' in str(args.validation).lower():
            raise ValueError('validation only')
        sys.path.insert(0, str(HERE.parent / 'e5'))
        from phase2_reference import inputs
        records, truth = inputs(args.validation)
    write(args.output, dict(model_revision=PINS['revision'], implementation=PINS['implementation'],
                           oracle='HF fp32 padded eager; CLS; L2; no prefix',
                           records=encode(model, tokenizer, records), truth=truth))


if __name__ == '__main__':
    main()
