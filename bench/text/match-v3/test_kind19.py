from kind19 import residual, decide

def test_guard():
    for a,b in [('Pumpengehäuse','Gehäuse'),('Rep.-Satz','Reparatursatz'),('Pumpe kpl.','Pumpe komplett'),('Fitting BORA DN20 MUFFE','DN20 MUFFE BORA Fitting'),('Spare pump mod','Sapre pump mod'),('ERS-Pumpmod','ESR-Pumpmod')]:
        assert not decide(a,b)['rules']
    for a,b in [('Pumpengehäuse VARO DN50 PN16 GG25','KR-Pumpe VARO DN50 PN16 GG25'),('ERS-Pumpmod VARO','KR-Pumpe VARO')]:
        assert decide(a,b)['rules']

def test_uppercase_and_unknown():
    assert not decide('PUMPE DN50','pumpe DN50')['rules']
    assert not decide('unbekannt','unknown')['rules']
    assert not decide('Gehäuse','Pumpengehäuse')['rules']
