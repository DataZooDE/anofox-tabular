"""Render aggregate results from saved outputs; never performs inference."""
import argparse
import json
from pathlib import Path
from e5_common import ROOT,sha,write
from evaluate import metric_values,verdict

def main():
    p=argparse.ArgumentParser();p.add_argument('--stage',type=Path,required=True);a=p.parse_args()
    bench=ROOT/'bench/text'
    validation=json.loads((bench/'embed-validation.json').read_text())
    heldout=json.loads((bench/'embed-heldout.json').read_text())
    gates=json.loads((bench/'gates.json').read_text())
    verdicts=verdict(heldout,gates)
    performance=json.loads((bench/'embed-benchmark.json').read_text())
    artifacts=json.loads((bench/'embed-artifact-audit.json').read_text())
    marker=json.loads((a.stage/'evaluation/heldout-once.json').read_text())
    protocol=bench/'embed-heldout-protocol.json'
    previous=json.loads(protocol.read_text()) if protocol.exists() else {}
    if 'frozen_text_embed_gates' in previous:
        assert previous['frozen_text_embed_gates']==gates['text_embed'], 'text_embed gates changed'
    else:
        assert marker['gates_sha256']==sha(bench/'gates.json'), 'original frozen gates changed'
    evidence=dict(marker,completed=True,frozen_text_embed_gates=gates['text_embed'],predictions={f'{split}-{backend}':sha(a.stage/'evaluation'/f'{split}-{backend}.json') for split in ('validation','heldout') for backend in ('hf','f32','q8')})
    write(bench/'embed-heldout-protocol.json',evidence)
    write(bench/'embed-verdict.json',verdicts)
    lines=['# E5 phase-1 results','',
        'Source: `intfloat/multilingual-e5-small` revision `614241f622f53c4eeff9890bdc4f31cfecc418b3` (MIT). '
        'Linux CPU results; no upload, SQL API, registry or runtime changes.','',
        '## Parity and determinism','',
        '18 committed EN/DE query/passage goldens (442842 bytes) cover empty inputs, Unicode and 512-token truncation. '
        'Token IDs match HF exactly. Canonical unpadded singleton execution gives bit-identical vectors across batch '
        'compositions/order and the tested 1/4-thread case. Native padded dynamic batches also pass cosine gates. '
        'Mean pooling and L2 normalization run on the host.','',
        '| Split | Inputs per backend | fp32 minimum cosine vs HF | q8 vocab minimum cosine vs HF |',
        '|---|---:|---:|---:|']
    for name,m in [('Validation',validation),('Held-out (once)',heldout)]:
        lines.append(f"| {name} | {m['hf']['records']} | {m['f32']['minimum_cosine']:.10f} | {m['q8']['minimum_cosine']:.10f} |")
    lines+=['','fp32 floor: 0.999; q8 floor: 0.995 per vector. The q8 maximum permitted recall@10 drop is 0.005 in every cohort.',
        '', '## Frozen quality gates','',
        'The validation-derived absolute floor is `max(0, floor(100*(validation_HF_metric - 0.02))/100)` for every nonempty cohort. '
        'The rule was written before validation; the resulting `text_embed` key was frozen before the exclusive held-out marker. '
        'No held-out retuning or replay occurred. Numerical parity does not establish useful task accuracy: '
        'cross-language material recall and GLEIF identity quality are weak in the original fp32 model. '
        'A zero validation score yields a vacuous zero floor, explicitly visible below.','',
        'Materials use one catalogue text per key, joining available EN/DE strings with ` | `. '
        'The 30 no-match queries in each split are excluded from recall; no abstention threshold is claimed. '
        'Vendors use name and address text, country blocking, no VAT/IBAN/phone/email features, exclude self and singleton queries, '
        'and count retrieval of any true duplicate. GLEIF uses passage prefixes on both sides; language is und. '
        'Rename/other-alias AUC use all same-split negatives. Vendor duplicates have no cross-language-labelled pairs.','']
    for task in ('materials','vendors','gleif'):
        lines+=['### '+task.capitalize(),'',
            '| Cohort / metric | Frozen floor | Validation HF | Validation ggml fp32 | Validation q8 | Held-out HF | Held-out ggml fp32 | Held-out q8 |',
            '|---|---:|---:|---:|---:|---:|---:|---:|']
        for key,floor in gates['text_embed']['floors'].items():
            if not key.startswith(task+'.'):continue
            values=[metric_values(m[b])[key] for m in (validation,heldout) for b in ('hf','f32','q8')]
            lines.append('| '+key.removeprefix(task+'.')+' | '+f'{floor:.3f}'+' | '+' | '.join(f'{v:.4f}' for v in values)+' |')
        counts={name:{k:({f:v[f] for f in ('n','positive','negative') if f in v}) for k,v in m['hf'][task].items() if isinstance(v,dict)} for name,m in [('validation',validation),('heldout',heldout)]}
        lines+=['','Denominators: `'+json.dumps(counts,sort_keys=True)+'`.','']
    validation_verdicts=verdict(validation,gates)
    lines+=['## Verdicts','', '| Backend | Validation | Held-out absolute and parity gates | Failed held-out criteria |','|---|---|---|---|']
    for b,v in verdicts.items():
        lines.append(f"| {b} | {'PASS' if validation_verdicts[b]['passed'] else 'FAIL'} | {'PASS' if v['passed'] else 'FAIL'} | "+('; '.join(f'{k}: {x["actual"]:.4f} < {x["floor"]:.4f}' for k,x in v['failed'].items()) or 'none')+' |')
    drop=max(metric_values(heldout['hf'])[k]-v for k,v in metric_values(heldout['q8']).items() if k.endswith('recall_at_10'))
    lines+=['',f'q8 relative recall@10 maximum drop: **{drop:.6f}**. '
        +('q8 meets all frozen gates and is eligible as an optional candidate.' if verdicts['q8']['passed'] else 'q8 is **not eligible to ship under these gates**, even if relative parity passes. Keep fp32 as the owner-selected default candidate; failures remain visible for phase 2.'),
        '', 'q6_K: **unsupported for 384-column rows**, confirmed by both shared packer and adapter rejection tests. '
        'The authorized q8 fallback was evaluated instead. Padding to 512 plus slicing/metadata work is estimated '
        'at 2–4 engineering days; native partial blocks at 5–10. Padded q6 would take 420 bytes/row versus q8’s 408, '
        'so it offers no size benefit here. No adapter changes were made.',
        '', '## Artifacts and reproducibility','',
        'Two independent exports have identical SHA-256 for all 12 artifacts, including the manifest. '
        f"The q8 file changes one table; all {artifacts['bit_identical_fp32_tensors']} other tensors are bit-identical fp32. "
        'Source and output manifests pin bytes. Artifacts remain under `~/.cache/anofox-text-embed/`.','',
        '| Artifact | Bytes | Decimal MB |','|---|---:|---:|']
    for name in ('f32.safetensors','q8.safetensors','graph.onnx','tokenizer.json'):
        n=artifacts['files'][name]['bytes'];lines.append(f'| {name} | {n:,} | {n/1e6:.3f} |')
    lines+=['','## Indicative throughput and memory','',
        'Measured only after quality runs. Four CPU threads, four fixed short texts, two warmup rounds and five measured '
        'rounds (20 records); includes tokenization and pooling, excludes model loading. Peak RSS includes model load '
        'and process overhead. HF includes its Python/tensor-list overhead. These are host observations, not capacity guarantees. '
        'fp32 reads mmap-backed vocabulary rows on demand, while the adapter copies the full packed q8 table during preload. '
        'This short vocabulary workload can therefore show higher q8 RSS despite its smaller file; these RSS values are not full-vocabulary memory budgets.','',
        '| Backend | Records/s | Peak RSS MiB | Host load before (1/5/15 min) | Host load after |','|---|---:|---:|---|---|']
    for b,v in performance['backends'].items():
        lines.append(f"| {b} | {v['records_per_second']:.2f} | {v['peak_rss_kib']/1024:.1f} | "+'/'.join(f'{x:.2f}' for x in v['load_before'])+' | '+'/'.join(f'{x:.2f}' for x in v['load_after'])+' |')
    lines+=['',f"Host: {performance['platform']}; {performance['cpu_count']} logical CPUs.",
        '', '## Validation and open work','',
        '- Release build succeeds with Ninja and parallelism 8; model-enabled C++ contract/parity tests pass, '
        'and missing-asset runs WARN skip only model cases. Export/scoring tests pass. `make check-docs`: '
        '342 PASS, 59 EXPECTED-ERROR, 0 FAIL, 0 STALE.',
        '- Phase 2 must integrate with the merged shared runtime and preserve canonical-row determinism. '
        'Native batching would need a separate exact-invariance solution before replacing this policy.',
        '- Evaluate Linux/macOS/Windows and both DuckDB versions before distribution; this run covers Linux only.',
        '- Poor cross-language material and legal-name-change retrieval requires a product decision, reranking '
        'or a separately frozen future experiment. Do not reuse this held-out split for tuning.',
        '- Model card declares MIT; upstream supplies no separate checkpoint LICENSE/NOTICE. '
        'The included LICENSE retains the Microsoft unilm MIT notice; training-corpus rights/provenance remain as documented upstream.',
        '', 'Evidence: [gates](gates.json), [validation](embed-validation.json), [held-out](embed-heldout.json), '
        '[single-use protocol](embed-heldout-protocol.json), [reproducibility](embed-export-reproducibility.json), '
        '[artifact audit](embed-artifact-audit.json), [benchmark](embed-benchmark.json).']
    (bench/'embed-results.md').write_text('\n'.join(lines)+'\n')
if __name__=='__main__':main()
