from corpus import bio_spans
from metrics import evaluate, overlap_count


def test_unicode_bio_and_unsupported_date():
    assert bio_spans(["李", "北京", "today", "Jean", "Dupont", "Jane"],
                     ["B-PER", "B-LOC", "B-DATE", "I-PER", "I-PER", "B-PER"]) == [
        {"type": "NAME", "start": 0, "end": 1}, {"type": "LOCATION", "start": 2, "end": 4},
        {"type": "NAME", "start": 11, "end": 22}, {"type": "NAME", "start": 23, "end": 27}]


def entity(start, end, kind="NAME"):
    return dict(start=start, end=end, type=kind)


def test_overlap_uses_maximum_matching_and_type():
    assert overlap_count([entity(0, 2), entity(3, 5)], [entity(0, 5), entity(0, 2)]) == 2
    assert overlap_count([entity(0, 2)], [entity(0, 2), entity(0, 2)]) == 1
    assert overlap_count([entity(0, 2)], [entity(2, 4), entity(0, 2, "LOCATION")]) == 0


def test_micro_scores():
    rows = [dict(language="en", dataset="test", gold=[entity(0, 2), entity(3, 5)])]
    score = evaluate(rows, [[entity(0, 2), entity(3, 4), entity(8, 9)]])["overall"]
    assert score["precision"] == 1 / 3
    assert score["recall"] == .5
    assert score["f1"] == .4
    assert score["overlap_f1"] == .8
