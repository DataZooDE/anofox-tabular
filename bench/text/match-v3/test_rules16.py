import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).parent))
from rules16 import address_evidence, address_conflicts, attributes, attribute_conflicts

def test_absent_unit_is_not_invented_from_house_number():
    a=address_evidence('High Street 159, S1 2HH, Sheffield, GB')
    b=address_evidence('High Street 159, Flat 59, S1 2HH, Sheffield, GB')
    assert a['house_number']=='159' and 'unit' not in a
    assert b['unit']=='59' and not address_conflicts(a,b)
    c=address_evidence('High Street 159, Flat 60, S1 2HH, Sheffield, GB')
    assert address_conflicts(b,c)==['unit']

def test_explicit_house_country_and_german_apartment():
    a=address_evidence('Hauptstraße 12, Wohnung 3, 10115, Berlin, DE')
    b=address_evidence('Hauptstraße 13, Wohnung 3, 10115, Berlin, DE')
    assert a['country']=='de' and address_conflicts(a,b)==['house_number']
    assert address_evidence('10 Main Street, Apt. 2, GB')['unit']=='2'

def test_material_spec_equivalence_and_conflict():
    a=attributes('GLRD 32mm PN16 FKM75')
    b=attributes('GLRD 32 MM PN 16 Viton75')
    assert not attribute_conflicts(a,b)
    assert attribute_conflicts(a,attributes('GLRD 45mm PN16 FKM75'))==['mm']
    assert attribute_conflicts(a,attributes('GLRD 32mm PN25 FKM75'))==['pn']
    assert 'rubber' in attribute_conflicts(a,attributes('GLRD 32mm PN16 NBR70'))
    assert attribute_conflicts(attributes('Valve DN20 1.4301'),attributes('Valve DN20 1.4571'))==['grade']

def test_missing_attribute_is_not_a_conflict_and_order_quantity_is_not_size():
    assert not attribute_conflicts(attributes('pump DN20'),attributes('pump'))
    assert not attributes('order 40 pieces')
    assert attributes('O-Rg 45X3mm NBR70')['mm']=={'45x3'}

def test_constrained_granite_is_not_rejected_for_lack_of_benefit():
    from select16 import constrained
    rows=[]
    for i,w in enumerate((0,.05,.1,.2,1.)):
        value=1-w*.001
        rows.append(dict(weights={'C':w,'ME':1-w},mean_auc=value,se=.001,repeat_auc=[value-.001,value,value+.001,value,value]))
    out=constrained(rows)
    assert out['selected']['weights']['C']>=.1
    assert out['minimum_c']==.1
    assert out['cost_vs_unconstrained_best']['delta']<=0

def test_five_percent_is_retained_when_ten_percent_cost_is_not_practically_equal():
    from select16 import constrained
    rows=[]
    for w,value in [(0,1),(.05,.999),(.1,.99),(1,.8)]:
        rows.append(dict(weights={'C':w,'ME':1-w},mean_auc=value,se=.0001,
                         repeat_auc=[value-.0001,value,value+.0001,value,value]))
    out=constrained(rows)
    assert out['minimum_c']==.05
    assert out['selected']['weights']=={'C':.05,'ME':.95}

def test_multi_value_spec_does_not_invent_a_certain_conflict():
    assert not attribute_conflicts(attributes('DN20 DN30'),attributes('DN40'))
