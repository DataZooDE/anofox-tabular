import pytest
from scoring_rules import alias_link, alias_link_reasons, coverage, coverage_score, tokens, orthographic_similarity

@pytest.mark.parametrize('a,b,expected', [
    ('Aster Birch Cedar GmbH', 'ABC AG', 'visible_link'),
    ('The Aster Birch Cedar GmbH', 'ABC AG', 'visible_link'),
    ('XY GmbH', 'XY Gesellschaft mit beschränkter Haftung', 'visible_link'),
    ('XY AG', 'XY Aktiengesellschaft', 'visible_link'),
    ('XY OHG', 'XY offene Handelsgesellschaft', 'visible_link'),
    ('XY LLC', 'XY Limited Liability Company', 'visible_link'),
    ('Amberstone Pumps GmbH', 'Amberstone Valves AG', 'visible_link'),
    ('ABCDEFGHIJ GmbH', 'ABCDEFGHIK AG', 'visible_link'),
    ('ABCDEFGHX GmbH', 'ABCDEFGHY AG', 'no_visible_link'),
    ('Global Trading GmbH', 'Global Trading AG', 'no_visible_link'),
    ('GmbH', 'AG', 'no_visible_link'),
    ('', '', 'no_visible_link'),
    ('Aster GmbH', 'Cedar AG', 'no_visible_link'),
    ('2024 Aster GmbH', '2024 Cedar AG', 'no_visible_link'),
    ('Ａmberstone GmbH', 'Amberstone AG', 'visible_link'),
    ('Aster Birch GmbH', 'XABY AG', 'no_visible_link'),
])
def test_alias_definition_and_symmetry(a,b,expected):
    assert alias_link(a,b) == expected
    assert alias_link(b,a) == expected

def test_acronym_is_whole_token():
    assert 'acronym' in alias_link_reasons('Aster Birch Cedar', 'ABC')
    assert 'acronym' not in alias_link_reasons('Aster Birch Cedar', 'XABCY')

def test_orthographic_threshold_boundary():
    assert orthographic_similarity('abcdefghij','abcdefghik') == .9
    assert orthographic_similarity('abcdefghx','abcdefghy') < .9

@pytest.mark.parametrize('a,b', [
    ('DN-50 PN 16', 'DN50 16 bar'),
    ('0,6 m', '600mm'),
    ('35 x 50 x 7 mm', '35×50×7mm'),
    ('NPS 2 inch', 'DN50'),
])
def test_frozen_numeric_normalization(a,b):
    assert tokens(a) == tokens(b)

def test_coverage_omission_empty_sets_and_score():
    assert coverage('DN32', 'DN32 PN16 S1') == 1
    assert coverage('DN32 PN16 S1', 'DN32') == pytest.approx(1/3)
    assert coverage('', 'DN32') == 0
    assert coverage('DN32', '') == 0
    assert coverage(['dn:32','dn:32'], {'dn:32','pressure:16'}) == 1
    assert coverage_score(.8,'DN32','DN32 PN16',.5) == 1.3
    assert coverage_score(.8,'quantity 12','DN32 PN16',2) == .8
