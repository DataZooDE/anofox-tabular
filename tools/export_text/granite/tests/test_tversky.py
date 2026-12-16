import itertools
import pytest
from scoring_rules import tversky, tversky_score, coverage, agreement

@pytest.mark.parametrize('beta',[0,.25,.5,.75,1])
def test_empty_and_disjoint(beta):
    assert tversky(set(),set(),beta)==0
    assert tversky(set(),{'dn:50'},beta)==0
    assert tversky({'dn:50'},set(),beta)==0
    assert tversky({'dn:50'},{'dn:80'},beta)==0

def test_endpoints_exhaustive_small_sets():
    values=('dn:50','pressure:16','code:s:1')
    sets=[{v for i,v in enumerate(values) if bits & (1<<i)} for bits in range(8)]
    for q,c in itertools.product(sets,repeat=2):
        assert tversky(q,c,0)==coverage(q,c)
        assert tversky(q,c,1)==agreement(q,c,'jaccard')

def test_asymmetric_missing_and_extra_tokens():
    assert tversky({'a','b'},{'a','c','d'},.5)==pytest.approx(1/3)
    assert tversky({'a','c','d'},{'a','b'},.5)==pytest.approx(1/3.5)
    assert tversky(['a','a'],['a','b'],.5)==pytest.approx(2/3)

def test_middle_and_monotonicity():
    scores=[tversky('DN32','DN32 PN16 S1',b) for b in (0,.25,.5,.75,1)]
    assert scores==sorted(scores,reverse=True)
    assert scores==pytest.approx([1,2/3,.5,.4,1/3])

def test_normalization_and_final_score():
    assert tversky('DN-50 PN 16','DN50 16bar',.5)==1
    assert tversky('0,6 m','600mm',.75)==1
    assert tversky_score(.8,'DN32','DN32 PN16 S1',.5,.5)==1.05
    assert tversky_score(.8,'quantity 12','DN32',.5,1)==.8

@pytest.mark.parametrize('beta',[-.1,float('inf'),float('-inf'),float('nan')])
def test_invalid_beta(beta):
    with pytest.raises(ValueError):tversky('DN32','DN32',beta)
