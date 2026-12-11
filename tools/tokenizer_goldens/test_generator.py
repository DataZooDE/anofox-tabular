# /// script
# requires-python = ">=3.11"
# dependencies = ["tokenizers==0.22.1", "huggingface-hub==0.36.0"]
# ///
"""Offline asset-publication regression tests: uv run this file."""

import importlib.util
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location(
    "gen_unigram", Path(__file__).with_name("gen_unigram.py")
)
gen = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gen)


class AssetPublicationTests(unittest.TestCase):
    def test_hash_failure_never_publishes_download(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "corpus.json").write_text(json.dumps(["a"]))
            source = root / "download.json"
            source.write_text('{"wrong":"model"}')
            with (
                patch.object(gen, "hf_hub_download", return_value=str(source)),
                patch.object(
                    sys,
                    "argv",
                    ["gen_unigram.py", "--output", str(root), "--benchmark-only"],
                ),
            ):
                with self.assertRaisesRegex(ValueError, "hash mismatch"):
                    gen.main()
            self.assertFalse(
                (root / "model-0.json").exists(),
                "unverified model remains visible to C++ tests",
            )
            self.assertFalse(list(root.glob("*.tmp")))

    def test_corrupt_cached_model_is_not_left_for_cpp_tests(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "corpus.json").write_text(json.dumps(["a"]))
            (root / "model-0.json").write_text('{"wrong":"cached model"}')
            with patch.object(
                sys,
                "argv",
                ["gen_unigram.py", "--output", str(root), "--benchmark-only"],
            ):
                with self.assertRaisesRegex(ValueError, "hash mismatch"):
                    gen.main()
            self.assertFalse((root / "model-0.json").exists())


if __name__ == "__main__":
    unittest.main()
