import pytest

from runtime import entities


def test_byte_offsets_convert_to_characters():
    assert entities("李在北京", [dict(type="LOCATION", start_pos=6, end_pos=12, confidence=.9)]) == [
        dict(type="LOCATION", start=2, end=4, confidence=.9)]


@pytest.mark.parametrize("start,end", [(0, 20), (-1, 3), (3, 3), (1, 3)])
def test_invalid_byte_offsets_rejected(start, end):
    with pytest.raises((ValueError, UnicodeDecodeError)):
        entities("李", [dict(type="NAME", start_pos=start, end_pos=end, confidence=.9)])
