"""Pinned upstream oracle; never consumes truth spans as model features."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import time
import resource
import torch

os.environ.setdefault("HF_HUB_DISABLE_TELEMETRY", "1")
os.environ.setdefault("TOKENIZERS_PARALLELISM", "false")

LABELS = ['quantity', 'unit', 'product', 'material', 'dimension', 'street', 'postal_code', 'city', 'delivery_date']
REVISION = 'ce747d79a8e362d3dee0b0b26d1201f7f1a8615a'

def write(path, obj):
    Path(path).write_text(json.dumps(obj, ensure_ascii=False, sort_keys=True, separators=(',', ':')) + '\n')

def sha(path):
    with Path(path).open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()

def load(path):
    from download import verify
    verify(Path(path))
    from gliner2 import AutoExtractor
    torch.manual_seed(0)
    torch.set_num_threads(4)
    torch.set_num_interop_threads(1)
    torch.use_deterministic_algorithms(True)
    m = AutoExtractor.from_pretrained(str(path), attention_backend='standard').float().eval()
    c = m.encoder.config
    if not ((c.model_type, c.hidden_size, c.num_hidden_layers, c.num_attention_heads) == ('deberta-v2', 768, 12, 12)
            and c.relative_attention and c.share_att_key and not c.position_biased_input
            and c.position_buckets == 256 and c.type_vocab_size == 0 and c.max_position_embeddings == 512
            and m.max_width == 8 and m.config.token_pooling == 'first' and m.config.counting_layer == 'count_lstm'):
        raise ValueError('Unrecognized GLiNER2 architecture; only the pinned multilingual span model is supported')
    return m

class Graph(torch.nn.Module):
    """Full entity graph. Entities use only count-GRU instance zero upstream."""
    def __init__(self, model):
        super().__init__()
        self.m = model
    def forward(self, input_ids, attention_mask, word_indices, schema_indices, span_indices):
        h = self.m.encoder(input_ids=input_ids, attention_mask=attention_mask).last_hidden_state
        d = h.shape[-1]
        words = torch.gather(h, 1, word_indices.unsqueeze(-1).expand(-1, -1, d))
        schema = torch.gather(h, 1, schema_indices.unsqueeze(-1).expand(-1, -1, d))
        counts = self.m.count_pred(schema[:, 0])
        fields = schema[:, 1:]
        b, q, d = fields.shape
        queries = self.m.count_embed(fields.reshape(-1, d), 1)[0].reshape(b, q, d)
        spans = self.m.span_rep(words, span_indices)
        logits = torch.matmul(spans.reshape(b, -1, d), queries.transpose(1, 2))
        return logits.transpose(1, 2).reshape(b, q, words.shape[1], self.m.max_width), counts

def batch(m, text, labels):
    schema = m.create_schema().entities(labels)
    schemas, metadata = m._build_schema_dicts_and_metadata([schema])
    b = m.processor.collate_fn_inference([(text, schemas[0])], error_policy='raise')
    n = b.text_word_indices.shape[1]
    starts = torch.arange(n)[:, None].expand(-1, m.max_width)
    ends = starts + torch.arange(m.max_width)[None, :]
    indices = torch.stack((starts, ends.clamp(max=n-1)), dim=-1).reshape(1, -1, 2)
    feed = dict(input_ids=b.input_ids, attention_mask=b.attention_mask,
                word_indices=b.text_word_indices,
                schema_indices=torch.tensor([b.schema_special_indices[0][0]], dtype=torch.int64),
                span_indices=indices)
    return b, metadata[0], feed

def windows(m, text, labels, limit=512, overlap=64):
    """Whole words; at least 64 subwords AND seven words overlap.

    Reserve the full tokenizer cost of the upstream synthetic final period. Never truncate.
    """
    words = list(m.processor.word_splitter(text, lower=True))
    if not words:
        return [(0, text)]
    prompt = m.processor._format_input_with_mapping(
        [['(', '[P]', 'entities', '('] + sum((['[E]', x] for x in labels), []) + [')', ')']], [])['input_ids']
    costs = [len(m.processor.tokenizer.tokenize(w[0])) for w in words]
    budget = limit - len(prompt) - len(m.processor.tokenizer.tokenize('.'))
    if budget <= 0:
        raise ValueError('schema leaves no text budget')
    result = []
    start = 0
    while start < len(words):
        end, size = start, 0
        while end < len(words) and size + costs[end] <= budget:
            size += costs[end]
            end += 1
        if end == start:
            raise ValueError('word exceeds token budget')
        a, z = (0 if start == 0 else words[start][1]), (len(text) if end == len(words) else words[end-1][2])
        result.append((len(text[:a].encode()), text[a:z]))
        if end == len(words):
            break
        next_start, retained = end, 0
        while next_start > start and (retained < overlap or end-next_start < 7):
            next_start -= 1
            retained += costs[next_start]
        if next_start == start:
            raise ValueError('schema/word size leaves insufficient window progress')
        start = next_start
    return result

def merge(spans):
    selected = []
    for s in sorted(spans, key=lambda x: (-x['score'], x['start'], x['end'], x['label'])):
        if not any(t['label'] == s['label'] and t['start'] < s['end'] and s['start'] < t['end'] for t in selected):
            selected.append(s)
    return sorted(selected, key=lambda x: (x['start'], x['end'], x['label']))

def decode(m, b, metadata, text, labels, logits, counts):
    if counts[0].argmax().item() == 0:
        return []
    raw = m._extract_entities(labels, logits.sigmoid(), b.text_word_counts[0], b.text_tokens[0], text,
                              b.start_mappings[0], b.end_mappings[0], .5, metadata, True, True)
    return sorted([dict(label=label, start=len(text[:s['start']].encode()), end=len(text[:s['end']].encode()), score=s['confidence'])
                   for item in raw for label, values in item.items() for s in values], key=lambda x: (x['start'], x['end'], x['label']))

def main():
    p = argparse.ArgumentParser()
    p.add_argument('--source', type=Path, required=True)
    p.add_argument('--notes', type=Path, required=True)
    p.add_argument('--output', type=Path, required=True)
    p.add_argument('--split', required=True, help='Exact split name, including a future owner-authorized fresh split')
    p.add_argument('--small', action='store_true')
    p.add_argument('--reuse', type=Path, help='Reuse already verified windows only when original text, labels, source and fixture hashes match')
    args = p.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    m = load(args.source)
    g = Graph(m).eval()
    rows = [json.loads(s) for s in args.notes.read_text().splitlines()]
    rows = [r for r in rows if r['split'] == args.split]
    if not rows:
        raise ValueError('Requested split contains no notes: ' + args.split)
    if args.small:
        # Short validation notes keep raw logits below the 1 MB checked-in budget.
        rows = [r for r in rows if len(r['text'].encode()) < 400][:8]
    reuse = {}
    if args.reuse:
        previous = json.loads(args.reuse.read_text())
        assert previous['source_revision'] == REVISION and previous['fixture_sha256'] == sha(args.notes)
        reuse = {r['record_id']: r for r in previous['records']}
    records, predictions, elapsed = [], [], 0.
    reused = 0
    with torch.inference_mode():
        b, meta, feed = batch(m, 'Send 3 bolts.', LABELS)
        g(**feed)  # warmup, excluded
        for i, row in enumerate(rows):
            start = time.perf_counter()
            spans, wr = [], []
            previous = reuse.get(row['record_id'])
            cached = {(w['byte_offset'], w['text']): w for w in previous['windows']} if previous and previous['text'] == row['text'] and previous['labels'] == LABELS else {}
            for offset, text in windows(m, row['text'], LABELS):
                prior = cached.get((offset, text))
                if prior and len(prior['inputs']['input_ids']['data']) <= 512:
                    wr.append(prior)
                    spans.extend([dict(s, start=s['start']+offset, end=s['end']+offset) for s in prior['decoded']])
                    reused += 1
                    continue
                b, meta, feed = batch(m, text, LABELS)
                assert feed["input_ids"].shape[1] <= 512
                logits, counts = g(**feed)
                # Independently run upstream encoder/head (including masked candidates).
                te, se = m._encode_batch(b)
                original, predicted_counts = m._compute_direct_span_logits_batched(b, te, se)
                assert counts[0].argmax().item() == predicted_counts[0][0]
                if original[0][0] is not None:
                    ref = original[0][0][0]
                    mask = torch.isfinite(ref)
                    assert (ref[mask].sigmoid() - logits[0][mask].sigmoid()).abs().max() <= 1e-4
                decoded = decode(m, b, meta, text, LABELS, logits, counts)
                # Public upstream oracle, separate call/decoder.
                public = m.batch_extract_entities([text], LABELS, threshold=.5, include_spans=True, include_confidence=True)[0]['entities']
                public_keys = {(l, len(text[:s['start']].encode()), len(text[:s['end']].encode())) for l, ss in public.items() for s in ss}
                assert public_keys == {(s['label'], s['start'], s['end']) for s in decoded}
                record = dict(byte_offset=offset, text=text,
                    schema_tokens=b.schema_tokens_list[0][0], words=b.text_tokens[0],
                    word_offsets=[[len(text[:a].encode()), len(text[:z].encode())] for a,z in zip(b.start_mappings[0],b.end_mappings[0])],
                    inputs={k: dict(shape=list(v.shape), data=v.flatten().tolist()) for k,v in feed.items()},
                    logits=logits.flatten().tolist(), counts=counts.flatten().tolist(), decoded=decoded)
                wr.append(record)
                spans.extend([dict(s, start=s['start']+offset, end=s['end']+offset) for s in decoded])
            elapsed += time.perf_counter()-start
            predictions.append(dict(record_id=row['record_id'], spans=merge(spans)))
            records.append(dict(record_id=row['record_id'], text=row['text'], labels=LABELS, windows=wr))
            print(args.split, i+1, len(rows), row['record_id'], len(wr), flush=True)
    write(args.output/'goldens.json', dict(source_revision=REVISION, fixture_sha256=sha(args.notes), split=args.split, records=records))
    write(args.output/'predictions.json', predictions)
    write(args.output/'reference_stats.json', dict(notes=len(rows), seconds=elapsed, peak_rss_kib=resource.getrusage(resource.RUSAGE_SELF).ru_maxrss,
        reused_windows=reused, timing_note='Includes three independent oracle verifications; use benchmark.py for throughput.'))

if __name__ == '__main__':
    main()
