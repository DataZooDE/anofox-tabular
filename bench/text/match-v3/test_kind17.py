import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).parent))
from kind17 import head, product_phrase, conflict

def test_german_compound_heads_and_linking_elements():
    assert head('Kreiselpumpe DN40 PN16','DE')['head']=='pumpe'
    assert head('Pumpengehäuse DN40','DE')['head']=='gehäuse'
    assert head('Gleitringdichtung 32mm FKM75','DE')['head']=='dichtung'
    assert head('Dichtungsring 32mm','DE')['head']=='ring'
    assert head('Wellendichtung 32mm','DE')['head']=='dichtung'

def test_short_uppercase_and_attribute_order():
    assert head('KR-PUMPE VARO DN40 PN16 GG25','DE')['head']=='pumpe'
    assert head('PN16 GG25 DN40 VARO KR-Pumpe','DE')['head']=='pumpe'
    assert head('GLRD SILO 32mm FKM75','DE')['head']=='dichtung'
    assert 'dn' not in product_phrase('DN40 PN16 32mm 1.4301 NBR70 housing').split()

def test_english_head_not_prepositional_complement():
    assert head('pump housing DN40','EN')['head']=='housing'
    assert head('housing for pump DN40','EN')['head']=='housing'
    assert head('Pump module VARO DN40','EN')['head']=='module'

def test_abstain_when_no_product_text_and_combined_confidence():
    assert head('DN40 PN16 32mm 1.4301','DE')['head'] is None
    x=dict(head_similarity=.3,head_available=True,prototype_mismatch=True,prototype_margin=.1)
    assert conflict(x,dict(method='C_and',head_threshold=.5,margin=.05))
    assert not conflict(dict(x,prototype_margin=.01),dict(method='C_and',head_threshold=.5,margin=.05))
    assert conflict(x,dict(method='C_or_high',head_threshold=.5,margin=.05))

def test_unknown_heads_abstain_and_no_false_compound_suffix():
    assert head('unrecognisedword DN40','DE')['head'] is None
    assert head('randompumpe DN40','DE')['head'] is None
    assert head('Pumpengehäuse für Kreiselpumpe','DE')['head']=='gehäuse'

def test_strict_boundaries_and_no_conflict_for_missing_evidence():
    x=dict(head_similarity=.8,head_available=True,prototype_mismatch=True,prototype_margin=0.)
    assert not conflict(x,dict(method='C_and',head_threshold=.8,margin=0))
    assert not conflict(dict(x,head_available=False,head_similarity=0),dict(method='A',head_threshold=.8))
    assert not conflict(dict(x,head_similarity=.5,prototype_mismatch=False),dict(method='C_and',head_threshold=.8,margin=0))
