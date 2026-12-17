# text_match_v2: FAIL

Frozen commit: `3dc9a949d3f0c6a9a1af9c1c1291a74a9cea2b92`. One-shot fp32 evaluation; material retrieval is a diagnostic, not catalogue mapping.

| Floor | n | ggml | HF | Minimum | ggml pass | HF pass |
|---|---:|---:|---:|---:|---|---|
| vendor.all.auc | 1348 | 0.9958913244562996 | 0.9958913244562996 | 0.95 | True | True |
| vendor.DE.auc | 997 | 0.9992720626955364 | 0.9992720626955364 | 0.95 | True | True |
| vendor.EN.auc | 109 | 1.0 | 1.0 | 0.95 | True | True |
| vendor.other.auc | 242 | 0.9883663366336634 | 0.9883663366336634 | 0.95 | True | True |
| vendor.country:AT.auc | 5 | 1.0 | 1.0 | 0.95 | True | True |
| vendor.country:CH.auc | 39 | 0.9947089947089947 | 0.9947089947089947 | 0.95 | True | True |
| vendor.country:CZ.auc | 100 | 0.9631467044649185 | 0.9631467044649185 | 0.95 | True | True |
| vendor.country:DE.auc | 818 | 0.9996726891856507 | 0.9996726891856507 | 0.95 | True | True |
| vendor.country:GB.auc | 53 | 1.0 | 1.0 | 0.95 | True | True |
| vendor.country:IT.auc | 86 | 1.0 | 1.0 | 0.95 | True | True |
| vendor.country:PL.auc | 56 | 1.0 | 1.0 | 0.95 | True | True |
| vendor.country:US.auc | 45 | 1.0 | 1.0 | 0.95 | True | True |
| vendor.language:CS.auc | 100 | 0.9631467044649185 | 0.9631467044649185 | 0.95 | True | True |
| vendor.language:DE.auc | 997 | 0.9992720626955364 | 0.9992720626955364 | 0.95 | True | True |
| vendor.language:EN.auc | 109 | 1.0 | 1.0 | 0.95 | True | True |
| vendor.language:IT.auc | 86 | 1.0 | 1.0 | 0.95 | True | True |
| vendor.language:PL.auc | 56 | 1.0 | 1.0 | 0.95 | True | True |
| gleif.alias.auc | 104 | 0.8806306306306306 | 0.8806306306306306 | 0.95 | False | False |
| material.original.EN.top1 | 300 | 0.9933333333333333 | 0.9933333333333333 | 0.95 | True | True |
| material.original.DE.top1 | 300 | 0.9966666666666667 | 0.9966666666666667 | 0.95 | True | True |
| material.messy_specification.EN.top1 | 120 | 0.9416666666666667 | 0.9416666666666667 | 0.83 | True | True |
| material.messy_specification.DE.top1 | 120 | 0.9333333333333333 | 0.9333333333333333 | 0.85 | True | True |

## Cross-language diagnostics (not gated)

| Group | Direction | n | ggml top-1 | HF top-1 | Candidate recall@50 |
|---|---|---:|---:|---:|---:|
| original | EN→DE | 300 | 0.52 | 0.52 | 1.0 |
| original | DE→EN | 300 | 0.5333333333333333 | 0.5333333333333333 | 0.9766666666666667 |
| messy_specification | EN→DE | 120 | 0.5 | 0.5 | 0.9666666666666667 |
| messy_specification | DE→EN | 120 | 0.4166666666666667 | 0.4166666666666667 | 0.8916666666666667 |

Parity: True; max score error 7.068172223323455e-05; identical first hits 1680/1680; disallowed inversions 0.

GLEIF rename/all-pairs AUC, overlap counts, unavailable vendor cohorts, both backends and audit evidence are retained in report-v2.json. No historical gate or verdict is modified.

## Preparation incident

The first authorized attempt used stage `exam-v2-3dc9a94`, with preparation
starting at 2026-12-15 05:47:29.675336 UTC. It failed during that preparation,
before candidate generation or any HF/ggml score, with `KeyError: 'kind'`.
The failure occurred while reading `r['kind']` from component case rows in
`attach_groups()`. Source inputs had been read and hashed, but there was no
prepared input snapshot, candidate list, embedding, or score. The failed stage
is retained; its only run marker is the initial preparation attempt.

This was an input-wiring error, not a model or quality failure. Main's fixture
README (13cefe5, lines 81–87 and 596–607) and columns.csv document component
cases as label-only tuples. The separate specification truth file is keyed by
`record_id` and contains the kinds `reformatted`, `equivalent`, `omitted`, and
`extra_number`. A request belongs to `messy_specification` iff its ID occurs
in that audit file; all other requests belong to `original`.

The orchestrator authorized only this repair before any candidate or score
existed: add `--spec-truth`, join by `record_id`, reject unknown/duplicate IDs,
and preserve all model inputs, candidate construction, scoring, frozen floors,
and parity rules. The frozen gate is not edited, including its stale schema
annotation. Synthetic regression tests reproduce the missing-column failure.
No exam is rerun as part of the repair. A fresh stage requires a separate go.

Fix commit: pending the owner's commit at repair preparation time. The exam
provenance and final report append the exact committed repair ID and its diff;
preparation rejects uncommitted changes to the repair files.


Fix commit: `3ca73cb5ebd51be84bffaa163bf0111b2997cd92`.

```diff
commit 3ca73cb5ebd51be84bffaa163bf0111b2997cd92
Author:     Joachim Rosskopf <jr@data-zoo.de>
AuthorDate: Tue Dec 15 06:53:09 2026 +0100
Commit:     Joachim Rosskopf <jr@data-zoo.de>
CommitDate: Tue Dec 15 06:53:09 2026 +0100

    fix: read specification kinds from their own heldout4 file
    
    The exam stopped in preparation because the component cases carry no kind.
    Per the fixture README, a request belongs to the messy-specification group if
    it appears in the specification audit file. No candidate or score existed.

diff --git a/tools/export_text/bge_large/README.md b/tools/export_text/bge_large/README.md
index 634d122..68a19b8 100644
--- a/tools/export_text/bge_large/README.md
+++ b/tools/export_text/bge_large/README.md
@@ -120,14 +120,18 @@ following the owner's separate go. The committed `text_match_v2` object must mat
 the worktree exactly before any evaluation input is opened. Do not invoke this
 workflow while the reserved split is closed. Source files are explicitly named,
 never discovered by glob. `prepare` requires `--catalogue`, `--materials`,
-`--cases`, `--vendors`, `--truth`, `--hard`, `--gleif`, and `--directory`.
+`--cases`, `--spec-truth`, `--vendors`, `--truth`, `--hard`, `--gleif`, and `--directory`.
 Subsequent stages reuse that directory; `candidates` needs the E5 `--source`,
 `hf` the BGE `--source`, and `ggml` the fp32 `--assets`. Results are written to
 `report-v2.json` and `report-v2.md` in staging; no existing gate or historical report is overwritten.
 
-`cases.kind` supplies labels by `record_id`, never model text. The proposed gate
-lists accepted original/messy-specification spellings; unknown or duplicate cases
-fail closed. Same-language means `cross_language=false`; cross-language metrics
+`--cases` supplies label-only component tuples and has no `kind` column.
+`--spec-truth` supplies the separate specification audit, keyed by `record_id`.
+Requests present there are `messy_specification`; all other requests are `original`.
+The audit kinds are `reformatted`, `equivalent`, `omitted`, and `extra_number`;
+they never enter model text. Unknown or duplicate IDs fail closed. The frozen
+gate's schema annotation remains untouched; the orchestrator authorized this
+input-wiring correction after the first prepare attempt failed before inference. Same-language means `cross_language=false`; cross-language metrics
 are reported for each group and direction, with no cross-language floor. The
 candidate feed, E5 HF fp32 top-50 retrieval, pair encoding, maximum of both orders
 for identity pairs, and GLEIF negative reuse remain unchanged. No-match material
@@ -141,3 +145,11 @@ This is not a transitive tie bucket. Even a near tie may not change the first hi
 `gate_v2.py` is pure and tested with synthetic fixtures. The saved-heldout2 replay
 in `bench/text/match-v2-swap-rule-test.json` is **software-test evidence only**,
 with zero inference; it is not a new heldout2 verdict.
+
+
+The failed stage `exam-v2-3dc9a94` is retained. The next prepare must use a fresh
+stage and requires a separate go after the owner commits the repair. Preparation
+captures [the incident note](prepare-incident.md), the committed repair ID and its
+diff into provenance; both final report formats include them. Uncommitted repair
+files are rejected before exam input access. This repair does not rerun preparation
+or change the frozen gate, candidates, model inputs, scoring, or near-tie rule.
diff --git a/tools/export_text/bge_large/gate_v2.py b/tools/export_text/bge_large/gate_v2.py
index c5c8010..ce799da 100644
--- a/tools/export_text/bge_large/gate_v2.py
+++ b/tools/export_text/bge_large/gate_v2.py
@@ -4,12 +4,21 @@ from collections import defaultdict
 from quality import evaluate
 
 
-def attach_groups(materials,cases,kind_groups):
-    by_id={r['record_id']:r['kind'] for r in cases}
-    if len(by_id)!=len(cases) or set(by_id)!={r['record_id'] for r in materials}:
-        raise ValueError('Cases must match material IDs exactly, without duplicates')
-    if any(kind not in kind_groups for kind in by_id.values()):raise ValueError('Unknown cases.kind; do not infer group from text')
-    return [dict(r,material_group=kind_groups[by_id[r['record_id']]]) for r in materials]
+def attach_groups(materials,cases,spec_truth):
+    # Component cases have no kind column. The separate specification audit is
+    # a subset of request IDs; membership alone defines the messy group.
+    def ids(rows,name):
+        values=[r.get('record_id') for r in rows]
+        if any(not value for value in values) or len(set(values))!=len(values):
+            raise ValueError(name+' must have nonempty, unique record_id values')
+        return set(values)
+    requests=ids(materials,'Materials');case_ids=ids(cases,'Cases')
+    spec_ids=ids(spec_truth,'Specification truth')
+    if case_ids!=requests:raise ValueError('Cases must match material IDs exactly')
+    if not spec_ids<=requests:raise ValueError('Unknown specification request ID')
+    if any(r.get('kind') not in {'reformatted','equivalent','omitted','extra_number'} for r in spec_truth):
+        raise ValueError('Unknown specification kind')
+    return [dict(r,material_group='messy_specification' if r['record_id'] in spec_ids else 'original') for r in materials]
 
 
 def parity(rows,scores,score_limit=.001,swap_limit=.002):
diff --git a/tools/export_text/bge_large/once_v2.py b/tools/export_text/bge_large/once_v2.py
index 0be8276..798fce8 100644
--- a/tools/export_text/bge_large/once_v2.py
+++ b/tools/export_text/bge_large/once_v2.py
@@ -31,15 +31,26 @@ def frozen_gate(commit,authorized):
     return frozen
 
 
+def preparation_incident():
+    files=['tools/export_text/bge_large/'+name for name in
+           ('gate_v2.py','once_v2.py','tests/test_gate_v2.py','prepare-incident.md','README.md')]
+    subprocess.check_output(['git','ls-files','--error-unmatch','--',*files],cwd=ROOT,text=True)
+    subprocess.run(['git','diff','--quiet','HEAD','--',*files],cwd=ROOT,check=True)
+    commit=subprocess.check_output(['git','log','-1','--format=%H','--',files[0]],cwd=ROOT,text=True).strip()
+    return dict(note=Path(__file__).with_name('prepare-incident.md').read_text(),fix_commit=commit,
+                fix_diff=subprocess.check_output(['git','show','--format=fuller',commit,'--',*files],cwd=ROOT,text=True))
+
+
 def prepare(a,gate):
-    keys=('catalogue','materials','cases','vendors','truth','hard','gleif')
+    keys=('catalogue','materials','cases','spec_truth','vendors','truth','hard','gleif')
     for key in keys:
         path=getattr(a,key)
-        if path is None:raise ValueError('Missing explicit --'+key)
+        if path is None:raise ValueError('Missing explicit --'+key.replace('_','-'))
         if key!='catalogue' and gate['split'] not in path.name:raise ValueError('Wrong split filename')
         if key=='catalogue' and path.name!='materials_catalogue.csv':raise ValueError('Only shared unlabelled catalogue allowed')
+    incident=preparation_incident()
     a.directory.mkdir(parents=True,exist_ok=True)
-    plan=dict(gate=gate,freeze_commit=a.freeze_commit,files={key:sha(getattr(a,key)) for key in keys})
+    plan=dict(gate=gate,freeze_commit=a.freeze_commit,preparation_incident=incident,files={key:sha(getattr(a,key)) for key in keys})
     store=Checkpoints(a.directory,'prepare',plan)
     if (a.directory/'inputs.json').exists():raise FileExistsError('Use the saved prepared inputs')
     data={}
@@ -47,12 +58,13 @@ def prepare(a,gate):
         with getattr(a,key).open(newline='') as f:data[key]=list(csv.DictReader(f))
     for key in ('materials','vendors','hard','gleif'):
         if not data[key] or any(r['split']!=gate['split'] for r in data[key]):raise ValueError('Wrong row split: '+key)
-    data['materials']=attach_groups(data['materials'],data['cases'],gate['material']['kind_groups'])
+    data['materials']=attach_groups(data['materials'],data['cases'],data['spec_truth'])
     pairs=identity_pairs(data['vendors'],data['truth'],data['hard'],data['gleif']);enrich_vendors(pairs,data['vendors'])
     atomic_json(a.directory/'inputs.json',dict(split=gate['split'],catalogue=data['catalogue'],materials=data['materials'],identity_pairs=pairs,
         embedding_feed=embedding_feed(data['catalogue'],data['materials'],data['vendors'],data['gleif']),
         gleif_zero_overlap_counts=overlap_counts(data['gleif']),no_match_materials=sum(not r['material_no'] for r in data['materials'])))
-    atomic_json(a.directory/'provenance.json',plan);store.close()
+    atomic_json(a.directory/'provenance.json',plan)
+    atomic_json(a.directory/'preparation-incident.json',incident);store.close()
 
 
 def ggml(a,gate):
@@ -79,12 +91,13 @@ def report(a,gate):
     if inputs['split']!=gate['split'] or hf['split']!=gate['split']:raise ValueError('Wrong split')
     if [r['id'] for r in hf['records']]!=[r['id'] for r in actual['records']]:raise ValueError('Incomplete/mismatched output')
     scores=[r['score'] for r in actual['records']];reference=[r['score'] for r in hf['records']]
+    incident=json.loads((a.directory/'provenance.json').read_text()).get('preparation_incident')
     quality=assess_v2(hf['records'],scores,gate);oracle=assess_v2(hf['records'],reference,gate)
     comparison=parity(hf['records'],scores,gate['parity']['max_score_error'],gate['parity']['max_hf_score_gap_for_swaps'])
     result=dict(gate='text_match_v2',split=gate['split'],freeze_commit=a.freeze_commit,proposed_gate=gate,
         ggml=quality,hf=oracle,parity=comparison,passed=quality['all_gates_pass'] and comparison['passed'],
         zero_overlap_counts=inputs['gleif_zero_overlap_counts'],no_match_materials_excluded=inputs['no_match_materials'],
-        provenance=json.loads((a.directory/'provenance.json').read_text()),
+        provenance=json.loads((a.directory/'provenance.json').read_text()),preparation_incident=incident,
         native_execution=json.loads((a.directory/'ggml.exit.json').read_text()),
         attempts={name:[json.loads(line) for line in (a.directory/(name+'.attempts.jsonl')).read_text().splitlines()] for name in ('prepare','e5','hf-bge','ggml')},
         start_markers={name:json.loads((a.directory/(name+'.started')).read_text()) for name in ('prepare','e5','hf-bge','ggml')},
@@ -105,6 +118,9 @@ def report(a,gate):
             lines.append(f"| {group} | {direction} | {m.get('n',0)} | {m.get('top1')} | {h.get('top1')} | {m.get('candidate_recall')} |")
     lines+=['',f"Parity: {comparison['passed']}; max score error {comparison['max_score_error']}; identical first hits {comparison['identical_first_hits']}/{comparison['queries']}; disallowed inversions {len(comparison['disallowed_inversions'])}.",
         '', 'GLEIF rename/all-pairs AUC, overlap counts, unavailable vendor cohorts, both backends and audit evidence are retained in report-v2.json. No historical gate or verdict is modified.']
+    if incident:
+        lines+=['','## Preparation incident','',incident['note'],'',
+                'Fix commit: `'+incident['fix_commit']+'`.','', '```diff',incident['fix_diff'],'```']
     (a.directory/'report-v2.md').write_text('\n'.join(lines)+'\n')
     # Do not modify the original gate or any historic report.
     print(json.dumps(dict(passed=result['passed'],parity=comparison,failed=[g for g in quality['gates'] if not g['passed']]),indent=2))
@@ -113,7 +129,7 @@ def report(a,gate):
 def main():
     p=argparse.ArgumentParser();p.add_argument('action',choices=['prepare','candidates','hf','ggml','report']);p.add_argument('--directory',type=Path,required=True)
     p.add_argument('--freeze-commit',required=True);p.add_argument('--authorize-once',action='store_true',help='Only after separate owner go')
-    for key in ('catalogue','materials','cases','vendors','truth','hard','gleif','source','assets'):p.add_argument('--'+key,type=Path)
+    for key in ('catalogue','materials','cases','spec_truth','vendors','truth','hard','gleif','source','assets'):p.add_argument('--'+key.replace('_','-'),type=Path)
     a=p.parse_args();gate=frozen_gate(a.freeze_commit,a.authorize_once)
     a.freeze_commit=subprocess.check_output(['git','rev-parse','--verify',a.freeze_commit+'^{commit}'],cwd=ROOT,text=True).strip()
     if a.action=='prepare':prepare(a,gate);return
diff --git a/tools/export_text/bge_large/prepare-incident.md b/tools/export_text/bge_large/prepare-incident.md
new file mode 100644
index 0000000..46ab3d4
--- /dev/null
+++ b/tools/export_text/bge_large/prepare-incident.md
@@ -0,0 +1,25 @@
+The first authorized attempt used stage `exam-v2-3dc9a94`, with preparation
+starting at 2026-12-15 05:47:29.675336 UTC. It failed during that preparation,
+before candidate generation or any HF/ggml score, with `KeyError: 'kind'`.
+The failure occurred while reading `r['kind']` from component case rows in
+`attach_groups()`. Source inputs had been read and hashed, but there was no
+prepared input snapshot, candidate list, embedding, or score. The failed stage
+is retained; its only run marker is the initial preparation attempt.
+
+This was an input-wiring error, not a model or quality failure. Main's fixture
+README (13cefe5, lines 81–87 and 596–607) and columns.csv document component
+cases as label-only tuples. The separate specification truth file is keyed by
+`record_id` and contains the kinds `reformatted`, `equivalent`, `omitted`, and
+`extra_number`. A request belongs to `messy_specification` iff its ID occurs
+in that audit file; all other requests belong to `original`.
+
+The orchestrator authorized only this repair before any candidate or score
+existed: add `--spec-truth`, join by `record_id`, reject unknown/duplicate IDs,
+and preserve all model inputs, candidate construction, scoring, frozen floors,
+and parity rules. The frozen gate is not edited, including its stale schema
+annotation. Synthetic regression tests reproduce the missing-column failure.
+No exam is rerun as part of the repair. A fresh stage requires a separate go.
+
+Fix commit: pending the owner's commit at repair preparation time. The exam
+provenance and final report append the exact committed repair ID and its diff;
+preparation rejects uncommitted changes to the repair files.
diff --git a/tools/export_text/bge_large/tests/test_gate_v2.py b/tools/export_text/bge_large/tests/test_gate_v2.py
index 4423465..f3d6376 100644
--- a/tools/export_text/bge_large/tests/test_gate_v2.py
+++ b/tools/export_text/bge_large/tests/test_gate_v2.py
@@ -22,10 +22,10 @@ def test_swap_rule_inversions_and_first_hit():
 
 def test_cases_are_labels_only_and_unknown_kind_rejected():
     source=[dict(record_id='a',description='unchanged'),dict(record_id='b',description='also unchanged')]
-    result=attach_groups(source,[dict(record_id='b',kind='messy_specification'),dict(record_id='a',kind='original')],{'original':'original','messy_specification':'messy_specification'})
+    result=attach_groups(source,[dict(record_id='b'),dict(record_id='a')],[dict(record_id='b',kind='equivalent')])
     assert result[1]['material_group']=='messy_specification'
     assert result[1]['description']=='also unchanged' and 'material_group' not in source[1]
-    with pytest.raises(ValueError):attach_groups(source,[dict(record_id='a',kind='unknown')],{})
+    with pytest.raises(ValueError):attach_groups(source,[dict(record_id='a'),dict(record_id='b')],[dict(record_id='b',kind='unknown')])
 
 
 def test_same_language_only_and_cross_is_report_only():
@@ -109,7 +109,7 @@ def test_future_report_uses_saved_outputs_and_does_not_edit_gates(tmp_path):
     for name,value in {'inputs.json':dict(split='synthetic',gleif_zero_overlap_counts={},no_match_materials=0),
                        'hf.json':dict(split='synthetic',records=data),
                        'ggml.json':dict(records=[dict(id=r['id'],score=r['score']) for r in data]),
-                       'provenance.json':{},'ggml.exit.json':{},'pairs.json':{},'e5-rankings.json':{}}.items():
+                       'provenance.json':{'preparation_incident':{'note':'Synthetic preparation incident; no scores existed.','fix_commit':'synthetic-fix-commit','fix_diff':'synthetic repair diff'}},'ggml.exit.json':{},'pairs.json':{},'e5-rankings.json':{}}.items():
         (tmp_path/name).write_text(json.dumps(value))
     (tmp_path/'e5-vectors.npy').write_bytes(b'synthetic')
     for name in ('prepare','e5','hf-bge','ggml'):
@@ -118,4 +118,53 @@ def test_future_report_uses_saved_outputs_and_does_not_edit_gates(tmp_path):
     report(SimpleNamespace(directory=tmp_path,freeze_commit='synthetic-test'),gate)
     assert json.loads((tmp_path/'report-v2.json').read_text())['passed']
     assert 'Cross-language diagnostics (not gated)' in (tmp_path/'report-v2.md').read_text()
+    assert 'synthetic-fix-commit' in (tmp_path/'report-v2.md').read_text()
+    assert 'synthetic repair diff' in (tmp_path/'report-v2.md').read_text()
+    assert json.loads((tmp_path/'report-v2.json').read_text())['preparation_incident']['fix_commit']=='synthetic-fix-commit'
     assert gate_path.read_bytes()==before
+
+def test_component_cases_without_kind_use_spec_truth_membership():
+    materials=[dict(record_id='a',description='original'),dict(record_id='b',description='messy')]
+    cases=[dict(record_id='a',dimension='DN50'),dict(record_id='b',dimension='DN50')]
+    result=attach_groups(materials,cases,[dict(record_id='b',kind='reformatted')])
+    assert [r['material_group'] for r in result]==['original','messy_specification']
+    assert [{k:v for k,v in r.items() if k!='material_group'} for r in result]==materials
+    assert all('kind' not in r and 'dimension' not in r for r in result)
+
+
+@pytest.mark.parametrize('bad',[['unknown'],['a','a']])
+def test_spec_truth_unknown_or_duplicate_ids_fail_closed(bad):
+    with pytest.raises(ValueError):
+        attach_groups([dict(record_id='a')],[dict(record_id='a')],
+                      [dict(record_id=i,kind='equivalent') for i in bad])
+
+def test_prepare_cli_joins_separate_spec_truth_without_case_kind(tmp_path,monkeypatch):
+    import csv,json
+    import once_v2
+    data={
+        'catalogue':[dict(material_no='M1',canonical_en='steel',canonical_de='Stahl')],
+        'materials':[dict(record_id=i,description='unchanged '+i,language='EN',material_no='M1',cross_language='false',split='synthetic') for i in ('a','b')],
+        'cases':[dict(record_id=i,dimension='DN50') for i in ('a','b')],
+        'spec_truth':[dict(record_id='b',kind='omitted')],
+        'vendors':[dict(record_id=i,name='Company '+i,street='Street',house_no='1',postal_code='12345',city='City',country='DE',split='synthetic') for i in ('v1','v2')],
+        'truth':[dict(record_id=i,entity_id=i) for i in ('v1','v2')],
+        'hard':[dict(group_id='g',entity_id='v1',split='synthetic')],
+        'gleif':[dict(pair_id='g1',legal_name='Company',variant_name='Company AG',is_match='true',is_rename='false',split='synthetic')],
+    }
+    args=['once_v2.py','prepare','--directory',str(tmp_path/'stage'),'--freeze-commit','3dc9a94','--authorize-once']
+    for key,rows in data.items():
+        path=tmp_path/('materials_catalogue.csv' if key=='catalogue' else key+'_synthetic.csv')
+        with path.open('w',newline='') as f:
+            writer=csv.DictWriter(f,fieldnames=list(rows[0]));writer.writeheader();writer.writerows(rows)
+        args.extend(['--'+key.replace('_','-'),str(path)])
+    monkeypatch.setattr(once_v2,'frozen_gate',lambda *args:{'split':'synthetic'})
+    monkeypatch.setattr(once_v2,'preparation_incident',lambda:dict(note='synthetic',fix_commit='synthetic-commit',fix_diff='synthetic diff'))
+    monkeypatch.setattr(sys,'argv',args)
+    once_v2.main()
+    result=json.loads((tmp_path/'stage/inputs.json').read_text())
+    assert [r['material_group'] for r in result['materials']]==['original','messy_specification']
+    assert [r['text'] for r in result['embedding_feed'] if r['record_id'].startswith('mat:')]==['unchanged a','unchanged b']
+    provenance=json.loads((tmp_path/'stage/provenance.json').read_text())
+    assert 'spec_truth' in provenance['files']
+    assert provenance['preparation_incident']['fix_commit']=='synthetic-commit'
+    assert not (tmp_path/'stage/e5.started').exists() and not (tmp_path/'stage/hf-bge.started').exists()

```
