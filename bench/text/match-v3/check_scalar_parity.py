"""Synthetic scalar parity against pinned HF fp32 and the same host's primitives."""
import argparse
import json
from pathlib import Path
import re
import subprocess
import sys
import unicodedata

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tools/export_text/granite'))
import granite_reference as reference
import numpy as np
import torch

PAIRS = [
    ('person_name', 'Anna Müller', 'Anne Mueller'),
    ('company_name', 'Acme Limited', 'Acme Ltd'),
    ('material_text', 'Steel valve DN20 PN16', 'Valve steel PN16 DN20'),
    ('free_text', 'Water flows through this pipe.', 'This pipe carries flowing water.'),
    ('address', '10 High Street, Sheffield, S1 2HH, GB', 'High Street 10, Sheffield, S1 2HH, GB'),
]


def literal(value):
    return "'" + value.replace("'", "''") + "'"


def normalized(text, kind):
    text = unicodedata.normalize('NFC', text).lower()
    if kind in ('person_name', 'company_name', 'material_text'):
        text = ' '.join(re.findall(r'\w+', text))
    else:
        text = ' '.join(text.split())
    if kind == 'company_name':
        text = text.replace('limited', 'ltd')
    return text


def token_sql(left, right):
    def array(tokens):
        return '[' + ','.join(map(literal, tokens)) + ']'
    def directed(a, b):
        return '(SELECT avg(best) FROM (SELECT i,max(jaro_winkler_similarity(x,y)) best FROM unnest(' + array(a) + ') WITH ORDINALITY t(x,i) CROSS JOIN unnest(' + array(b) + ') u(y) GROUP BY i))'
    return '(' + directed(left, right) + '+' + directed(right, left) + ')/2'


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--worktree', type=Path, default=ROOT)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    queries = []
    for i, (kind, a, b) in enumerate(PAIRS):
        x, y = normalized(a, kind), normalized(b, kind)
        left, right = x.split(), y.split()
        if kind == 'company_name':
            left, right = left[:-1], right[:-1]
        queries.append(f"SELECT {i} id,version() host,text_embed({literal(a)}) ea,text_embed({literal(b)}) eb,text_match_score({literal(a)},{literal(b)},kind := {literal(kind)}) r,jaro_winkler_similarity({literal(x)},{literal(y)}) jw,{token_sql(left,right)} me")
    command = [str(args.worktree / 'scripts/duckdb-dev.sh'), '-json', '-c', ' UNION ALL '.join(queries)]
    result = subprocess.run(command, cwd=args.worktree, check=True, text=True, capture_output=True)
    rows = json.loads(result.stdout)
    torch.set_num_threads(4)
    torch.set_num_interop_threads(1)
    model, tokenizer = reference.load(args.source)
    records = [{'text': text} for _, a, b in PAIRS for text in (a, b)]
    hf = reference.encode(model, tokenizer, records)
    errors = []
    for row in rows:
        i = row['id']; kind = PAIRS[i][0]; r = row['r']; c = r['components']
        a, b = [np.asarray(hf[2*i+j]['normalized'], dtype=np.float64) for j in (0, 1)]
        embedding_error = max(np.max(np.abs(a-row['ea'])), np.max(np.abs(b-row['eb'])))
        cosine = float(a @ b)
        if kind == 'company_name': score = .5*max(0,cosine)+.1*row['jw']+.4*row['me']
        elif kind == 'person_name': score = .7*max(0,cosine)+.3*row['me']
        elif kind == 'material_text': score = .6*max(0,cosine)+.1*row['jw']+.3*row['me']
        else: score = max(0,cosine)
        entry = dict(kind=kind, status=r['status'], embedding_max_abs=float(embedding_error), cosine_abs=abs(c['cosine']-cosine), score_abs=abs(r['score']-score))
        if 'jaro_winkler' in c:
            entry['host_jw_abs'] = abs(c['jaro_winkler']-row['jw'])
        if 'token_jaro_winkler' in c:
            entry['host_me_abs'] = abs(c['token_jaro_winkler']-row['me'])
        errors.append(entry)
    passed = all(e['status']=='ok' and all(v<= (0 if k.startswith('host_') else 1e-3) for k,v in e.items() if k not in ('kind','status')) for e in errors)
    report = dict(passed=passed, host=rows[0]['host'], model_revision=reference.PINS['revision'], source_verified=True, corpus='fixed synthetic pairs; no evaluation fixtures', cases=errors)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps(report,indent=2))
    if not passed:
        raise SystemExit('parity failed')


if __name__ == '__main__':
    main()
