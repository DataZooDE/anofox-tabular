# /// script
# requires-python = ">=3.11"
# dependencies = ["duckdb==2.0.1"]
# ///
"""Prove offline clusters equal SQL clusters output at two thresholds (sample).

The sweep derives clusters offline from stored pairs (edge iff ok, score >= t,
no veto; union-find; cluster_id = smallest binary id). This script reruns the
SQL clusters output for one execution unit at two thresholds and requires the
same (id, cluster_id, cluster_size) triples as the offline derivation.
"""
import csv
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
RUNS = ROOT / 'bench/text/dedupe/selection/runs'
sys.path.insert(0, str(Path(__file__).parent))
import sweep  # noqa: E402


def sql_clusters(unit, k, t):
    meta_path = RUNS / unit / f'k{k}' / 'meta.json'
    import json
    meta = json.loads(meta_path.read_text())
    sql = meta['sql']
    # rebuild the clusters statement at threshold t from the stored SQL
    head = sql.split('CREATE TABLE pairs_')[0]
    function = head.split('FROM ', 1)[1].rsplit(', output', 1)[0] if False else None
    mapping_sql = sql.split("text_dedupe_clusters('source','row_id'", 1)[1].split("threshold := 0.0", 1)[0]
    tdir = RUNS / unit / f'k{k}' / 'parity_tmp'
    tdir.mkdir(exist_ok=True)
    statement = (f"SET threads=8; SET memory_limit='8GB'; SET temp_directory='{tdir}';\n"
                 "SET anofox_tab_text_auto_download=false; SET anofox_tab_trace_level='warn';\n"
                 f"CREATE TABLE source AS SELECT * FROM read_csv('{ROOT}/test/data/text/dedupe_dev/{unit.split('_')[0]}_{unit.split('_')[1]}.csv', header=true, all_varchar=true) "
                 f"WHERE report_only = '{'true' if unit.endswith('_report') else 'false'}' AND language = '{unit.rsplit('_', 1)[1].replace('_report', '')}';\n"
                 f"SELECT id, cluster_id, cluster_size FROM text_dedupe_clusters('source','row_id'{mapping_sql}threshold := {t}, output := 'clusters') ORDER BY id;")
    out = RUNS / unit / f'k{k}' / f'parity_{t:.2f}.csv'
    statement += f"\nCOPY (SELECT id, cluster_id, cluster_size FROM (SELECT id, cluster_id, cluster_size FROM text_dedupe_clusters('source','row_id'{mapping_sql}threshold := {t}, output := 'clusters'))) TO '{out}' (HEADER);"
    proc = subprocess.run([str(ROOT / 'scripts/duckdb-dev.sh'), '-no-stdin', '-c', statement], cwd=ROOT,
                          env={'PATH': '/usr/bin:/bin', 'HOME': str(Path.home()), 'DATAZOO_DISABLE_TELEMETRY': '1'},
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=3600)
    if proc.returncode != 0:
        raise SystemExit(proc.stderr.decode()[-2000:])
    with out.open(newline='') as handle:
        return sorted((r['id'], r['cluster_id'], int(r['cluster_size'])) for r in csv.DictReader(handle))


def offline_clusters(unit, k, t):
    part, cohort, language, report = sweep.parse_unit(unit)
    pairs = sweep.load_pairs(unit, k)
    rows = sweep.truth_rows(part, cohort)
    population = {rid for rid, r in rows.items() if r['language'] == language and r['report_only'] == ('true' if report else 'false')}
    labels = sweep.clusters_at(population, pairs, t)
    sizes = {}
    for rid, label in labels.items():
        sizes[label] = sizes.get(label, 0) + 1
    return sorted((rid, labels[rid], sizes[labels[rid]]) for rid in population)


def main():
    unit = sys.argv[1]
    k = int(sys.argv[2])
    results = {}
    for t in (float(sys.argv[3]), float(sys.argv[4])):
        a = sql_clusters(unit, k, t)
        b = offline_clusters(unit, k, t)
        results[f'{t:.2f}'] = dict(rows=len(a), equal=a == b)
        print(unit, k, f'{t:.2f}', 'rows', len(a), 'EQUAL' if a == b else 'DIFFERENT')
    (RUNS / unit / f'k{k}' / 'parity.json').write_text(__import__('json').dumps(results, indent=1) + '\n')
    if not all(v['equal'] for v in results.values()):
        raise SystemExit(1)


if __name__ == '__main__':
    main()
