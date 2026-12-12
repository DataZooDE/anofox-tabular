"""Offline SQL/runtime regression against the small HF oracle (validation only)."""
import argparse
import json
import os
import subprocess
from pathlib import Path

p=argparse.ArgumentParser()
p.add_argument('--goldens',type=Path,required=True)
p.add_argument('--output',type=Path,required=True)
a=p.parse_args()
root=Path(__file__).resolve().parents[3]
rows=json.loads(a.goldens.read_text())['records'][:32]
def quote(s):return "'"+s.replace("'","''")+"'"
def execute(sql):
    process=subprocess.run([str(root/'build/release/duckdb'),'-unsigned','-json','-c',sql],text=True,capture_output=True,env=dict(os.environ,DATAZOO_DISABLE_TELEMETRY='1'))
    if process.returncode:raise RuntimeError(process.stderr)
    return json.loads(process.stdout)
values=','.join('('+str(i)+','+quote(r['a'])+','+quote(r['b'])+')' for i,r in enumerate(rows))
base="LOAD "+quote(str(root/'build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension'))+"; SET threads=4; SET anofox_tab_trace_level='warn'; SET anofox_tab_text_auto_download=false; "
query=base+"SET anofox_tab_text_match_model='bge-reranker-large'; SELECT id, text_match_score(a,b) AS score FROM (VALUES "+values+") t(id,a,b) ORDER BY id;"
plan=subprocess.run([str(root/'build/release/duckdb'),'-unsigned','-no-agent','-c',base+"EXPLAIN SELECT text_match_score('a','b');"],text=True,capture_output=True,env=dict(os.environ,DATAZOO_DISABLE_TELEMETRY='1'))
assert plan.returncode==0 and 'text_match_score' in plan.stdout,plan.stderr
assert 'loading pinned' not in plan.stderr, 'EXPLAIN performed model I/O'
actual=execute(query)
error=max(abs(r['score']-actual[i]['score']) for i,r in enumerate(rows))
# A distinct statement exercises explicit model selection, canonical alias and
# verified cached weights with external access disabled.
r=rows[0]
cached=execute(base+"SET enable_external_access=false; SELECT anofox_tab_text_match_score("+quote(r['a'])+","+quote(r['b'])+",'bge-reranker-large') AS score;")
cached_error=abs(cached[0]['score']-r['score'])
a.output.write_text(json.dumps({'pairs':len(rows),'max_score_error':error,'cached_external_access_disabled_error':cached_error,'limit':.001},indent=2)+'\n')
assert error<=.001 and cached_error<=.001,(error,cached_error)
