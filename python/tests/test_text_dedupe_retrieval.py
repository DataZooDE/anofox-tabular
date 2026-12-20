"""
Tests for text_dedupe_clusters tiered retrieval, READ_ONLY database handling,
and Connection.interrupt() cancellation.
"""

from pathlib import Path
import os
import re
import subprocess
import threading
import time

import duckdb
import pytest

ROOT = Path(__file__).resolve().parents[2]
INTERRUPT_AFTER_S = 1.0
STOP_BUDGET_S = 10.0


def _open_conn(ext_path: str, database: str = ":memory:", read_only: bool = False) -> duckdb.DuckDBPyConnection:
    con = duckdb.connect(
        database=database,
        read_only=read_only,
        config={"allow_unsigned_extensions": "true"},
    )
    con.execute(f"LOAD '{ext_path}'")
    con.execute("SET anofox_tab_trace_level = 'warn'")
    con.execute("SET anofox_tab_text_auto_download = false")
    return con


def _duckdb_version_tuple(con: duckdb.DuckDBPyConnection) -> tuple[int, ...]:
    raw = con.execute("SELECT version()").fetchone()[0]
    match = re.search(r"(\d+)\.(\d+)(?:\.(\d+))?", str(raw))
    if not match:
        return (0, 0, 0)
    return tuple(int(part or 0) for part in match.groups())


def _extension_available(con: duckdb.DuckDBPyConnection, name: str) -> bool:
    row = con.execute(
        "SELECT installed, loaded FROM duckdb_extensions() WHERE extension_name = ?",
        [name],
    ).fetchone()
    return bool(row and (row[0] or row[1]))


def _embed_model_ready(con: duckdb.DuckDBPyConnection) -> bool:
    row = con.execute(
        "SELECT count(*) = 1 FROM text_model_status() "
        "WHERE task = 'embed' AND model = 'granite-embedding-278m-multilingual' AND status = 'ready'"
    ).fetchone()
    return bool(row and row[0])


def _require_ann_backend(ext_path: str, backend: str) -> None:
    with _open_conn(ext_path) as con:
        ver = _duckdb_version_tuple(con)
        if ver < (2, 0, 0):
            pytest.skip(f"retrieval='{backend}' requires DuckDB >= 2.0 (found {ver})")
        if not _extension_available(con, backend):
            pytest.skip(f"DuckDB extension '{backend}' is not installed/loaded locally")
        if not _embed_model_ready(con):
            pytest.skip("granite-embedding-278m-multilingual model is not cached locally")


def _assert_stops_on_interrupt(con: duckdb.DuckDBPyConnection, sql: str) -> None:
    outcome: dict[str, object] = {}

    def run() -> None:
        try:
            con.execute(sql).fetchall()
            outcome["result"] = "finished"
        except BaseException as exc:  # noqa: BLE001 - capture exception type
            outcome["result"] = exc

    worker = threading.Thread(target=run, daemon=True)
    worker.start()
    time.sleep(INTERRUPT_AFTER_S)
    assert worker.is_alive(), f"query finished early ({outcome.get('result')!r}): {sql}"
    interrupted_at = time.monotonic()
    con.interrupt()
    worker.join(STOP_BUDGET_S)
    stop_s = time.monotonic() - interrupted_at
    assert not worker.is_alive(), f"still running {STOP_BUDGET_S}s after interrupt: {sql}"
    assert isinstance(outcome["result"], duckdb.InterruptException), outcome["result"]
    assert stop_s < STOP_BUDGET_S
    assert con.execute("SELECT 42").fetchone() == (42,)


def test_readonly_database_exact_and_auto(ext_path, tmp_path):
    if ext_path is None:
        pytest.skip("Extension binary not found. Set ANOFOX_EXT_PATH or run 'make release'.")

    db_file = tmp_path / "ro_strict.duckdb"
    with _open_conn(ext_path, str(db_file), read_only=False) as writer:
        writer.execute(
            "CREATE TABLE ro_items AS "
            "SELECT i::BIGINT AS id, "
            "'group-' || (i % 25)::VARCHAR AS k1, "
            "'shared' AS k2 "
            "FROM range(200) t(i)"
        )

    # 1. Direct read_only=True connection
    with _open_conn(ext_path, str(db_file), read_only=True) as ro_con:
        exact = ro_con.execute(
            "SELECT id, cluster_id, cluster_size FROM text_dedupe_clusters("
            "'ro_items', 'id', ['k1', 'k2'], "
            "kinds := MAP {'k1': 'identifier', 'k2': 'identifier'}, "
            "threshold := 0.93, retrieval := 'exact') ORDER BY id"
        ).fetchall()
        auto = ro_con.execute(
            "SELECT id, cluster_id, cluster_size FROM text_dedupe_clusters("
            "'ro_items', 'id', ['k1', 'k2'], "
            "kinds := MAP {'k1': 'identifier', 'k2': 'identifier'}, "
            "threshold := 0.93, retrieval := 'auto') ORDER BY id"
        ).fetchall()
        assert len(exact) == 200
        assert exact == auto
        assert all(row[2] == 8 for row in exact)

    # 2. Attached READ_ONLY database on an in-memory connection
    with _open_conn(ext_path) as mem_con:
        escaped_path = str(db_file).replace("'", "''")
        mem_con.execute(f"ATTACH '{escaped_path}' AS ro_db (READ_ONLY)")
        attached = mem_con.execute(
            "SELECT id, cluster_id, cluster_size FROM text_dedupe_clusters("
            "'ro_db.ro_items', 'id', ['k1', 'k2'], "
            "kinds := MAP {'k1': 'identifier', 'k2': 'identifier'}, "
            "threshold := 0.93, retrieval := 'auto') ORDER BY id"
        ).fetchall()
        assert attached == exact

    # 3. CLI -readonly sanity check if local release shell exists
    cli = ROOT / "build/release/duckdb"
    if cli.is_file():
        sql = (
            f"LOAD '{ext_path}'; "
            "SET anofox_tab_trace_level = 'warn'; "
            "SELECT count(*), min(cluster_size), max(cluster_size) "
            "FROM text_dedupe_clusters('ro_items', 'id', ['k1', 'k2'], "
            "kinds := MAP {'k1': 'identifier', 'k2': 'identifier'}, "
            "threshold := 0.93, retrieval := 'exact');"
        )
        run = subprocess.run(
            [str(cli), "-unsigned", "-readonly", "-noheader", "-csv", str(db_file), "-c", sql],
            env=dict(os.environ, DATAZOO_DISABLE_TELEMETRY="1"),
            capture_output=True,
            text=True,
            timeout=30,
        )
        assert run.returncode == 0, run.stderr
        assert run.stdout.strip() == "200,8,8"


@pytest.mark.parametrize("backend", ["duckir", "vss"])
def test_readonly_database_ann_backend(ext_path, tmp_path, backend):
    if ext_path is None:
        pytest.skip("Extension binary not found. Set ANOFOX_EXT_PATH or run 'make release'.")
    _require_ann_backend(ext_path, backend)

    db_file = tmp_path / f"ro_{backend}.duckdb"
    with _open_conn(ext_path, str(db_file), read_only=False) as writer:
        writer.execute(
            "CREATE TABLE ro_ann AS "
            "SELECT i::BIGINT AS id, "
            "(['blue steel valve', 'red copper pipe', 'green electric motor', "
            "'yellow safety helmet', 'silver flange bolt', 'black rubber gasket'])[1 + (i % 6)] AS title, "
            "(['Munich warehouse north', 'Berlin distribution hub', "
            "'Hamburg port depot', 'Stuttgart factory bay'])[1 + (i % 3)] AS site, "
            "NULL::VARCHAR AS sku "
            "FROM range(2100) t(i)"
        )

    # Temp index table temp.main.__anofox_dedupe_vecs must succeed on READ_ONLY primary DB
    with _open_conn(ext_path, str(db_file), read_only=True) as ro_con:
        rows = ro_con.execute(
            "SELECT count(*), count(*) FILTER (WHERE a >= b), "
            "count(*) FILTER (WHERE is_edge AND record_status = 'ok') "
            "FROM text_dedupe_clusters("
            "'ro_ann', 'id', ['title', 'site', 'sku'], "
            "kinds := MAP {'title': 'free_text', 'site': 'free_text', 'sku': 'identifier'}, "
            f"block_k := 5, threshold := 0.4, retrieval := '{backend}', output := 'pairs')"
        ).fetchone()
        assert rows is not None
        assert rows[0] > 0
        assert rows[1] == 0
        assert rows[2] > 0

    # And on an ATTACH ... (READ_ONLY) database
    with _open_conn(ext_path) as mem_con:
        escaped_path = str(db_file).replace("'", "''")
        mem_con.execute(f"ATTACH '{escaped_path}' AS ro_db (READ_ONLY)")
        rows = mem_con.execute(
            "SELECT count(*), max(cluster_size) > 1 "
            "FROM text_dedupe_clusters("
            "'ro_db.ro_ann', 'id', ['title', 'site', 'sku'], "
            "kinds := MAP {'title': 'free_text', 'site': 'free_text', 'sku': 'identifier'}, "
            f"block_k := 5, threshold := 0.4, retrieval := '{backend}', output := 'clusters')"
        ).fetchone()
        assert rows == (2100, True)


@pytest.mark.parametrize("backend", ["exact", "auto"])
def test_interrupt_exact_and_auto(ext_path, backend):
    if ext_path is None:
        pytest.skip("Extension binary not found. Set ANOFOX_EXT_PATH or run 'make release'.")
    with _open_conn(ext_path) as con:
        con.execute("SET threads = 1")
        # 40,000 rows across 40 strict groups of 1,000 -> ~20M pairs to score
        con.execute(
            "CREATE TABLE interrupt_strict AS "
            "SELECT i::BIGINT AS id, "
            "'grp-' || (i % 40)::VARCHAR AS k1, "
            "'val-' || (i % 7)::VARCHAR AS k2 "
            "FROM range(40000) t(i)"
        )
        _assert_stops_on_interrupt(
            con,
            "SELECT count(*) FROM text_dedupe_clusters("
            "'interrupt_strict', 'id', ['k1', 'k2'], "
            "kinds := MAP {'k1': 'identifier', 'k2': 'identifier'}, "
            f"threshold := 0.93, retrieval := '{backend}', output := 'pairs')",
        )


@pytest.mark.parametrize("backend", ["duckir", "vss"])
def test_interrupt_ann_backend(ext_path, backend):
    if ext_path is None:
        pytest.skip("Extension binary not found. Set ANOFOX_EXT_PATH or run 'make release'.")
    _require_ann_backend(ext_path, backend)

    with _open_conn(ext_path) as con:
        con.execute("SET threads = 1")
        # 12,000 rows across 16 cached text strings with block_k := 100 -> ~600k-1.2M pairs
        con.execute(
            "CREATE TABLE interrupt_ann AS "
            "SELECT i::BIGINT AS id, "
            "'industrial steel valve series ' || (i % 16)::VARCHAR AS title, "
            "'sku-' || i::VARCHAR AS sku "
            "FROM range(12000) t(i)"
        )
        _assert_stops_on_interrupt(
            con,
            "SELECT count(*) FROM text_dedupe_clusters("
            "'interrupt_ann', 'id', ['title', 'sku'], "
            "kinds := MAP {'title': 'free_text', 'sku': 'identifier'}, "
            f"block_k := 100, threshold := 0.4, retrieval := '{backend}', output := 'pairs')",
        )
