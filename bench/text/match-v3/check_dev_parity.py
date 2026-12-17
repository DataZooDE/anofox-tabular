"""Compare all four dev-v3 pair files with frozen task15/16 reference features.

Reference caches are mandatory and checked against pinned input hashes and every
pair's text/label. No selection, retuning, or evaluation-data discovery occurs.
"""
import argparse
import csv
import hashlib
import json
import os
import math
import gzip
from pathlib import Path
import subprocess
import time
import tempfile
import numpy as np
from selection import auc
from company_reference_batch import company_batch
from host_classics import classical_batch
from material_v3_reference import material_batch
from rules16 import attributes, attribute_conflicts, address_evidence, address_conflicts
from analyze_practice import cv_summary

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent
WEIGHTS = {'person_name': {'C': .7, 'ME': .3},
           'company_name': {'C': .5, 'JW': .1, 'ME': .4},
           'address': {'C': 1}, 'material_text': {'C': .6, 'JW': .1, 'ME': .3}}
FILES = dict(zip(WEIGHTS, ['person_pairs.csv', 'company_pairs.csv',
                          'address_pairs.csv', 'material_pairs.csv']))


def load(path):
    return json.loads(path.read_text())


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--data', type=Path, default=os.environ.get('MATCH_DATA'))
    p.add_argument('--reference-cache', type=Path,
                   default=Path.home()/'.cache/anofox-text-match-v3')
    p.add_argument('--output', type=Path, default=HERE/'dev-parity.json')
    args = p.parse_args()
    if args.data is None:
        p.error('set MATCH_DATA or --data')
    # Task19 admitted no score caps; do not silently omit a future rule revision.
    assert load(HERE/'task19/frozen-parameters.json')['enabled'] == []
    cache = args.reference_cache
    old = load(cache/'task15/pairs.json')
    features = load(cache/'task15/features.json')['features']
    references = {
        k: {r['id']: dict(r, features=features[str(r['i'])])
            for r in old if r.get('kind') == k}
        for k in ('person_name', 'company_name')}
    references['address'] = {r['id']: r for r in load(cache/'task16/address.json')}
    references['material_text'] = {r['id']: r for r in load(cache/'task16/materials.json')}
    hashes = {**load(cache/'task15/input-hashes.json'),
              **load(cache/'task16/input-hashes.json')}
    rows, provenance = [], {}
    for kind, filename in FILES.items():
        path = args.data/filename
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        assert digest == hashes[filename], (filename, 'reference input mismatch')
        provenance[filename] = digest
        for pair in csv.DictReader(path.open()):
            ref = references[kind][pair['pair_id']]
            a, b = (pair['legal_name'], pair['variant_name']) if kind == 'company_name' else (pair['left_text'], pair['right_text'])
            assert (ref['a'], ref['b'], ref['label']) == (a, b, int(pair['is_match'] == 'true'))
            score = sum(ref['features'][k]*w for k, w in WEIGHTS[kind].items())
            if ref.get('conflicts'):
                score = 0.
            baseline = score
            conflicts = attribute_conflicts(attributes(a), attributes(b)) if kind == 'material_text' else address_conflicts(address_evidence(a), address_evidence(b)) if kind == 'address' else []
            score = 0. if conflicts else sum(ref['features'][k]*w for k,w in WEIGHTS[kind].items())
            rows.append(dict(ref, kind=kind, reference_score=score, baseline_score=baseline, revised_conflicts=conflicts, index=len(rows)))
    classic_rows=[r for r in rows if r['kind'] in ('person_name','material_text')]
    for r,classic in zip(classic_rows,classical_batch((r['a'],r['b']) for r in classic_rows)):
        r['features']=dict(r['features'],**classic)
        r['reference_score']=0. if r['revised_conflicts'] else sum(r['features'][k]*w for k,w in WEIGHTS[r['kind']].items())
    materials=[r for r in rows if r['kind']=='material_text']
    for r,new in zip(materials,material_batch((r['a'],r['b']) for r in materials)):
        r['reference_score']=new['score'];r['features']=new['features']
    company_rows=[r for r in rows if r['kind']=='company_name']
    for r in rows:r['pre_w_score']=r['reference_score']
    for r,new in zip(company_rows,company_batch((r['a'],r['b'],r['features']['C']) for r in company_rows)):
        r['reference_score']=new['score'];r['company_reference']=new
    temporary = tempfile.TemporaryDirectory(prefix='anofox-dev-parity-')
    staging = Path(temporary.name)
    stage = staging/'input.json'
    stage.write_text(json.dumps(rows))
    start = time.monotonic()
    queries = []
    escaped = str(stage).replace("'", "''")
    for kind in WEIGHTS:
        queries.append(f"SELECT index, text_match_score(a,b,kind := '{kind}') result FROM read_json_auto('{escaped}') WHERE kind='{kind}'")
    result = subprocess.run([str(ROOT/'scripts/duckdb-dev.sh'), '-json', '-c',
                             'SET threads=8; '+ ' UNION ALL '.join(queries)],
                            cwd=ROOT, capture_output=True, text=True, check=True)
    elapsed = time.monotonic()-start
    args.output.with_suffix('.timing.json').write_text(json.dumps({'seconds': elapsed, 'pairs': len(rows)}))
    sql = json.loads(result.stdout)
    (staging/'sql.json').write_text(json.dumps(sql))
    assert len(sql) == len(rows)
    seen = set()
    for item in sql:
        i = item['index']
        assert i not in seen
        seen.add(i)
        rows[i]['sql'] = item['result']
        value = item['result']['score']
        rows[i]['delta'] = abs(value-rows[i]['reference_score']) if value is not None else None
    score_file=HERE/'.cache/host-v3-scores.json'
    score_file.parent.mkdir(exist_ok=True)
    score_file.write_text(json.dumps([{'id':r['id'],'kind':r['kind'],'score':r['sql']['score']} for r in rows])+'\n')
    summaries = {}
    for kind in WEIGHTS:
        subset = [r for r in rows if r['kind'] == kind]
        summaries[kind] = {}
        for cohort in ['all'] + sorted({r['cohort'] for r in subset}):
            rr = [r for r in subset if cohort == 'all' or r['cohort'] == cohort]
            valid = all(r['delta'] is not None for r in rr)
            entry = dict(n=len(rr), unavailable=sum(r['delta'] is None for r in rr))
            if valid:
                y = np.array([r['label'] for r in rr])
                for name in ('reference', 'sql'):
                    scores = np.array([r['reference_score'] if name == 'reference' else r['sql']['score'] for r in rr])
                    entry[name+'_auc'] = auc(y, scores)
                entry['max_delta'] = max(r['delta'] for r in rr)
                entry['above_1e_3'] = sum(r['delta'] > .001 for r in rr)
            summaries[kind][cohort] = entry
        # Frozen selection eligibility differs from whole-file reporting.
        cvrows = [r for r in subset if r['partition'] == 'dev'
                  and not (kind == 'company_name' and r['label'] and r.get('link') == 'no_visible_link')]
        try:
            filename = ('task15/'+kind+'-selection.json' if kind in ('person_name','company_name')
                        else 'task16/'+kind+'-grid.json')
            protocol_path = HERE/filename
            if protocol_path.exists():
                protocol = load(protocol_path)
            else:
                protocol_path = Path(str(protocol_path)+'.gz')
                with gzip.open(protocol_path, 'rt') as stream:
                    protocol = json.load(stream)
            plans = protocol['fold_assignments']
            assert all(r['cluster'] in plan for plan in plans for r in cvrows)
            summaries[kind]['cv_protocol'] = {
                'source': str(protocol_path.relative_to(HERE)),
                'sha256': hashlib.sha256(protocol_path.read_bytes()).hexdigest(),
                'eligible_pairs': len(cvrows), 'excluded_pairs': len(subset)-len(cvrows),
                'population': 'requested file only; frozen company CV also included vendor pairs'
                              if kind == 'company_name' else 'frozen selection population'}
            summaries[kind]['cv'] = {
                name: cv_summary(cvrows, np.array([r['reference_score'] if name == 'reference' else r['sql']['score'] for r in cvrows]), plans)
                for name in ('reference', 'sql')}
            summaries[kind]['cv_by_language'] = {}
            for language in sorted({r['cohort'] for r in cvrows}):
                rr = [r for r in cvrows if r['cohort'] == language]
                summaries[kind]['cv_by_language'][language] = {
                    name: cv_summary(rr, np.array([r['reference_score'] if name == 'reference' else r['sql']['score'] for r in rr]), plans)
                    for name in ('reference','sql')}
        except (ValueError, TypeError) as error:
            summaries[kind]['cv'] = {'error': str(error)}
    # Reconstruct the published company population, which includes cached
    # development vendor pairs in addition to the requested GLEIF file.
    vendors = [dict(r, features=features[str(r['i'])]) for r in old
               if r.get('kind') == 'company_name' and r.get('cohort') == 'vendor'
               and r.get('partition') == 'dev' and 'label' in r]
    vendor_input = staging/'vendors.input.json'
    vendor_sql = staging/'vendors.sql.json'
    vendor_input.write_text(json.dumps(vendors))
    escaped = str(vendor_input).replace("'", "''")
    result = subprocess.run([str(ROOT/'scripts/duckdb-dev.sh'), '-json', '-c',
        f"SET threads=8; SELECT id, text_match_score(a,b,kind := 'company_name') result FROM read_json_auto('{escaped}')"],
        cwd=ROOT, capture_output=True, text=True, check=True)
    vendor_sql.write_text(result.stdout)
    vendor_results = {r['id']: r['result'] for r in load(vendor_sql)}
    assert len(vendor_results) == len(vendors)
    for r in vendors:
        r['reference_score'] = sum(r['features'][k]*w for k,w in WEIGHTS['company_name'].items())
        r['pre_w_score'] = r['reference_score']
        r['sql'] = vendor_results[r['id']]
    for r,new in zip(vendors,company_batch((r['a'],r['b'],r['features']['C']) for r in vendors)):
        r['reference_score']=new['score'];r['company_reference']=new
    cached_scores=load(score_file)
    cached_scores += [{'id':'supplementary:'+r['id'],'kind':'company_name','score':r['sql']['score']} for r in vendors]
    score_file.write_text(json.dumps(cached_scores)+'\n')
    company = [r for r in rows if r['kind'] == 'company_name'
               and not (r['label'] and r.get('link') == 'no_visible_link')] + vendors
    with gzip.open(HERE/'task15/company_name-selection.json.gz', 'rt') as stream:
        plans = json.load(stream)['fold_assignments']
    published_company = {
        'pairs': len(company), 'supplementary_vendor_pairs': len(vendors),
        'vendor_input_sha256': hashlib.sha256(vendor_input.read_bytes()).hexdigest(),
        'reference': cv_summary(company, np.array([r['reference_score'] for r in company]), plans),
        'sql': cv_summary(company, np.array([r['sql']['score'] for r in company]), plans)}
    frozen_company = load(HERE/'task16/task16-results.json')['types']['company_name']['cv']['selected']['mean_auc']
    published_company['pre_w_frozen_reference_cv']=frozen_company
    published_company['interpretation']='Descriptive parity CV, not the phase V nested performance estimate.'
    published_company['vendor_parity'] = {
        'max_delta': max(abs(r['reference_score']-r['sql']['score']) for r in vendors),
        'above_1e_3': sum(abs(r['reference_score']-r['sql']['score'])>.001 for r in vendors),
        'w_changes': sum(abs(r['reference_score']-r['pre_w_score'])>1e-12 for r in vendors)}
    worst = sorted(rows, key=lambda r: r['delta'] if r['delta'] is not None else float('inf'), reverse=True)[:20]
    report = dict(w_changes={kind:sum(r['kind']==kind and abs(r['reference_score']-r['pre_w_score'])>1e-12 for r in rows) for kind in WEIGHTS}, intentional_changes={kind:sum(r['kind']==kind and abs(r['reference_score']-r['baseline_score'])>1e-12 for r in rows) for kind in WEIGHTS}, input_sha256=provenance, pairs=len(rows), seconds=elapsed,
                  pairs_per_second=len(rows)/elapsed if elapsed else None,
                  summaries=summaries, worst=worst, published_company_cv=published_company,
                  caveat='Company cohort gleif_visible is not a language. CV uses the stored frozen fold assignments and eligibility. Company CV is restricted to the requested company file; the published aggregate additionally includes vendor pairs. EN/DE are languages; EN-DE is cross-language and gleif_visible has no language annotation.')
    def finite(value):
        if isinstance(value, dict):
            return {k: finite(v) for k, v in value.items()}
        if isinstance(value, list):
            return [finite(v) for v in value]
        if isinstance(value, float) and not math.isfinite(value):
            return None
        return value
    report = finite(report)
    report['max_delta'] = max(r['delta'] for r in rows if r['delta'] is not None)
    report['above_1e_3'] = sum(r['delta'] is None or r['delta'] > .001 for r in rows)
    report['within_tolerance_fraction'] = 1-report['above_1e_3']/len(rows)
    report['undefined_metrics'] = 'null means undefined (for example a single-class cohort), not zero AUC'
    args.output.write_text(json.dumps(report, indent=2, allow_nan=False)+'\n')
    lines = ['# Dev parity baseline', '', '| Kind | Pairs | Reference AUC | SQL AUC | Max delta | Above .001 |',
             '|---|---:|---:|---:|---:|---:|']
    for kind, summary in report['summaries'].items():
        v = summary['all']
        lines.append(f"| {kind} | {v['n']} | {v.get('reference_auc')} | {v.get('sql_auc')} | {v.get('max_delta')} | {v.get('above_1e_3')} |")
    lines += ['', '## Frozen CV', '', '| Kind | Eligible pairs | Reference AUC | SQL AUC |',
              '|---|---:|---:|---:|']
    for kind, summary in report['summaries'].items():
        cv = summary['cv']
        lines.append(f"| {kind} | {summary['cv_protocol']['eligible_pairs']} | {cv['reference']['mean_auc']} | {cv['sql']['mean_auc']} |")
    lines += ['', '## Published company population',
              f"Pairs: {published_company['pairs']} (including {len(vendors)} supplementary vendor pairs).",
              f"Reference CV: {published_company['reference']['mean_auc']}; SQL CV: {published_company['sql']['mean_auc']}.",
              'Supplementary vendor parity: '+json.dumps(published_company['vendor_parity'])+'.']
    person = report['summaries']['person_name']['cv']
    lines += ['', '## Person CV numerical boundary',
              f"Raw reference CV: {person['reference']['mean_auc']}; raw SQL CV: {person['sql']['mean_auc']}.",
              'Their three-decimal displays straddle a rounding boundary due to tiny floating-point ordering differences near ties. Per-pair parity is the accepted gate. Scores and the frozen evaluation protocol are unchanged.']
    lines += ['', report['caveat'], '', report['undefined_metrics'],
              '', 'Complete cohort/CV results and worst-pair components are in dev-parity.json.',
              '', f"Measured throughput: {report['pairs_per_second']} pairs/s; seconds: {elapsed}.",
              'User-reported baseline: 8800 pairs / 941 seconds = 9.35 pairs/s. Different run conditions; not a controlled speedup measurement.']
    lines += ['', 'Cumulative U/W intentional reference score changes versus the pre-U baseline: '+json.dumps(report['intentional_changes'])+'.',
              '', 'Phase W changes versus the U rules: '+json.dumps(report['w_changes'])+'.',
              '', 'Company CV here describes parity on the v3 population. The reported selection performance remains the combined-development nested estimate in company-v-cv.md.']
    args.output.with_suffix('.md').write_text('\n'.join(lines)+'\n')
    print(json.dumps(summaries, indent=2))


if __name__ == '__main__':
    main()
