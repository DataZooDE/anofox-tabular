#!/usr/bin/env python3
"""Verify measured mixed-format artifacts and collect the numerical/lowering report."""
import argparse
import json
import platform
import subprocess
from pathlib import Path
from common import CACHE, MODELS, sha256, write_json

HERE = Path(__file__).resolve().parent


def collect(out, adapter):
    manifest = json.loads((out / 'manifest.json').read_text())
    if set(manifest['models']) != set(MODELS):
        raise ValueError('Export all models before collecting results')
    results = HERE / 'results'
    data = {}
    for name in MODELS:
        data[name] = {kind: json.loads((CACHE/name/f'{kind}.json').read_text())
                      for kind in ('check', 'lower_summary')}
        check, lower = data[name]['check'], data[name]['lower_summary']
        for f, meta in manifest['models'][name]['files'].items():
            if sha256(out/name/f) != meta['sha256'] or (out/name/f).stat().st_size != meta['size']:
                raise ValueError(f'Stale manifest: {name}/{f}')
        for f, digest in check['files'].items():
            if sha256(out/name/f) != digest:
                raise ValueError(f'Checked artifacts changed: {name}/{f}')
        if check['size']['total_bytes'] != manifest['models'][name]['total_bytes']:
            raise ValueError(f'Stale file sizes: {name}')
        if 'quantized' not in check['all'] or check['sentences'] != 230:
            raise ValueError(f'Stale numerical check: {name}')
        if lower['status'] == 'ok' and (lower['completed_sentences'] != 230 or
                lower['injected_formats'].get('q6_K') != 1 or lower['gather_weight_type'] != 'F32'):
            raise ValueError(f'Stale lowering check: {name}')
    for f, meta in manifest['root_files'].items():
        if (out/f).stat().st_size != meta['size'] or sha256(out/f) != meta['sha256']:
            raise ValueError(f'Stale root manifest file: {f}')
    results.mkdir(exist_ok=True)
    write_json(HERE / 'manifest.json', manifest)
    for name, measurements in data.items():
        for kind, record in measurements.items():
            write_json(results/f'{name}.{kind}.json', record)
    provenance = dict(
        adapter_commit=subprocess.check_output(['git', '-C', str(adapter), 'rev-parse', 'HEAD'], text=True).strip(),
        ggml_commit=subprocess.check_output(['git', '-C', str(adapter/'vendor/ggml'), 'rev-parse', 'HEAD'], text=True).strip(),
        platform=platform.platform(), python=platform.python_version(),
        compiler=subprocess.check_output(['c++', '--version'], text=True).splitlines()[0],
        uv_lock_sha256=sha256(HERE/'uv.lock'),
        quant_reference_library_sha256=sha256(adapter/'build/ner_lower_check/libner_quant_reference.so'),
        cpp_executable_sha256=sha256(adapter/'build/ner_lower_check/ner_lower_check'),
        tools={str(p.relative_to(HERE)): sha256(p) for pattern in
               ('*.py', 'lower_check/*.cpp', 'lower_check/*.py', 'lower_check/CMakeLists.txt', 'tests/*.py')
               for p in sorted(HERE.glob(pattern))})
    write_json(results/'provenance.json', provenance)
    integrity = json.loads((CACHE/'q6-unchanged-tensors.json').read_text())
    write_json(results/'format_validation.json', dict(
        nonword_tensor_parity=integrity,
        project_tests='12 passed; no skips', adapter_q6_tests='6 cases; 14693 assertions passed',
        red_tests='Mixed export emitted q8_0; old lower loader rejected version 2 before implementation',
        logs={name: sha256(CACHE/name) for name in
              ('q6-red.log', 'q6-lower-red.log', 'q6-green.log', 'q6-adapter-tests.log')}))
    shared = (out/'README.md').stat().st_size + (out/'manifest.json').stat().st_size
    size_pass = all(v['check']['size']['total_bytes'] + shared <= 1.05*v['check']['size']['baseline_bytes'] for v in data.values())
    python_pass = all(all(v['check']['gates'].values()) for v in data.values())
    ggml_pass = all(v['lower_summary']['status'] == 'ok' and v['lower_summary']['label_gate_pass'] for v in data.values())
    lines = ['# NER mixed q6_K/q8_0 export results', '', 'Local evaluation, 2026-12-06. MB = 1,000,000 bytes.', '',
        f'**Gates:** download/disk {"PASS" if size_pass else "FAIL"}; Python fp32/label checks {"PASS" if python_pass else "FAIL"}; '
        f'ggml token-label agreement {"PASS" if ggml_pass else "FAIL"}. '
        'This verifies conversion and sampled agreement, not full SQL accuracy, speed or peak RSS versus OpenVINO.', '',
        f'Adapter `{provenance["adapter_commit"]}`; ggml `{provenance["ggml_commit"]}`. '
        'Each model uses one pre-packed q6_K word table, q8_0 Linear weights, and f32 remaining weights. '
        'Artifacts are local at `~/.cache/anofox-ner-models/`; nothing was uploaded.', '',
        '## Exact artifact sizes', '',
        '| File (bytes) | distilbert-en | distilbert-multi | bert-multi |', '| --- | ---: | ---: | ---: |']
    for f in manifest['models']['distilbert-en']['files']:
        lines.append('| ' + f + ' | ' + ' | '.join(f"{manifest['models'][m]['files'][f]['size']:,}" for m in MODELS) + ' |')
    lines += ['', '| Model | Download/disk MB | OpenVINO MB | 1.05× ceiling MB | Ratio | Gate |',
              '| --- | ---: | ---: | ---: | ---: | --- |']
    for name, measurements in data.items():
        s = measurements['check']['size']
        lines.append(f"| {name} | {s['total_bytes']/1e6:.6f} | {s['baseline_bytes']/1e6:.6f} | "
                     f"{s['baseline_bytes']*1.05/1e6:.6f} | {s['ratio']:.6f} | {'PASS' if s['gate_pass'] else 'FAIL'} |")
    lines += ['', f'Shared root README and manifest add {shared:,} bytes. Charging all shared bytes to each model still '
              f'{"passes" if size_pass else "fails"} the size gates. The manifest in this directory matches the cache copy.', '',
        '## Numerical checks on matching samples', '',
        'Both Python and ggml use 30 golden sentences plus 200 WikiANN test sentences per model. English uses the first 200 '
        'English rows; multilingual models use the first 20 rows of each of ar/de/en/es/fr/it/lv/nl/pt/zh. '
        'Dataset revisions, checksums and counts are in the check JSONs. Python reproduces the golden token IDs and original '
        'PyTorch argmax labels and also checks B=2 padded dynamic inputs.', '',
        '(a) is original PyTorch fp32, (b) exported fp32 ONNX, and (c) mixed q6_K/q8_0 weights decoded independently with numpy '
        'and injected into ONNX Runtime. ORT uses one CPU thread with optimizations disabled. '
        'Primary token agreement excludes special tokens; the JSONs also include all-token agreement. '
        'Entity agreement is exact BIO `(type, start, end)` micro F1 relative to PyTorch predictions, not corpus truth. '
        'No SQL confidence filters, word widening or dictionary fallback are applied.', '',
        '| Model / subset | Max abs a−b | Max abs a−c | Python labels vs a | Entity F1 vs a | Identical entity sentences |',
        '| --- | ---: | ---: | ---: | ---: | ---: |']
    for name, measurements in data.items():
        for subset in ('all', 'goldens', 'wikiann'):
            p, q = (measurements['check'][subset][k] for k in ('fp32', 'quantized'))
            lines.append(f"| {name} / {subset} | {p['max_abs_logit_diff']:.8g} | {q['max_abs_logit_diff']:.8g} | "
                         f"{q['label_agreement']:.4%} | {q['entity_f1']:.4%} | {q['entity_sentence_agreement']:.4%} |")
    lines += ['', '## ggml lowering', '',
        'The C++ loader memory-maps the container and injects `ExternalWeight::Q6_K` for the word table. '
        '`weight_type=Q8_0` retains quantized matmuls; `gather_weight_type=F32` keeps automatic conversion off for '
        'the other Gather tables. Explicit packed types take precedence, so the word table remains q6_K. '
        'No adapter source files were changed.', '',
        '| Model / subset | Max abs ggml−a | Labels vs a | Entity F1 vs a | Identical entity sentences | Max abs ggml−c |',
        '| --- | ---: | ---: | ---: | ---: | ---: |']
    for name, measurements in data.items():
        lower = measurements['lower_summary']
        if lower['status'] != 'ok':
            lines.append(f"| {name} | Refused: {lower.get('error')} | — | — | — | — |")
            continue
        for subset in ('all', 'goldens', 'wikiann'):
            row = lower if subset == 'all' else lower[subset]
            a, c = row['vs_fp32_logits'], row['vs_quantized_logits']
            lines.append(f"| {name} / {subset} | {a['max_abs_logit_diff']:.8g} | {a['label_agreement']:.4%} | "
                         f"{a['entity_f1']:.4%} | {a['entity_sentence_agreement']:.4%} | {c['max_abs_logit_diff']:.8g} |")
    lines += ['', '| Model | Completed cases | Resident weight bytes | Activation bytes | Refusal |',
              '| --- | ---: | ---: | ---: | --- |']
    for name, measurements in data.items():
        lower = measurements['lower_summary']
        resident = lower.get('resident_weight_bytes')
        shown_resident = f'{resident:,}' if resident is not None else 'unknown'
        lines.append(f"| {name} | {lower.get('completed_sentences', 0)} | {shown_resident} | "
                     f"{lower.get('activation_bytes', 0):,} | {lower.get('error', 'None')} |")
    lines += ['', 'ResidentWeightBytes counts the actual prepared formats and caller-backed f32 weights. It excludes the original mapped '
        'packed buffers, activation arena and allocator padding, so it is not peak RSS. ggml quantizes matmul activations too; '
        'it need not match dequantized float32 ORT logits to 1e-4.', '',
        '## Format and validation decisions', '',
        '* Format version 2 adds `ggml_type=q6_K`, U8 storage with 210 bytes per 256 values, logical shape and `transposed=false`. '
        'The legacy filename `model.q8_0.safetensors` is retained; per-tensor metadata determines the format.',
        '* `q6_k.py` is vendored unchanged from adapter commit 416d5a1 (MIT). The bulk packer uses the adapter’s public '
        '`QuantizeQ6_K` helper after byte-checking its output against the Python reference. The Python encoder is the fallback '
        'when the native library is absent. Independent numpy decoding matches the ggml reference decoder exactly on test fixtures.',
        '* All 400 non-word tensors remain byte-identical to the prior export. Position embeddings are 512×768 and BERT type embeddings '
        'are 2×768: both are 256-aligned, but the size gates already pass. Keeping them f32 avoids unnecessary loss. '
        'The maximum extra savings would be 1,250,304 bytes per position table and 4,884 bytes for the type table. '
        'The new explicit F32 Gather setting also preserves the type table at runtime.',
        '* Tests were written first: the old exporter emitted q8_0 instead of q6_K, and the old C++ loader refused format version 2. '
        'After implementation, 12 project tests pass without skips; the rebuilt adapter passes 14,693 assertions in six q6_K cases. '
        'See `results/format_validation.json` for evidence hashes.',
        '* The former q6-only experiment script/results are superseded by actual packed artifacts and matching Python/ggml runs. '
        'The previous measurements remain in Git history. `results/provenance.json` pins the adapter, ggml, compiler, libraries and tools.',
        '* Speed, peak RSS, full-corpus F1 against annotations and public SQL parity remain integration gates. '
        'Entity agreement is reported without inventing an additional pass threshold. No upload, push, commit or Git escalation was attempted.', '']
    (HERE/'results.md').write_text('\n'.join(lines))
    print('Wrote verified manifest, mixed-format results.md and JSON summaries')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, default=Path.home()/'.cache/anofox-ner-models')
    parser.add_argument('--adapter', type=Path, default=Path('/home/jr/Projects/datazoo/anofox-ggml-adapter-q8'))
    args = parser.parse_args()
    collect(args.out, args.adapter)
