"""Check that the scaling evidence counts real work and concurrent wait correctly."""
import json

import duckdb
import pytest

from thread_scaling import ROWS, query, summarize_trace


@pytest.mark.parametrize("layout", ["plain", "partitioned"])
def test_query_visits_every_input_exactly_once(layout):
    with duckdb.connect() as connection:
        connection.execute("CREATE MACRO pii_detect(text) AS text")
        connection.execute(f"CREATE TABLE scaling_texts AS SELECT i id, i::VARCHAR text FROM range({ROWS}) t(i)")
        output = sorted(connection.execute(query(layout)).fetchall())
        assert output == [(i, str(i)) for i in range(ROWS)]


@pytest.mark.parametrize("second_start,second_wait,expected_peak", [(10, 15, 2), (30, 0, 1)])
def test_trace_excludes_warmup_and_measures_overlap(tmp_path, second_start, second_wait, expected_peak):
    events = [
        dict(event="tokenize", worker=1, start_us=0, elapsed_us=5),
        dict(event="executor", worker=1, start_us=5, wait_us=0, execute_us=20,
             batch=32, tokens=32, valid_tokens=512, threads=16, compiles=1),
        dict(event="executor", worker=2, start_us=second_start, wait_us=second_wait, execute_us=30,
             batch=8, tokens=32, valid_tokens=128, threads=16, compiles=1),
    ]
    records = "\n".join("anofox_ner_profile " + json.dumps(event) for event in events)
    records += "\n[ggml] compute                     3.2 ms"
    path = tmp_path / "trace.log"
    path.write_text(records + "\nanofox_ner_profile BEGIN_MEASURE\n" + records +
                    "\nanofox_ner_profile END_MEASURE\n" + records)
    result = summarize_trace(path)
    assert result["calls"] == 2
    assert result["compiles"] == 2
    assert result["adapter_phase_seconds"] == {"compute": 0.0032}
    assert result["workers"] == 2
    assert result["peak_callers"] == expected_peak
    assert result["windows"] == 40
    assert result["full_batch_calls"] == 1
    assert result["executor_seconds"] == 50 / 1e6
    assert result["wait_seconds"] == second_wait / 1e6
    assert result["tokenization_seconds"] == 5 / 1e6
    assert result["token_slot_utilization"] == 0.5


def test_missing_instrumentation_is_an_error(tmp_path):
    path = tmp_path / "trace.log"
    path.write_text("anofox_ner_profile BEGIN_MEASURE\nanofox_ner_profile END_MEASURE\n")
    with pytest.raises(RuntimeError, match="No NER profiling events"):
        summarize_trace(path)
