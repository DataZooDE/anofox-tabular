# /// script
# requires-python = ">=3.11"
# dependencies = ["tokenizers==0.23.3"]
# ///
"""Independent validation only; never generates or edits fixtures.

Run from the repository root: uv run tools/text_fixtures/check_tokenizer_parity.py
Offsets from the external tokenizer are characters; the gold is original UTF-8 bytes.
"""
import json
from pathlib import Path

from tokenizers import BertWordPieceTokenizer


def main():
    root = Path(__file__).resolve().parents[2]
    data = root / "test/data/text"
    tokenizer = BertWordPieceTokenizer(
        str(root / "tools/text_fixtures/sources/bert_multilingual_cased_vocab.txt"),
        lowercase=False,
        strip_accents=False,
    )
    stems = ("order_notes", "order_notes_heldout2")
    windows = {r["record_id"]: r for stem in stems
               for r in map(json.loads, (data / f"{stem}_windows.jsonl").open())}
    notes = [r for stem in stems for r in map(json.loads, (data / f"{stem}.jsonl").open())]
    checked = 0
    for note in notes:
        rid, text = note["record_id"], note["text"]
        encoded = tokenizer.encode(text, add_special_tokens=False)
        offsets = [(len(text[:a].encode("utf-8")), len(text[:b].encode("utf-8"))) for a, b in encoded.offsets]
        expected = windows[rid]
        assert len(encoded.ids) == expected["token_count"], (rid, len(encoded.ids), expected["token_count"])
        crossings = []
        for index, span in enumerate(note["spans"], 1):
            assert text.encode("utf-8")[span["start"]:span["end"]] == span["text"].encode("utf-8"), (rid, index)
            overlap = [i for i, (a, b) in enumerate(offsets) if a < span["end"] and b > span["start"]]
            assert overlap, (rid, index, "no overlapping token")
            lo, hi = min(overlap), max(overlap) + 1
            if any(lo < edge < hi for k in range(len(offsets) // 192 + 1) for edge in (192 + 192*k, 256 + 192*k)):
                crossings.append(dict(span_index=index, label=span["label"], start=span["start"], end=span["end"], token_start=lo, token_end=hi))
        assert crossings == expected["crossing_spans"], (rid, crossings, expected["crossing_spans"])
        assert len(crossings) == expected["crossing_span_count"], rid
        checked += 1
    assert checked == len(windows) == 660, checked
    print(f"Parity passed: {checked} token counts and crossing-span lists; original UTF-8 byte offsets verified.")


if __name__ == "__main__":
    main()
