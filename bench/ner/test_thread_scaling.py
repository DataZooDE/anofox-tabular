"""Performance regression gate; explicitly opt in on an idle Linux host."""
import os
from pathlib import Path
import sys
import time

import pytest

from runtime import MODELS, extension_path
from thread_scaling import machine, measure


@pytest.mark.ner_scaling
@pytest.mark.parametrize("model", MODELS)
@pytest.mark.parametrize("layout", ["plain", "partitioned"])
def test_ner_throughput_scales_with_duckdb_threads(model, layout):
    if os.environ.get("ANOFOX_TEST_NER_SCALING") != "1":
        pytest.skip("Set ANOFOX_TEST_NER_SCALING=1 on an idle host to run the throughput gate")
    if sys.platform != "linux":
        pytest.skip("The >=1.5x throughput gate is for Linux")
    if machine()["physical_cores"] < 8:
        pytest.skip("Scaling gate requires at least eight affinity-available physical cores")
    try:
        extension_path()
    except FileNotFoundError as error:
        pytest.skip(str(error))
    assets = Path.home() / ".duckdb/extensions/anofox/ner" / model / "2"
    if not all((assets / name).is_file() for name in ("model.q8_0.safetensors", "vocab.txt", "config.json")):
        pytest.skip(f"Provision verified format-2 model files first: {assets}")
    directory = Path(os.environ.get("ANOFOX_NER_SCALING_RESULTS", Path.home() / ".cache/anofox-ner-bench/scaling"))
    directory = directory / f"{model}-{layout}-{time.time_ns()}"
    result = measure(model, directory, layout=layout)
    one, all_threads = (result["median_texts_per_second"][mode] for mode in ("one", "all"))
    assert result["speedup"] >= 1.5, (
        f"{model}/{layout}: all/one = {result['speedup']:.3f}x, expected >=1.5x; "
        f"one={one:.2f}, all={all_threads:.2f} texts/s; evidence: {directory}")
