"""
NER download opt-out (#110) and the ggml v2 artifact/cache contract.

Each case runs the extension in a subprocess with HOME pointing at an empty
directory: the NER model manager is a process-wide singleton, and the model
directory is derived from HOME.
"""

import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import textwrap
from pathlib import Path

import pytest

SCRIPT = textwrap.dedent(
    """
    import json, sys
    import duckdb
    con = duckdb.connect(config={"allow_unsigned_extensions": "true"})
    con.execute(f"LOAD '{sys.argv[1]}'")
    for statement in json.loads(sys.argv[2]):
        con.execute(statement)
    names = [r[0] for r in con.execute(
        "SELECT pii_mask('John works at Microsoft, mail john@corp.com', 'redact')").fetchall()]
    status = con.execute("SELECT model_status, status_message FROM anofox_ner_status()").fetchone()
    print(json.dumps({"masked": names[0], "status": status[0], "message": status[1]}))
    """
)


def run_in_empty_home(ext_path, tmp_path, statements):
    env = dict(os.environ, HOME=str(tmp_path), USERPROFILE=str(tmp_path),
               DATAZOO_DISABLE_TELEMETRY="1")
    out = subprocess.run(
        [sys.executable, "-I", "-c", SCRIPT, ext_path, json.dumps(statements)],
        env=env, capture_output=True, text=True, timeout=300, check=True,
    )
    return json.loads(out.stdout.strip().splitlines()[-1])


@pytest.fixture
def openvino_ext(ext_path):
    if ext_path is None:
        pytest.skip("Extension binary not found. Set ANOFOX_EXT_PATH or run 'make release'.")
    import duckdb
    con = duckdb.connect(config={"allow_unsigned_extensions": "true"})
    con.execute(f"LOAD '{ext_path}'")
    row = con.execute("SELECT onnx_available FROM anofox_ner_status()").fetchone()
    if row is None or not row[0]:
        pytest.skip("extension built without OpenVINO")
    return ext_path


def test_auto_download_off_never_downloads(openvino_ext, tmp_path):
    result = run_in_empty_home(openvino_ext, tmp_path, ["SET anofox_ner_auto_download = false"])

    assert not (tmp_path / ".duckdb").exists(), "nothing may be written below HOME"
    assert result["status"] == "NOT_DOWNLOADED"
    assert "anofox_ner_auto_download" in result["message"]
    # the pattern recognizers still work
    assert "[EMAIL]" in result["masked"]


def test_auto_download_can_be_turned_back_on(openvino_ext, tmp_path):
    # The model is downloaded once turned back on (network required)
    if os.environ.get("ANOFOX_TEST_NETWORK") != "1":
        pytest.skip("set ANOFOX_TEST_NETWORK=1 to run the Hugging Face download")
    result = run_in_empty_home(openvino_ext, tmp_path, [
        "SET anofox_ner_auto_download = false",
        "SELECT pii_detect('John works at Microsoft')",
        "SET anofox_ner_auto_download = true",
    ])

    assert result["status"] == "LOADED"
    assert "[ORGANIZATION]" in result["masked"]


# ggml artifact contract v2, NOT manifest schema version 1. These tests use
# isolated homes and local files only; no Hugging Face repository is needed.
ROOT = Path(__file__).resolve().parents[2]
FORMAT_VERSION = "2"
PAYLOAD = ("model.q8_0.safetensors", "vocab.txt", "config.json")
MODELS = ("distilbert-en", "distilbert-multi", "bert-multi")
MANIFEST = json.loads((ROOT / "tools/export_ner/manifest.json").read_text())
GGML_SCRIPT = textwrap.dedent(
    """
    import json, sys
    import duckdb
    con = duckdb.connect(config={"allow_unsigned_extensions": "true", "threads": "1"})
    con.execute("LOAD '" + sys.argv[1].replace("'", "''") + "'")
    con.execute("SET anofox_tab_trace_level = 'warn'")
    for statement in json.loads(sys.argv[2]):
        con.execute(statement)
    error, entities = None, None
    try:
        entities = con.execute(
            "SELECT pii_detect('John Smith works for Microsoft in London.')"
        ).fetchone()[0]
    except duckdb.Error as exc:
        error = str(exc)
    cursor = con.execute("SELECT * FROM anofox_ner_status()")
    status = dict(zip([c[0] for c in cursor.description], cursor.fetchone()))
    print(json.dumps({"error": error, "entities": entities, "status": status}))
    """
)


def sql_string(value):
    return "'" + str(value).replace("'", "''") + "'"


def run_ggml_download(ext_path, home, model, base_url, *, auto_download=True):
    # Do not gate on backend='ggml': an OpenVINO build must fail these contracts.
    if ext_path is None:
        pytest.fail("Set ANOFOX_EXT_PATH to the extension under test")
    home.mkdir(parents=True, exist_ok=True)
    statements = [
        f"SET anofox_ner_model = {sql_string(model)}",
        f"SET anofox_ner_model_base_url = {sql_string(base_url)}",
        f"SET anofox_ner_auto_download = {'true' if auto_download else 'false'}",
        "SET anofox_ner_required = true",
        "SET anofox_ner_device = 'CPU'",
        "SET anofox_pii_enabled_types = 'NAME,ORGANIZATION,LOCATION,MISC'",
    ]
    process = subprocess.run(
        [sys.executable, "-I", "-c", GGML_SCRIPT, str(Path(ext_path).resolve()),
         json.dumps(statements)],
        env=dict(os.environ, HOME=str(home), USERPROFILE=str(home),
                 DATAZOO_DISABLE_TELEMETRY="1"),
        capture_output=True, text=True, timeout=300,
    )
    assert process.returncode == 0, process.stdout + process.stderr
    return json.loads(process.stdout.strip().splitlines()[-1])


def digest(path):
    checksum = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            checksum.update(chunk)
    return checksum.hexdigest()


@pytest.fixture(scope="module")
def ggml_assets():
    # Match the SQL parity test's explicit opt-in for large, provisioned models.
    # Once opted in, absent/stale artifacts are errors, never silent skips.
    configured = os.environ.get("ANOFOX_TEST_NER_MODEL_DIR")
    if not configured:
        pytest.skip("set ANOFOX_TEST_NER_MODEL_DIR to the exported local model cache")
    base = Path(configured).resolve()
    for model in MODELS:
        for filename in PAYLOAD:
            path = base / model / filename
            expected = MANIFEST["models"][model]["files"][filename]
            assert path.is_file(), f"Missing local artifact: {path}"
            assert path.stat().st_size == expected["size"], path
            assert digest(path) == expected["sha256"], path
    return base


def model_directory(home, model):
    return home / ".duckdb/extensions/anofox/ner" / model


@pytest.mark.parametrize("model", MODELS)
def test_ggml_file_base_downloads_versioned_payload(ext_path, tmp_path, ggml_assets, model):
    home = tmp_path / "home"
    result = run_ggml_download(ext_path, home, model, ggml_assets.as_uri() + "/")
    assert result["error"] is None, result
    assert result["status"]["model_status"] == "LOADED", result
    assert result["status"]["backend"] == "ggml"
    assert result["status"]["onnx_available"] is True
    assert [(e["type"], e["text"]) for e in result["entities"]] == [
        ("NAME", "John Smith"), ("ORGANIZATION", "Microsoft"), ("LOCATION", "London"),
    ]
    destination = model_directory(home, model) / FORMAT_VERSION
    assert Path(result["status"]["model_path"]) == destination / PAYLOAD[0]
    # Graph/maps are embedded; tokenizer.json and temporary downloads must not
    # be left behind. This also covers vocab.txt-only tokenizer initialization.
    assert {p.name for p in destination.iterdir()} == set(PAYLOAD)
    assert {p.name for p in destination.parent.iterdir()} == {FORMAT_VERSION}
    for filename in PAYLOAD:
        expected = MANIFEST["models"][model]["files"][filename]
        assert (destination / filename).stat().st_size == expected["size"]
        assert digest(destination / filename) == expected["sha256"]

    # A fresh process must reuse the completed cache with downloads disabled,
    # even when the configured source no longer exists.
    cached = run_ggml_download(ext_path, home, model,
                               (tmp_path / "absent source").as_uri() + "/",
                               auto_download=False)
    assert cached["error"] is None, cached
    assert cached["status"]["model_status"] == "LOADED", cached
    def spans(entities):
        return [(e["type"], e["text"], e["start_pos"], e["end_pos"]) for e in entities]

    assert spans(cached["entities"]) == spans(result["entities"])


@pytest.mark.parametrize("filename", PAYLOAD)
def test_ggml_sha256_mismatch_removes_download(ext_path, tmp_path, ggml_assets, filename):
    model = "distilbert-en"
    source = tmp_path / "source with spaces"
    source_model = source / model
    source_model.mkdir(parents=True)
    for name in PAYLOAD:
        shutil.copyfile(ggml_assets / model / name, source_model / name)
    # Preserve the size so a size-only check cannot satisfy this regression.
    # The config's trailing newline becomes a space: JSON remains valid.
    corrupted = source_model / filename
    with corrupted.open("r+b") as stream:
        stream.seek(-1, os.SEEK_END)
        final = stream.read(1)
        stream.seek(-1, os.SEEK_END)
        stream.write(b" " if final == b"\n" else bytes([final[0] ^ 1]))
    home = tmp_path / "home"
    result = run_ggml_download(ext_path, home, model, source.as_uri() + "/")
    assert result["error"], result
    assert result["status"]["model_status"] == "FAILED", result
    for message in (result["error"], result["status"]["status_message"]):
        assert re.search(r"(?:sha[-_ ]?256|checksum).*mismatch|mismatch.*(?:sha[-_ ]?256|checksum)",
                         message, re.IGNORECASE), message
        assert filename in message, message
    destination = model_directory(home, model) / FORMAT_VERSION
    assert not (destination / filename).exists(), "bad payload must be removed"
    # Previously validated files may remain, but not corrupt bytes or .tmp/.part files.
    for remaining in destination.rglob("*"):
        if remaining.is_file():
            assert remaining.name in set(PAYLOAD) - {filename}, remaining
            assert digest(remaining) == MANIFEST["models"][model]["files"][remaining.name]["sha256"]


def test_ggml_ignores_legacy_onnx_cache(ext_path, tmp_path):
    model = "distilbert-en"
    home = tmp_path / "home"
    legacy = model_directory(home, model)
    legacy.mkdir(parents=True)
    sentinels = {"model_quantized.onnx": b"legacy ONNX must not be opened or migrated",
                 "tokenizer.json": b"legacy tokenizer must not be opened or migrated"}
    for name, contents in sentinels.items():
        (legacy / name).write_bytes(contents)
    result = run_ggml_download(ext_path, home, model,
                               (tmp_path / "missing source").as_uri() + "/",
                               auto_download=False)
    assert result["error"] and "anofox_ner_auto_download" in result["error"], result
    assert result["status"]["model_status"] == "NOT_DOWNLOADED", result
    assert Path(result["status"]["model_path"]) == legacy / FORMAT_VERSION / PAYLOAD[0]
    assert {p.name for p in legacy.iterdir()} == set(sentinels)
    for name, contents in sentinels.items():
        assert (legacy / name).read_bytes() == contents
