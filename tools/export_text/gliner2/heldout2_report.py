"""Score the one heldout2 run, paired rule on/off, without running any model."""
import argparse
import csv
import json
from pathlib import Path
import re
from datetime import datetime, timezone
from reference import LABELS, write
from rule_gate import sha
from score import keys, surface, overlap, count_matches
from heldout2_once import PINS


def measure(rows, validation, predictions, abbreviations):
    lexicon = {(s['label'], surface(r['text'], s)) for r in validation for s in r['spans']}
    metrics, recalls = [], []
    for language in ('all', 'EN', 'DE'):
        group = [r for r in rows if language == 'all' or r['language'] == language]
        for cohort in ('all', 'unseen_surface'):
            for label in ['all'] + LABELS:
                tp = [0, 0]; predicted = expected = 0
                for r in group:
                    def keep(s):
                        return (label == 'all' or s['label'] == label) and (
                            cohort == 'all' or (s['label'], surface(r['text'], s)) not in lexicon)
                    ps = [s for s in predictions[r['record_id']] if keep(s)]
                    gs = [s for s in r['spans'] if keep(s)]
                    predicted += len(ps); expected += len(gs)
                    for i in range(2):
                        tp[i] += count_matches(ps, gs, bool(i))
                for i, kind in enumerate(('exact', 'relaxed')):
                    metrics.append(dict(split='heldout2', language=language, cohort=cohort, label=label,
                                        kind=kind, tp=tp[i], predicted=predicted, expected=expected,
                                        precision=tp[i]/predicted if predicted else 0,
                                        recall=tp[i]/expected if expected else 0,
                                        f1=2*tp[i]/(predicted+expected) if predicted+expected else 0))
        slices = {
            'DN': lambda s, text: s['label'] == 'dimension' and bool(re.search(r'\bDN\s*\d', text, re.I)),
            'unit_abbreviation': lambda s, text: s['label'] == 'unit' and text.endswith('.'),
            'listed_unit_abbreviation': lambda s, text: s['label'] == 'unit' and text.endswith('.') and text[:-1].casefold() in abbreviations,
        }
        for name, select in slices.items():
            expected = exact = relaxed = 0
            forms = {}
            for r in group:
                for s in r['spans']:
                    text = surface(r['text'], s).decode('utf-8')
                    if not select(s, text):
                        continue
                    ps = [p for p in predictions[r['record_id']] if p['label'] == s['label']]
                    hit = any(keys(p) == keys(s) for p in ps)
                    near = any(overlap(p, s) >= .5 for p in ps)
                    expected += 1; exact += hit; relaxed += near
                    if name == 'unit_abbreviation':
                        form = forms.setdefault(text.casefold(), dict(expected=0, exact=0, relaxed=0))
                        form['expected'] += 1; form['exact'] += hit; form['relaxed'] += near
            recalls.append(dict(language=language, slice=name, expected=expected, exact=exact, relaxed=relaxed,
                                exact_recall=exact/expected if expected else None,
                                relaxed_recall=relaxed/expected if expected else None, forms=forms))
    return dict(metrics=metrics, recalls=recalls)


def read_predictions(path, rows):
    records = json.loads(path.read_text())
    notes = {r['record_id']: r for r in rows}
    if len(records) != len(notes) or {r['record_id'] for r in records} != notes.keys():
        raise ValueError('Missing, duplicate or unexpected prediction IDs: ' + path.name)
    result = {}
    for r in records:
        text = notes[r['record_id']]['text'].encode()
        ss = r['spans']
        if len({keys(s) for s in ss}) != len(ss):
            raise ValueError('Duplicate prediction spans')
        for s in ss:
            if not (0 <= s['start'] < s['end'] <= len(text)) or s['label'] not in LABELS:
                raise ValueError('Invalid prediction bounds/label')
            text[s['start']:s['end']].decode('utf-8')
        result[r['record_id']] = ss
    return result


def agreement(a, b, rows, language):
    shared = na = nb = 0
    for r in rows:
        if language != 'all' and r['language'] != language:
            continue
        x, y = {keys(s) for s in a[r['record_id']]}, {keys(s) for s in b[r['record_id']]}
        shared += len(x & y); na += len(x); nb += len(y)
    return dict(shared=shared, fp32=na, q8=nb, precision=shared/nb if nb else 0,
                recall=shared/na if na else 0, agreement=min(shared/na, shared/nb) if na and nb else 0)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for arg in ('notes', 'windows', 'validation', 'run-dir'):
        p.add_argument('--' + arg, type=Path, required=True)
    a = p.parse_args(); repo = Path(__file__).resolve().parents[3]; bench = repo / 'bench/text'
    ledger_path = bench / 'rule2-run.json'; ledger = json.loads(ledger_path.read_text())
    if ledger['status'] != 'inference_completed':
        raise ValueError('Require completed once-only inference and an unreported ledger')
    protocol = json.loads((bench / 'rule2-protocol.json').read_text())
    for path in (a.notes, a.windows):
        if sha(path) != PINS[path.name]:
            raise ValueError('Fixture hash changed')
    if sha(a.validation) != protocol['validation_notes_sha256']:
        raise ValueError('Validation lexicon source changed')
    gates_path = bench / 'gates.json'
    if sha(gates_path) != ledger['gates_sha256']:
        raise ValueError('Frozen gates changed')
    rows = [json.loads(s) for s in a.notes.read_text().splitlines()]
    validation = [json.loads(s) for s in a.validation.read_text().splitlines()]
    if not all(r['split'] == 'heldout2' for r in rows) or not all(r['split'] == 'validation' for r in validation):
        raise ValueError('Unexpected split in source files')
    sources = {
        'pytorch': {'off': a.run_dir/'oracle/predictions.json', 'on': a.run_dir/'heldout2-f32.json.oracle.json'},
        'ggml-f32': {'off': a.run_dir/'heldout2-f32.json.raw.json', 'on': a.run_dir/'heldout2-f32.json'},
        'ggml-q8': {'off': a.run_dir/'heldout2-q8.json.raw.json', 'on': a.run_dir/'heldout2-q8.json'},
    }
    data = {}; predictions = {}; hashes = {}
    for backend, modes in sources.items():
        data[backend] = {}; predictions[backend] = {}; hashes[backend] = {}
        for mode, path in modes.items():
            pred = read_predictions(path, rows)
            predictions[backend][mode] = pred; hashes[backend][mode] = sha(path)
            data[backend][mode] = measure(rows, validation, pred, protocol['rule']['abbreviations'])

    # Cross-check the original fixture SQL scorer using the actual heldout2 name,
    # and a read-only union of external fresh notes plus validation-only notes.
    import duckdb
    con = duckdb.connect()
    con.execute('CREATE TABLE evaluation_notes AS SELECT record_id,split,text,spans FROM read_json(?, union_by_name=true)',
                [[str(a.notes), str(a.validation)]])
    sql_path = repo/'tools/text_fixtures/score_spans.sql'
    sql = sql_path.read_text()
    source = "SELECT * FROM read_json('test/data/text/order_notes.jsonl')"
    if sql.count(source) != 1 or sql.count("split='heldout'") != 2:
        raise ValueError('Unexpected scorer SQL template')
    sql = sql.replace(source, 'SELECT * FROM evaluation_notes').replace("split='heldout'", "split='heldout2'")
    con.execute(sql)
    for backend, modes in predictions.items():
        for mode, pred in modes.items():
            con.execute('CREATE OR REPLACE TABLE predictions(record_id VARCHAR,label VARCHAR,start BIGINT,"end" BIGINT)')
            values = [(rid, s['label'], s['start'], s['end']) for rid, ss in pred.items() for s in ss]
            if values:
                con.executemany('INSERT INTO predictions VALUES (?,?,?,?)', values)
            cursor = con.execute("SELECT * FROM score_span_predictions('predictions')")
            sql_rows = [dict(zip([c[0] for c in cursor.description], row)) for row in cursor.fetchall()]
            data[backend][mode]['fixture_sql'] = sql_rows
            for row in sql_rows:
                if row['cohort'] not in ('all', 'unseen_surface'):
                    continue
                ours = next(r for r in data[backend][mode]['metrics'] if r['language']=='all' and r['label']=='all' and r['kind']=='exact' and r['cohort']==row['cohort'])
                # The SQL macro exposes tp/fp/fn, not predicted/expected totals.
                sql_counts = dict(tp=row['tp'], predicted=row['tp'] + row['fp'], expected=row['tp'] + row['fn'])
                if any(ours[k] != sql_counts[k] for k in ('tp','predicted','expected')):
                    raise ValueError('Python/SQL exact scoring mismatch')

    gates = json.loads(gates_path.read_text())['text_extract']
    def metric(backend, mode, language, kind='exact', cohort='all', label='all'):
        return next(r['f1'] for r in data[backend][mode]['metrics'] if r['language']==language and r['kind']==kind and r['cohort']==cohort and r['label']==label)
    identity = {}
    for mode in ('off','on'):
        identity[mode] = all({keys(s) for s in predictions['pytorch'][mode][r['record_id']]} ==
                             {keys(s) for s in predictions['ggml-f32'][mode][r['record_id']]} for r in rows)
    parity = {}
    for mode in ('f32','q8'):
        log = (a.run_dir/f'heldout2-{mode}.log').read_text()
        m = re.search(r'GLiNER2 '+mode+r' notes=(\d+) windows=(\d+) identical=(\d+) max_probability_error=([\deE.+-]+) max_count_probability_error=([\deE.+-]+)',log)
        if not m: raise ValueError('Missing completed parity result')
        parity[mode] = dict(notes=int(m[1]), windows=int(m[2]), identical_windows=int(m[3]),
                            max_span_sigmoid_error=float(m[4]), max_count_sigmoid_error=float(m[5]))
    agree = {mode:{lang:agreement(predictions['ggml-f32'][mode], predictions['ggml-q8'][mode], rows, lang)
                   for lang in ('all','EN','DE')} for mode in ('off','on')}
    language_gates = {}
    for lang in ('EN','DE'):
        f32, q8 = metric('ggml-f32','on',lang), metric('ggml-q8','on',lang)
        floor = gates['exact_f1_min'][lang]
        language_gates[lang] = dict(floor=floor, fp32=f32, q8=q8, f1_drop=f32-q8,
            fp32_pass=f32>=floor, q8_absolute_pass=q8>=floor,
            q8_drop_pass=f32-q8<=gates['q8_heldout_f1_max_drop_per_language'])
    parity_pass = (all(identity.values()) and parity['f32']['notes'] == len(rows)
                   and parity['f32']['identical_windows'] == parity['f32']['windows']
                   and max(parity['f32']['max_span_sigmoid_error'],parity['f32']['max_count_sigmoid_error']) <= gates['fp32_probability_max_error'])
    agree_pass = agree['on']['all']['agreement'] >= gates['q8_prediction_agreement_min']
    verdict = dict(split='heldout2', threshold=.5, gated_rule='on', gates=language_gates,
                   fp32_parity=parity, fp32_oracle_spans_identical=identity, parity_pass=parity_pass,
                   q8_agreement=agree, q8_agreement_pass=agree_pass,
                   fp32_pass=parity_pass and all(v['fp32_pass'] for v in language_gates.values()),
                   q8_pass=parity_pass and agree_pass and all(v['q8_absolute_pass'] and v['q8_drop_pass'] for v in language_gates.values()),
                   rule_sha256=protocol['rule_sha256'], fixtures=PINS,
                   diagnostic_only=['rule off','relaxed F1','per-label F1','unseen-surface F1','DN recall','unit-abbreviation recall'])
    write(bench/'verdict.json',verdict)
    write(bench/'heldout2-metrics.json',dict(split='heldout2', threshold=.5, results=data, prediction_sha256=hashes,
        definitions=dict(relaxed='maximum one-to-one same-label byte IoU >= 0.5',unseen='label + exact original UTF-8 surface absent from validation gold; no old heldout lexicon',
                         unit_abbreviation='gold unit span ends in a period, per the frozen annotation convention',DN='gold dimension span contains word-boundary DN followed by optional whitespace and a digit')))
    metric_rows = [dict(backend=b,rule=mode,**r) for b in data for mode in data[b] for r in data[b][mode]['metrics']]
    with (bench/'heldout2-f1.csv').open('w',newline='') as out:
        w=csv.DictWriter(out,fieldnames=list(metric_rows[0]));w.writeheader();w.writerows(metric_rows)
    lines=['# Fresh heldout2: single rule2 gate','', 'One upstream oracle traversal and one ggml inference run per variant. Rule off',
           'uses the same run’s raw merged spans; no second inference was performed.',
           'PyTorch on means upstream raw spans followed by the frozen C++ rule.',
           'Only rule-on overall exact F1, fp32 parity and q8 relative checks are gated.',
           'All other measurements below are diagnostics. No tuning or rerun followed.', '',
           '## Overall F1 and rule effect','', '| Backend | Language | Exact off | Exact on | Relaxed off | Relaxed on |',
           '|---|---|---:|---:|---:|---:|']
    for b in data:
        for lang in ('EN','DE'):
            vals=[metric(b,mode,lang,kind) for kind in ('exact','relaxed') for mode in ('off','on')]
            lines.append('| '+b+' | '+lang+' | '+' | '.join(f'{v:.6f}' for v in vals)+' |')
    for b in data:
        for mode in ('off','on'):
            lines += ['',f'## {b}, rule {mode}', '', '| Label | EN exact | EN relaxed | DE exact | DE relaxed |','|---|---:|---:|---:|---:|']
            for label in ['all']+LABELS:
                vals=[metric(b,mode,lang,kind,label=label) for lang in ('EN','DE') for kind in ('exact','relaxed')]
                lines.append('| '+label+' | '+' | '.join(f'{v:.6f}' for v in vals)+' |')
            lines += ['', '### Unseen surfaces (diagnostic)', '', '| Label | EN exact | EN relaxed | DE exact | DE relaxed |','|---|---:|---:|---:|---:|']
            for label in ['all']+LABELS:
                vals=[metric(b,mode,lang,kind,'unseen_surface',label) for lang in ('EN','DE') for kind in ('exact','relaxed')]
                lines.append('| '+label+' | '+' | '.join(f'{v:.6f}' for v in vals)+' |')
            lines += ['', '### Recall slices (diagnostic)', '', '| Language | Slice | Gold | Exact hits | Exact recall | Relaxed recall |','|---|---|---:|---:|---:|---:|']
            for r in data[b][mode]['recalls']:
                if r['language']=='all': continue
                fmt=lambda v: 'n/a' if v is None else f'{v:.6f}'
                lines.append(f"| {r['language']} | {r['slice']} | {r['expected']} | {r['exact']} | {fmt(r['exact_recall'])} | {fmt(r['relaxed_recall'])} |")
            lines += ['', '### Written unit abbreviations by form (diagnostic)', '', '| Language | Form | Gold | Exact hits | Exact recall |','|---|---|---:|---:|---:|']
            for r in data[b][mode]['recalls']:
                if r['slice']!='unit_abbreviation' or r['language']=='all':continue
                for form,c in sorted(r['forms'].items()):
                    lines.append(f"| {r['language']} | {form} | {c['expected']} | {c['exact']} | {c['exact']/c['expected']:.6f} |")
    lines += ['', '## Provenance and history','',
              'Both fixture hashes were verified before any inference and are recorded in [rule2-run.json](rule2-run.json).',
              'Fixtures were read at their frozen external paths; neither fixture file was copied into this worktree.',
              'The rule, model, protocol and gates are unchanged. The ledger records the observation-only runner amendment',
              'needed to save raw spans alongside rule-on output, with original and instrumented hashes.',
              'The original fixture SQL exact scorer was cross-checked against the independent scorer for both cohorts',
              'and all six backend/rule combinations, using the actual heldout2 split name and validation-only lexicon.',
              'Complete counts and metrics: [heldout2-metrics.json](heldout2-metrics.json), [heldout2-f1.csv](heldout2-f1.csv).',
              'Earlier results remain in Git and [before-rule/quality.md](before-rule/quality.md); they are not fresh gate evidence.']
    (bench/'quality.md').write_text('\n'.join(lines)+'\n')
    ledger.update(status='reported', finished_utc=datetime.now(timezone.utc).isoformat(),
                  prediction_sha256=hashes, scorer_sha256=sha(__file__), fixture_sql_sha256=sha(sql_path),
                  sql_crosschecks=6, verdict=verdict,
                  result_sha256={name:sha(bench/name) for name in ('verdict.json','heldout2-metrics.json','heldout2-f1.csv','quality.md')})
    ledger_path.write_text(json.dumps(ledger,sort_keys=True,indent=2)+'\n')
    print(json.dumps(verdict,indent=2))


if __name__ == '__main__':
    main()
