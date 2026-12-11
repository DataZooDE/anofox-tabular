"""RED contract for semantic profiling using the community decide offline stub.

The CSV is entirely fictional (including people, companies and bank details).
Blank CSV fields are NULL; all columns remain VARCHAR to preserve identifiers.
Proposed default labels, in order, are frozen below for stage 2 documentation.
The real stub chooses labels[0] for every non-NULL input, not a semantic guess.
"""

from collections import Counter
from pathlib import Path

import duckdb
import pytest


CUSTOMERS = Path(__file__).resolve().parents[2] / "test/data/semantic_types/customers_de_en.csv"
DEFAULT_LABELS = [
    "person_name", "company_name", "street_address", "postal_code", "city",
    "country", "product_description", "free_text_note", "other",
]
QUESTION = "Which kind of data value is this?"
SCHEMA = [
    ("column_name", "VARCHAR"), ("semantic_type", "VARCHAR"),
    ("confidence", "DOUBLE"), ("share", "DOUBLE"),
    ("sampled_count", "BIGINT"), ("method", "VARCHAR"), ("evidence", "VARCHAR"),
]
VALIDATORS = {"email": "email", "phone": "phone", "vat_id": "vat_id", "iban": "iban"}
DECIDE_COLUMNS = [
    "company_name", "contact_person", "street_address", "city", "country",
    "service_note", "product_description",
]


@pytest.fixture(scope="module")
def tabular_conn(ext_path):
    # Do not let an unavailable build/install turn the requested RED run into skips.
    assert ext_path is not None, "Build anofox_tabular or set ANOFOX_EXT_PATH first"
    with duckdb.connect(config={"allow_unsigned_extensions": "true"}) as con:
        con.execute("LOAD '" + str(ext_path).replace("'", "''") + "'").fetchall()
        con.execute("SET anofox_tab_trace_enabled = false").fetchall()
        con.execute("SET anofox_tab_phonenumber_default_region = 'DE'").fetchall()
        con.execute(
            "CREATE TABLE semantic_customers AS SELECT * FROM "
            "read_csv(?, header := true, all_varchar := true)", [str(CUSTOMERS)],
        ).fetchall()
        assert con.execute("SELECT count(*) FROM semantic_customers").fetchall() == [(60,)]
        yield con


@pytest.fixture(scope="module")
def semantic_conn(ext_path):
    assert ext_path is not None, "Build anofox_tabular or set ANOFOX_EXT_PATH first"
    with duckdb.connect(config={"allow_unsigned_extensions": "true"}) as con:
        con.execute("LOAD '" + str(ext_path).replace("'", "''") + "'").fetchall()
        con.execute("SET anofox_tab_trace_enabled = false").fetchall()
        con.execute("SET anofox_tab_phonenumber_default_region = 'DE'").fetchall()
        # Installation failures must remain visible as setup errors, not false REDs.
        con.execute("INSTALL anofox_decide FROM community").fetchall()
        con.execute("LOAD anofox_decide").fetchall()
        con.execute(
            "CREATE TABLE semantic_customers AS SELECT * FROM "
            "read_csv(?, header := true, all_varchar := true)", [str(CUSTOMERS)],
        ).fetchall()
        yield con


def profile(con, *, columns=None, labels=None, sample_size=100, name="profile_semantic_types"):
    params = [sample_size]
    args = ["sample_size := ?", "model := 'stub'"]
    if columns is not None:
        args.append("columns := ?")
        params.append(columns)
    if labels is not None:
        args.append("labels := ?")
        params.append(labels)
    result = con.execute(f"SELECT * FROM {name}('semantic_customers', {', '.join(args)})", params)
    assert [(col[0], str(col[1])) for col in result.description] == SCHEMA
    rows = result.fetchall()  # DuckDB 2.0 streams: consume all results/errors.
    assert len({row[0] for row in rows}) == len(rows), "Exactly one result per column"
    return {row[0]: dict(zip((col[0] for col in SCHEMA), row)) for row in rows}


@pytest.mark.parametrize("name", ["profile_semantic_types", "anofox_tab_profile_semantic_types"])
def test_validators_without_decide(tabular_conn, name):
    assert tabular_conn.execute(
        "SELECT count(*) FROM duckdb_extensions() WHERE extension_name = 'anofox_decide' AND loaded"
    ).fetchall() == [(0,)]
    rows = profile(tabular_conn, columns=list(VALIDATORS), name=name)
    assert set(rows) == set(VALIDATORS)
    for column, semantic_type in VALIDATORS.items():
        assert rows[column]["semantic_type"] == semantic_type
        assert rows[column]["method"] == "validator"
        assert rows[column]["share"] == pytest.approx(0.8)
        assert rows[column]["sampled_count"] == 10


def test_full_schema_and_default_labels(semantic_conn):
    rows = profile(semantic_conn)
    assert set(rows) == set(VALIDATORS) | set(DECIDE_COLUMNS) | {"customer_no", "postal_code"}
    for column, row in rows.items():
        assert isinstance(row["evidence"], str) and row["evidence"].strip()
        assert 0 <= row["confidence"] <= 1
        assert 0 <= row["share"] <= 1
        quoted = '"' + column.replace('"', '""') + '"'
        distinct_count = semantic_conn.execute(
            f"SELECT count(DISTINCT {quoted}) FROM semantic_customers"
        ).fetchall()[0][0]
        assert row["sampled_count"] == distinct_count
        if column in DECIDE_COLUMNS:
            assert row["method"] == "decide"
            assert row["semantic_type"] == DEFAULT_LABELS[0]
            assert row["share"] == 1.0
        else:
            assert row["method"] == "validator"
            assert row["semantic_type"] == VALIDATORS.get(column, "numeric_string")
            expected_share = 0.8 if column in VALIDATORS else (8 / 12 if column == "postal_code" else 1.0)
            assert row["share"] == pytest.approx(expected_share)


@pytest.mark.parametrize("labels", [
    ["company_name", "other"], ["other", "company_name"], ["customer's note"],
])
def test_stub_choice_and_custom_labels(semantic_conn, labels):
    # Check the real provider's behavior explicitly, including label order/quoting.
    choices = semantic_conn.execute(
        "SELECT DISTINCT decide_choice(service_note, ?, ?, model := 'stub') "
        "FROM semantic_customers WHERE service_note IS NOT NULL", [QUESTION, labels],
    ).fetchall()
    assert choices == [(labels[0],)]
    rows = profile(semantic_conn, columns=DECIDE_COLUMNS, labels=labels)
    assert set(rows) == set(DECIDE_COLUMNS)
    for row in rows.values():
        assert row["method"] == "decide"
        assert row["semantic_type"] == labels[0]
        assert row["share"] == 1.0


@pytest.mark.parametrize("sample_size", [1, 3, 100])
def test_sample_size_caps_distinct_non_null_values(semantic_conn, sample_size):
    rows = profile(semantic_conn, columns=["service_note"], labels=["free_text_note", "other"],
                   sample_size=sample_size)
    assert set(rows) == {"service_note"}
    row = rows["service_note"]
    assert row["sampled_count"] == min(sample_size, 12)
    assert row["semantic_type"] == "free_text_note"
    assert row["method"] == "decide"
    assert row["share"] == 1.0


@pytest.mark.parametrize("sample_size", [2, 100])
def test_only_remaining_distinct_values_reach_decide(ext_path, sample_size):
    """The constant real stub cannot expose redundant calls; instrument the catalog too."""
    assert ext_path is not None, "Build anofox_tabular or set ANOFOX_EXT_PATH first"
    calls = []
    labels = ["free_text_note", "other"]

    def choice(value, question, options):
        assert value is not None, "NULL must never reach decide"
        calls.append((value, question, tuple(options)))
        return options[0]

    with duckdb.connect(config={"allow_unsigned_extensions": "true"}) as con:
        con.execute("LOAD '" + str(ext_path).replace("'", "''") + "'").fetchall()
        con.execute("SET anofox_tab_trace_enabled = false").fetchall()
        con.create_function("decide_choice", choice, ["VARCHAR", "VARCHAR", "VARCHAR[]"], "VARCHAR",
                            null_handling="special", side_effects=True)
        con.execute("""
            CREATE TABLE instrumented AS SELECT * FROM (VALUES
                ('one@fictional.example.test', 'Needs fictional spare part'),
                ('two@fictional.example.test', 'Service am Mustertor'),
                ('one@fictional.example.test', 'Needs fictional spare part'),
                ('two@fictional.example.test', 'Awaiting fictional workshop'),
                (NULL, NULL)
            ) t(email, note)
        """).fetchall()
        rows = con.execute(
            "SELECT column_name, semantic_type, method, share, sampled_count "
            "FROM profile_semantic_types('instrumented', labels := ?, sample_size := ?, model := NULL) "
            "ORDER BY column_name", [labels, sample_size],
        ).fetchall()
        assert rows == [("email", "email", "validator", 1.0, 2),
                        ("note", labels[0], "decide", 1.0, min(sample_size, 3))]
        assert len(calls) == min(sample_size, 3)
        assert set(Counter(value for value, _, _ in calls).values()) == {1}
        assert {value for value, _, _ in calls} <= {
            "Needs fictional spare part", "Service am Mustertor", "Awaiting fictional workshop",
        }
        assert all(question == QUESTION and options == tuple(labels) for _, question, options in calls)
