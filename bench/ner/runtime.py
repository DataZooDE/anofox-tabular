"""Shared public-SQL loader; no private inference API is used."""
import os
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MODELS = ("distilbert-en", "distilbert-multi", "bert-multi")
NER_TYPES = "NAME,ORGANIZATION,LOCATION,MISC"


def extension_path():
    path = Path(os.environ.get("ANOFOX_EXT_PATH", ROOT / "build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension")).resolve()
    if not path.is_file():
        raise FileNotFoundError(f"Build the extension or set ANOFOX_EXT_PATH: {path}")
    return path


def connect(model, threads=1, cache_size=0):
    import duckdb
    os.environ["DATAZOO_DISABLE_TELEMETRY"] = "1"
    connection = duckdb.connect(config={"allow_unsigned_extensions": "true", "threads": str(threads)})
    path = str(extension_path()).replace("'", "''")
    connection.execute(f"LOAD '{path}'")
    connection.execute("SET anofox_tab_trace_level='warn'")
    connection.execute("SET anofox_ner_model = ?", [model])
    base = os.environ.get("ANOFOX_TEST_NER_MODEL_BASE_URL")
    if base:
        connection.execute("SET anofox_ner_model_base_url = ?", [base])
    connection.execute("SET anofox_ner_auto_download=false")
    connection.execute("SET anofox_ner_required=true")
    connection.execute("SET anofox_pii_enabled_types = ?", [NER_TYPES])
    connection.execute("SET anofox_ner_cache_size = ?", [cache_size])
    confidence = connection.execute("SELECT current_setting('anofox_pii_min_confidence')").fetchone()[0]
    if confidence != .5:
        raise RuntimeError(f"Benchmark expects the default confidence 0.5, got {confidence}")
    return connection


def status(connection):
    cursor = connection.execute("SELECT * FROM anofox_ner_status()")
    return dict(zip([d[0] for d in cursor.description], cursor.fetchone()))


def require_loaded(connection):
    state = status(connection)
    if state["model_status"] != "LOADED":
        raise RuntimeError(f"NER did not load: {state}")
    return state


def entities(text, matches):
    encoded = text.encode("utf-8")
    converted = []
    for match in matches:
        start, end = match["start_pos"], match["end_pos"]
        if not 0 <= start < end <= len(encoded):
            raise ValueError(f"Invalid entity offsets: {match}")
        converted.append(dict(type=match["type"], start=len(encoded[:start].decode("utf-8")),
                              end=len(encoded[:end].decode("utf-8")), confidence=match["confidence"]))
    return converted


def detect(connection, text):
    return entities(text, connection.execute("SELECT pii_detect(?)", [text]).fetchone()[0])
