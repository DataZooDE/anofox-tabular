import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from score import count_matches, weaknesses

def span(a,b,label='x'):return dict(start=a,end=b,label=label)
def test_relaxed_matching_is_one_to_one():
    assert count_matches([span(0,6),span(1,7)],[span(0,7)],True)==1
    assert count_matches([span(0,6),span(1,7)],[span(0,7)],False)==0
    assert count_matches([span(0,7,'other')],[span(0,7)],True)==0

def test_relaxed_matching_uses_augmenting_paths():
    # First prediction can match either, second only the first.
    assert count_matches([span(0,10),span(0,5)],[span(0,6),span(4,10)],True)==2

def test_unit_slice_uses_context_but_preserves_gold_boundary():
    # Held-out annotates Stk without its following sentence period.
    gold=dict(label='unit',start=2,end=5,text='Stk')
    row=dict(record_id='example',split='heldout',language='DE',text='3 Stk.',spans=[gold])
    result=weaknesses([row],{'example':[dict(label='unit',start=2,end=6)]})
    assert result['german_Stk']['expected']==1
    assert result['german_Stk']['exact']==0
    assert result['german_Stk']['relaxed']==1
    assert result['german_St']['expected']==0
