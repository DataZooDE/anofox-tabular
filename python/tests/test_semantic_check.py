"""Exercise semantic checks with the real community extension's offline stub model."""

import json

import duckdb
import pytest


@pytest.fixture(scope="module")
def semantic_conn(ext_path):
    if ext_path is None:
        pytest.skip("Build anofox_tabular or set ANOFOX_EXT_PATH first")
    with duckdb.connect(config={"allow_unsigned_extensions": "true"}) as con:
        con.execute("LOAD '" + str(ext_path).replace("'", "''") + "'").fetchall()
        con.execute("SET anofox_tab_trace_enabled = false").fetchall()
        try:
            con.execute("INSTALL anofox_decide FROM community").fetchall()
        except duckdb.Error as exc:
            pytest.skip(f"Community anofox_decide install unavailable for DuckDB {duckdb.__version__}: {exc}")
        con.execute("LOAD anofox_decide").fetchall()
        con.execute("CREATE TABLE semantic_texts(body VARCHAR)").fetchall()
        con.execute("INSERT INTO semantic_texts VALUES ('Refund please'), ('Hello'), (NULL)").fetchall()
        yield con


@pytest.mark.parametrize("name", ["semantic_check", "anofox_tab_semantic_check"])
@pytest.mark.parametrize("threshold,status,rate,count", [(0.5, "pass", 1.0, 2), (0.6, "fail", 0.0, 0)])
def test_stub_threshold_and_null_counts(semantic_conn, name, threshold, status, rate, count):
    result = semantic_conn.execute(
        f"SELECT * FROM {name}('semantic_texts', 'body', 'A refund is requested.', "
        "threshold := ?, model := 'stub')", [threshold]
    )
    columns = [column[0] for column in result.description]
    rows = result.fetchall()  # Consume every result: the DuckDB 2.0 client streams results.
    assert columns == ["status", "compliance_rate", "compliant_count", "total_count", "threshold", "message"]
    assert len(rows) == 1
    assert rows[0][:5] == (status, rate, count, 2, 1.0)
    assert "A refund is requested." in rows[0][5]
    assert f"({count}/2)" in rows[0][5]


@pytest.mark.parametrize("min_rate,status", [(0.0, "pass"), (0.01, "fail"), (1.0, "fail")])
def test_min_rate(semantic_conn, min_rate, status):
    row = semantic_conn.execute(
        "SELECT status, compliance_rate, threshold FROM semantic_check("
        "'semantic_texts', 'body', 'Question', threshold := 0.6, min_rate := ?, model := 'stub')",
        [min_rate],
    ).fetchall()
    assert row == [(status, 0.0, min_rate)]


@pytest.mark.parametrize("predicate", ["false", "body IS NULL"])
def test_empty_and_all_null(semantic_conn, predicate):
    semantic_conn.execute(f"CREATE OR REPLACE VIEW semantic_empty AS SELECT * FROM semantic_texts WHERE {predicate}").fetchall()
    row = semantic_conn.execute(
        "SELECT * FROM semantic_check('semantic_empty', 'body', 'Question', model := 'stub')"
    ).fetchall()[0]
    assert row[:5] == ("pass", 0.0, 0, 0, 1.0)
    assert "No non-NULL values" in row[5]
    assert "passed trivially" in row[5]


def test_quoting_cast_and_question_truncation(semantic_conn):
    semantic_conn.execute('CREATE TABLE "semantic odd" ("body""s" INTEGER)').fetchall()
    semantic_conn.execute('INSERT INTO "semantic odd" VALUES (42), (NULL)').fetchall()
    question = "Isn't this text? '); DROP TABLE semantic_texts; -- " + "x" * 200
    row = semantic_conn.execute(
        "SELECT * FROM semantic_check('semantic odd', 'body\"s', ?, model := 'stub')", [question]
    ).fetchall()[0]
    assert row[:5] == ("pass", 1.0, 1, 1, 1.0)
    assert "Isn't this text?" in row[5]
    assert "..." in row[5]
    assert len(row[5]) < 300
    assert semantic_conn.execute("SELECT count(*) FROM semantic_texts").fetchall() == [(3,)]


def test_run_checks(semantic_conn):
    semantic_conn.execute("""
        CREATE TABLE semantic_checks AS
        SELECT 'semantic' AS check_name, 'semantic_check' AS check_type,
               'semantic_texts' AS table_name, 'body' AS column_name,
               ?::VARCHAR AS params, 1.0::DOUBLE AS lower_threshold
    """, [json.dumps({"question": "A refund is requested.", "model": "stub"})]).fetchall()
    assert semantic_conn.execute(
        "SELECT check_type, status, value FROM run_checks('semantic_checks')"
    ).fetchall() == [("semantic_check", "pass", 1.0)]
    semantic_conn.execute("UPDATE semantic_checks SET params = ?", [json.dumps(
        {"question": "A refund is requested.", "threshold": 0.6, "model": "stub"}
    )]).fetchall()
    assert semantic_conn.execute(
        "SELECT check_type, status, value FROM run_checks('semantic_checks')"
    ).fetchall() == [("semantic_check", "fail", 0.0)]


def test_catalog_function_null_guard_and_single_evaluation(ext_path):
    """An instrumented catalog function checks behavior the constant stub cannot expose."""
    if ext_path is None:
        pytest.skip("Build anofox_tabular or set ANOFOX_EXT_PATH first")
    calls = []

    def probability(text, question, model):
        calls.append((text, question, model))
        assert text is not None, "NULL input must never reach decide"
        return {"yes": 0.9, "no": 0.1, "refusal": None}[text]

    with duckdb.connect(config={"allow_unsigned_extensions": "true"}) as con:
        con.execute("LOAD '" + str(ext_path).replace("'", "''") + "'").fetchall()
        con.create_function("decide_probability", probability, ["VARCHAR", "VARCHAR", "VARCHAR"], "DOUBLE",
                            null_handling="special", side_effects=True)
        con.execute(
            "CREATE MACRO decide_models() AS TABLE "
            "SELECT 'stub' AS model, 'stub' AS provider, 'local' AS mode, true AS is_default"
        ).fetchall()
        con.execute("CREATE TABLE texts AS SELECT unnest(['yes', 'no', 'refusal', NULL]) AS body").fetchall()
        for minimum, status in [(0.3, "pass"), (0.4, "fail")]:
            calls.clear()
            rows = con.execute(
                "SELECT status, compliance_rate, compliant_count, total_count FROM semantic_check("
                "'texts', 'body', 'Question', min_rate := ?, model := NULL)", [minimum]
            ).fetchall()
            assert rows == [(status, 1 / 3, 1, 3)]
            assert sorted(calls) == [
                ("no", "Question", "stub"),
                ("refusal", "Question", "stub"),
                ("yes", "Question", "stub"),
            ]


def test_suite_params_column_filter_and_identifier(semantic_conn):
    semantic_conn.execute("""
        CREATE TABLE semantic_groups AS SELECT * FROM (VALUES
            ('a', 'one'), ('a', NULL), ('b', 'two'), ('b', 'three')
        ) t(grp, body)
    """).fetchall()
    semantic_conn.execute("""
        CREATE TABLE semantic_group_checks AS
        SELECT 'groups' AS check_name, 'semantic_check' AS check_type,
               'semantic_groups' AS table_name, ?::VARCHAR AS params,
               1.0::DOUBLE AS lower_threshold, 'grp' AS identifier_column,
               'body IS NULL OR body <> ''three''' AS filter_expr
    """, [json.dumps({"column": "body", "question": "Question", "model": "stub"})]).fetchall()
    rows = semantic_conn.execute(
        "SELECT identifier, column_name, value, status, message FROM run_checks('semantic_group_checks')"
    ).fetchall()
    assert [row[:4] for row in rows] == [("a", "body", 1.0, "pass"), ("b", "body", 1.0, "pass")]
    assert all("(1/1)" in row[4] and "Question" in row[4] for row in rows)
    semantic_conn.execute("UPDATE semantic_group_checks SET filter_expr = 'false'").fetchall()
    assert semantic_conn.execute(
        "SELECT identifier, value, status FROM run_checks('semantic_group_checks')"
    ).fetchall() == [(None, None, "pass")]
