#!/usr/bin/env python3
"""Add BIO entity agreement to the C++ lowering result without changing the oracle."""
import argparse
import json
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import numpy as np
from common import CACHE, MODELS, write_json
from check import agreement


def report(name):
    directory = CACHE / name
    result = json.loads((directory / "lower_result.json").read_text())
    raw = result.pop("records")
    if result["status"] == "ok":
        refs = json.loads((directory / "lower_inputs.json").read_text())
        records = refs["records"]
        if [r["id"] for r in raw] != [r["id"] for r in records]:
            raise ValueError("Missing or reordered golden cases")
        logits = [np.array(r["logits"], np.float32).reshape(r["shape"]) for r in raw]
        labels = {int(k): v for k, v in refs["id2label"].items()}
        for field in ("quantized_logits", "fp32_logits"):
            references = [np.array(r[field], np.float32) for r in records]
            result["vs_" + field] = agreement(references, logits, records, labels)
            for subset, selection in [("goldens", slice(0, refs["golden_sentences"])),
                                      ("wikiann", slice(refs["golden_sentences"], None))]:
                result.setdefault(subset, {})["vs_" + field] = agreement(
                    references[selection], logits[selection], records[selection], labels)
        result["label_gate_pass"] = result["vs_fp32_logits"]["label_agreement"] >= .995
    write_json(directory / "lower_summary.json", result)
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--model", choices=MODELS, required=True)
    report(parser.parse_args().model)
