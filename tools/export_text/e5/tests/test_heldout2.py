"""Synthetic-only protocol checks, executed before the one-shot run."""
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from heldout2 import floor_verdict, compare_vectors
from phase2_reference import records_from_rows


def test_floors_include_hf_failure_and_missing_cohort():
    def m(value):return {'materials':{'all':{'recall_at_10':value}},'vendors':{},'gleif':{}}
    v=floor_verdict({'hf':m(.7),'f32':m(.7),'q8':m(.69)}, {'floors':{'materials.all.recall_at_10':.8,'vendors.DE.recall_at_1':.98}})
    assert v['materials.all.recall_at_10']['hf_also_fails']
    assert not v['materials.all.recall_at_10']['backends']['q8']['passed']
    assert not v['vendors.DE.recall_at_1']['backends']['hf']['passed']
    assert v['vendors.DE.recall_at_1']['backends']['hf']['value'] is None


def test_exact_floor_passes_and_cosine_uses_normalized_vectors():
    m={'materials':{'all':{'recall_at_1':.48}},'vendors':{},'gleif':{}}
    assert floor_verdict({'hf':m,'f32':m,'q8':m},{'floors':{'materials.all.recall_at_1':.48}})['materials.all.recall_at_1']['backends']['f32']['passed']
    assert compare_vectors({'records':[{'record_id':'a','normalized':[1.,0.]}]}, {'records':[{'record_id':'a','normalized':[2.,0.]}]})==1


def test_feature_construction_is_shared_and_excludes_labels_identifiers():
    cat=[dict(material_no='M',canonical_en='steel',canonical_de='Stahl')]
    mat=[dict(record_id='R',description='screw',material_no='M',entity_id='secret')]
    ven=[dict(record_id='V',name='Company',street='Road',house_no='1',postal_code='123',city='City',vat='secret')]
    pairs=[dict(pair_id='P',legal_name='Legal',variant_name='Alias',lei='secret',pair_kind='rename',token_overlap='.5')]
    records,truth=records_from_rows(cat,mat,ven,pairs,[dict(record_id='V',entity_id='secret')])
    assert [r['text'] for r in records]==['steel | Stahl','screw','Company | Road | 1 | 123 | City','Legal','Alias']
    assert [r['kind'] for r in records]==['passage','query','passage','passage','passage']
    assert all(set(r)=={'record_id','text','kind'} for r in records)
