"""Prepare heldout2 only after the recorded validation precision decision."""
import argparse
import csv
import json
from pathlib import Path
from assessment import frozen_floors,enrich_vendors
from pair_inputs import identity_pairs,embedding_feed,overlap_counts
from reference import write,sha

def main():
    p=argparse.ArgumentParser()
    for key in ('catalogue','materials','vendors','truth','hard','gleif','decision','output'):p.add_argument('--'+key,type=Path,required=True)
    a=p.parse_args();frozen_floors()
    decision=json.loads(a.decision.read_text())
    assert decision['split']=='validation' and not decision['heldout2_accessed']
    assert decision['decision']=='fp32' or (decision['accepted'] and decision['parity_pass'] and decision['all_gates_pass'])
    # Refuse to replace an input snapshot. Reusing the saved snapshot requires no
    # further reads from the source split and never alters candidates or labels.
    a.output.mkdir(parents=True,exist_ok=True)
    with (a.output/'prepare.started').open('x') as marker:marker.write(sha(a.decision)+'\n')
    data={}
    for key in ('catalogue','materials','vendors','truth','hard','gleif'):
        assert 'heldout3' not in str(getattr(a,key)), 'heldout3 access is forbidden'
        if key!='catalogue':assert 'heldout2' in getattr(a,key).name
        with getattr(a,key).open(newline='') as f:data[key]=list(csv.DictReader(f))
    for key in ('materials','vendors','hard','gleif'):
        assert data[key] and all(r['split']=='heldout2' for r in data[key]),key
    vendor_ids={r['record_id'] for r in data['vendors']}
    assert vendor_ids<={r['record_id'] for r in data['truth']}
    # Truth is keyed; no entity information enters model texts.
    pairs=identity_pairs(data['vendors'],data['truth'],data['hard'],data['gleif'])
    enrich_vendors(pairs,data['vendors'])
    feed=embedding_feed(data['catalogue'],data['materials'],data['vendors'],data['gleif'])
    write(a.output/'inputs.json',dict(split='heldout2',catalogue=data['catalogue'],materials=data['materials'],
        identity_pairs=pairs,embedding_feed=feed,gleif_zero_overlap_counts=overlap_counts(data['gleif']),
        vendor_records=len(data['vendors']),no_match_materials=sum(not r['material_no'] for r in data['materials'])))
    write(a.output/'provenance.json',dict(split='heldout2',freeze_commit='195f67e',decision_sha256=sha(a.decision),
        files={getattr(a,key).name:sha(getattr(a,key)) for key in ('catalogue','materials','vendors','truth','hard','gleif')},
        identity_pairs=len(pairs),embedding_records=len(feed)))
    print('Prepared heldout2:',len(pairs),'identity pairs;',len(feed),'embedding records',flush=True)
if __name__=='__main__':main()
