# /// script
# requires-python = ">=3.11"
# dependencies = ["duckdb==2.0.1"]
# ///
"""Run text_dedupe_clusters once per execution unit and block_k, storing pairs.

Each execution unit is one partition x cohort x language population (core rows)
or one report-only population. Report-only rows never share an execution with
core rows. Pairs are produced with output := 'pairs' and an explicit low
threshold (0.0) so every scored candidate is retained; edges at any higher
threshold are derived offline by sweep.py. The SQL clusters output is also
stored at the same threshold for the offline-parity proof.
"""
import argparse
import hashlib
import json
import os
import re
import subprocess
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
DATA = ROOT / 'test/data/text/dedupe_dev'
OUT = ROOT / 'bench/text/dedupe/selection/runs'
LOW_THRESHOLD = 0.0
MAPPINGS = {
    'customers': dict(columns=['person', 'company', 'street', 'unit', 'postal_code', 'city', 'email', 'phone', 'vat', 'iban'],
                      kinds={'person': 'person_name', 'company': 'company_name', 'street': 'address', 'unit': 'address',
                             'postal_code': 'address', 'city': 'address', 'email': 'email', 'phone': 'phone', 'vat': 'vat', 'iban': 'iban'},
                      block=['country']),
    'vendors': dict(columns=['name', 'legal_form', 'street', 'city', 'postal_code'],
                    kinds={'name': 'company_name', 'legal_form': 'free_text', 'street': 'address', 'city': 'address', 'postal_code': 'address'},
                    block=['country']),
    'materials': dict(columns=['description', 'family', 'series'],
                      kinds={'description': 'material_text', 'family': 'material_text', 'series': 'material_text'},
                      block=['language']),
}
PARTS = ('dev', 'select', 'confirm')
KS = (5, 10, 20, 50)


def unit_name(part, cohort, language, report):
    return f'{part}_{cohort}_{language}' + ('_report' if report else '')


def unit_filter(language, report):
    if report:
        return f"report_only = 'true' AND language = '{language}'"
    return f"report_only = 'false' AND language = '{language}'"


def kinds_sql(kinds):
    return 'MAP {' + ', '.join(f"'{k}':'{v}'" for k, v in kinds.items()) + '}'


def columns_sql(columns):
    return '[' + ', '.join(f"'{c}'" for c in columns) + ']'


def run_unit(part, cohort, language, report, k, threads, memory_limit, binary_hash, out_dir, retrieval='auto'):
    unit = unit_name(part, cohort, language, report)
    mapping = MAPPINGS[cohort]
    source = DATA / f'{part}_{cohort}.csv'
    target = out_dir / unit / f'k{k}'
    target.mkdir(parents=True, exist_ok=True)
    kinds = kinds_sql(mapping['kinds'])
    columns = columns_sql(mapping['columns'])
    block = '[' + ', '.join(f"'{b}'" for b in mapping['block']) + ']'
    where = unit_filter(language, report)
    function = (f"text_dedupe_clusters('source','row_id',{columns},kinds := {kinds},block_by := {block},"
                f"block_k := {k},max_strict_group := 1000,retrieval := '{retrieval}',threshold := {LOW_THRESHOLD}")
    temp = target / 'tmp'
    temp.mkdir(exist_ok=True)
    sql = f"""SET threads={threads}; SET memory_limit='{memory_limit}'; SET temp_directory='{temp}';
SET anofox_tab_text_auto_download=false; SET anofox_tab_trace_level='info';
CREATE TABLE source AS SELECT * FROM read_csv('{source}', header=true, all_varchar=true) WHERE {where};
CREATE TABLE pairs_{k} AS SELECT a,b,record_score,record_status,veto_reason,candidate_sources,is_edge,threshold
FROM {function}, output := 'pairs');
CREATE TABLE clusters_{k} AS SELECT id,cluster_id,cluster_size,candidate_count,threshold FROM {function}, output := 'clusters');
COPY pairs_{k} TO '{target / 'pairs.csv'}' (HEADER, DELIMITER ',');
COPY clusters_{k} TO '{target / 'clusters.csv'}' (HEADER, DELIMITER ',');
SELECT (SELECT count(*) FROM source) rows, (SELECT count(*) FROM pairs_{k}) pairs,
       (SELECT count(*) FROM pairs_{k} WHERE is_edge) edges, (SELECT count(*) FROM clusters_{k} WHERE cluster_size > 1) clustered;
"""
    (target / 'run.sql').write_text(sql)
    log = target / 'run.log'
    started = time.monotonic()
    env = {**os.environ, 'DATAZOO_DISABLE_TELEMETRY': '1'}
    with log.open('wb') as err:
        proc = subprocess.run([str(ROOT / 'scripts/duckdb-dev.sh'), '-json', '-no-stdin', '-c', sql],
                              cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=err, timeout=6 * 3600)
    elapsed = time.monotonic() - started
    if proc.returncode != 0:
        raise SystemExit(f'{unit} k={k} failed; see {log}')
    summary = json.loads(proc.stdout.decode().strip().splitlines()[-1])[0]
    phases = {n: float(v) for n, v in re.findall(r'(\w+_seconds)=([0-9.]+)', log.read_text())}
    trace = re.search(r'candidates=(\d+) embedding=(\d+) strict=(\d+) abstained=(\d+) vetoed=(\d+) accepted=(\d+)', log.read_text())
    meta = dict(unit=unit, partition=part, cohort=cohort, language=language, report_only=report, block_k=k,
                retrieval=retrieval, threshold=LOW_THRESHOLD, rows=summary['rows'], pairs=summary['pairs'], edges=summary['edges'],
                clustered_rows=summary['clustered'], wall_seconds=elapsed, phase_seconds=phases,
                candidates=dict(zip(('total', 'embedding', 'strict', 'abstained', 'vetoed', 'accepted'), map(int, trace.groups()))) if trace else None,
                extension_sha256=binary_hash, source_sha256=hashlib.sha256(source.read_bytes()).hexdigest(),
                pairs_sha256=hashlib.sha256((target / 'pairs.csv').read_bytes()).hexdigest(),
                clusters_sha256=hashlib.sha256((target / 'clusters.csv').read_bytes()).hexdigest(),
                sql=sql.replace(str(temp), '<TEMP>'))
    (target / 'meta.json').write_text(json.dumps(meta, indent=1) + '\n')
    # the temp directory is only needed while the query runs
    for p in temp.iterdir():
        p.unlink()
    temp.rmdir()
    return meta


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--partitions', nargs='+', default=list(PARTS))
    parser.add_argument('--units', nargs='*', help='restrict to these unit names')
    parser.add_argument('--ks', nargs='+', type=int, default=list(KS))
    parser.add_argument('--threads', type=int, default=8)
    parser.add_argument('--memory-limit', default='8GB')
    parser.add_argument('--retrieval', choices=('auto', 'exact', 'duckir', 'vss'), default='auto')
    parser.add_argument('--out-dir', type=Path, default=OUT)
    parser.add_argument('--overwrite', action='store_true')
    args = parser.parse_args()
    binary = ROOT / 'build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension'
    binary_hash = hashlib.sha256(binary.read_bytes()).hexdigest()
    units = []
    for part in args.partitions:
        for cohort in MAPPINGS:
            languages = sorted({r['language'] for r in _rows(part, cohort)})
            for language in languages:
                units.append((part, cohort, language, False))
            if any(r['report_only'] == 'true' for r in _rows(part, cohort)):
                for language in languages:
                    if any(r['report_only'] == 'true' and r['language'] == language for r in _rows(part, cohort)):
                        units.append((part, cohort, language, True))
    if args.units:
        units = [u for u in units if unit_name(*u) in set(args.units)]
    results = []
    for part, cohort, language, report in units:
        for k in args.ks:
            name = unit_name(part, cohort, language, report)
            if not args.overwrite and (args.out_dir / name / f'k{k}' / 'meta.json').exists():
                print('skip', name, k, flush=True)
                continue
            meta = run_unit(part, cohort, language, report, k, args.threads, args.memory_limit, binary_hash, args.out_dir, retrieval=args.retrieval)
            print(json.dumps({m: meta[m] for m in ('unit', 'block_k', 'rows', 'pairs', 'edges', 'wall_seconds')}), flush=True)
            results.append(meta)


def _rows(part, cohort):
    import csv
    with (DATA / f'{part}_{cohort}.csv').open(newline='') as handle:
        return list(csv.DictReader(handle))


if __name__ == '__main__':
    main()
