"""Summarize measured results, frozen gates, q8 agreement and window coverage."""
import argparse
import json
from pathlib import Path
from reference import write, sha
from score import keys

def main():
    p=argparse.ArgumentParser();p.add_argument('--root',type=Path,required=True);p.add_argument('--notes',type=Path,required=True);p.add_argument('--gates',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    p.add_argument('--before-rule',type=Path)
    a=p.parse_args();rows=[json.loads(s) for s in a.notes.read_text().splitlines()];notes={r['record_id']:r for r in rows}
    metrics={name:json.loads((a.root/(name+'-metrics.json')).read_text()) for name in ['pytorch','ggml-f32','ggml-q8']}
    gates=json.loads(a.gates.read_text())['text_extract'];verdict={};agreement={}
    end_to_end = {}
    for split in ['validation','heldout']:
        oracle = {r['record_id']:{keys(s) for s in r['spans']} for r in json.loads((a.root/split/'predictions.json').read_text())}
        actual = {r['record_id']:{keys(s) for s in r['spans']} for r in json.loads((a.root/(split+'-f32.json')).read_text())}
        if actual != oracle:raise ValueError('fp32 end-to-end decoded spans differ after window merging: '+split)
        end_to_end[split] = dict(identical_notes=len(oracle),identical_spans=sum(len(s) for s in oracle.values()))
    def f1(backend,lang):return next(r['f1'] for r in metrics[backend]['metrics'] if r['split']=='heldout' and r['cohort']=='all' and r['label']=='all' and r['kind']=='exact' and r['language']==lang)
    def pred(name):return {r['record_id']:{keys(s) for s in r['spans']} for r in json.loads((a.root/('heldout-'+name+'.json')).read_text())}
    fp32,q8=pred('f32'),pred('q8')
    for lang in ['all','EN','DE']:
        shared=nfp=nq=0
        for rid,ss in fp32.items():
            if lang!='all' and notes[rid]['language']!=lang:continue
            shared+=len(ss & q8[rid]);nfp+=len(ss);nq+=len(q8[rid])
        agreement[lang]=dict(shared=shared,fp32=nfp,q8=nq,precision=shared/nq if nq else 0,recall=shared/nfp if nfp else 0,agreement=min(shared/nq,shared/nfp) if nq and nfp else 0)
        if lang=='all':continue
        verdict[lang]=dict(floor=gates['exact_f1_min'][lang],fp32=f1('ggml-f32',lang),q8=f1('ggml-q8',lang),f1_drop=f1('ggml-f32',lang)-f1('ggml-q8',lang))
        verdict[lang]['fp32_pass']=verdict[lang]['fp32']>=verdict[lang]['floor']
        verdict[lang]['q8_pass']=verdict[lang]['q8']>=verdict[lang]['floor'] and verdict[lang]['f1_drop']<=.01 and agreement['all']['agreement']>=.98
    crossing={};prediction=pred('f32')
    for split in ['validation','heldout']:
        records=json.loads((a.root/split/'goldens.json').read_text())['records']
        total=covered=matched=0
        for r in records:
            spans=notes[r['record_id']]['spans'];windows=r['windows']
            cuts={w['byte_offset']+len(w['text'].encode()) for w in windows[:-1]}
            for s in spans:
                if any(s['start']<cut<s['end'] for cut in cuts):
                    total+=1
                    covered+=any(w['byte_offset']<=s['start'] and w['byte_offset']+len(w['text'].encode())>=s['end'] for w in windows)
                    if split=='heldout':matched+=keys(s) in prediction[r['record_id']]
        crossing[split]=dict(crosses_gliner_window_end=total,fully_covered_by_overlap=covered,fp32_exact_matches=matched if split=='heldout' else None)
    fixture_crossings = {}
    sidecar = [json.loads(s) for s in (a.notes.parent/'order_notes_windows.jsonl').read_text().splitlines()]
    sidecar_by_id = {r['record_id']:r for r in sidecar}
    for backend in ['pytorch','f32','q8']:
        predictions = {}
        for split in ['validation','heldout']:
            path = a.root/split/'predictions.json' if backend=='pytorch' else a.root/(split+'-'+backend+'.json')
            predictions.update({r['record_id']:{keys(s) for s in r['spans']} for r in json.loads(path.read_text())})
        fixture_crossings[backend] = {}
        for split in ['validation','heldout']:
            spans = [(r['record_id'],s) for r in sidecar if r['split']==split for s in r['crossing_spans']]
            ends = [(rid,s) for rid,s in spans if any(s['token_start'] < cut < s['token_end'] for cut in range(256,sidecar_by_id[rid]['token_count'],192))]
            fixture_crossings[backend][split] = dict(all_crossing=len(spans),all_crossing_exact=sum(keys(s) in predictions[rid] for rid,s in spans),actual_window_end_crossing=len(ends),actual_window_end_exact=sum(keys(s) in predictions[rid] for rid,s in ends))
    result=dict(fp32_end_to_end=end_to_end,fixture_wordpiece_crossings=fixture_crossings,gates=verdict,q8_agreement=agreement,q8_shippable=all(v['q8_pass'] for v in verdict.values()),fp32_pass=all(v['fp32_pass'] for v in verdict.values()),crossing=crossing)
    if a.before_rule:
        result['evaluation']='after frozen unit-period rule'
        result['before_rule']=json.loads((a.before_rule/'verdict.json').read_text())
        result['rule_protocol_sha256']=sha(a.output.parent/'rule-protocol.json')
    write(a.output,result)
    print(json.dumps(result,indent=2))
if __name__=='__main__':main()
