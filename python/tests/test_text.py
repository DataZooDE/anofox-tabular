"""
Tests for anofox.text.

The functions that need no model run against the extension. The model functions
(text_embed, text_extract, text_map_to_catalogue, text_download_model) run on a
plain DuckDB connection with macros standing in for the SQL functions, so no test
in this file loads or downloads a model.
"""

import inspect
import sys
from pathlib import Path
from types import SimpleNamespace

import duckdb
import pytest

sys.path.insert(0, str(Path(__file__).parent.parent / "src"))

pd = pytest.importorskip("pandas")
pl = pytest.importorskip("polars")

from anofox import AnofoxConnection, text  # noqa: E402
from anofox._table import is_missing  # noqa: E402

FUNCTIONS = [
    "text_embed", "text_match_score", "text_match_records", "text_match_types",
    "text_map_to_catalogue", "text_dedupe_clusters", "text_extract",
    "text_model_status", "text_download_model",
]
BOTH = pytest.mark.parametrize("to_frame", [lambda d: d, pl.from_pandas], ids=["pandas", "polars"])


def _leftovers(conn):
    return conn.execute(
        "SELECT count(*) FROM duckdb_tables() WHERE starts_with(table_name, '_anofox_')"
    ).fetchall()[0][0]


def _records(frame):
    """The rows of a pandas or polars DataFrame as dicts."""
    return frame.to_dicts() if isinstance(frame, pl.DataFrame) else frame.to_dict("records")


@pytest.fixture
def sql_calls(monkeypatch):
    """Record the SQL the table functions send instead of running it."""
    calls = []

    def fetch_frame(conn, query, params=(), df_type="pandas"):
        assert query.count("?") == len(params), "every placeholder has one bound value"
        calls.append(SimpleNamespace(sql=query, params=list(params), df_type=df_type))
        return pd.DataFrame()

    monkeypatch.setattr(text, "fetch_frame", fetch_frame)
    return calls


@pytest.fixture
def stub_conn():
    """Plain DuckDB with macros in place of the SQL functions that need a model."""
    with duckdb.connect() as con:
        con.execute(
            "CREATE MACRO anofox_tab_text_embed(t, kind, model, truncate) AS "
            "(CASE WHEN t IS NULL THEN NULL ELSE [length(t), length(kind)]::FLOAT[] END)::FLOAT[2]"
        )
        con.execute(
            "CREATE MACRO anofox_tab_text_extract(t, labels, threshold, model) AS "
            "CASE WHEN t IS NULL THEN NULL ELSE "
            "[{'type': labels[1], 'text': t, 'start_pos': 0, 'end_pos': length(t), 'confidence': threshold}] END"
        )
        con.execute(
            "CREATE MACRO anofox_tab_text_map_to_catalogue(source, text_column, catalogue, id_column, "
            "catalogue_text_column, min_score := NULL, numbers := true, embed_model := NULL) AS TABLE "
            "SELECT source AS source, text_column AS text_column, catalogue AS catalogue, id_column AS id_column, "
            "catalogue_text_column AS catalogue_text_column, min_score AS min_score, numbers AS numbers"
        )
        con.execute(
            "CREATE MACRO anofox_tab_text_download_model(m) AS TABLE "
            "SELECT m AS model, 'ner' AS task, '/tmp/m' AS path, 1.5 AS size_mb, 'ready' AS status"
        )
        yield con


# ---------------------------------------------------------------------------
# Model functions, on stand-in macros
# ---------------------------------------------------------------------------

class TestTextEmbed:
    def test_scalar_is_a_list_of_floats(self, stub_conn):
        vector = text.text_embed(stub_conn, "Schraube M8")
        assert vector == [11.0, 7.0]  # kind defaults to "passage"
        assert type(vector) is list and all(type(v) is float for v in vector)
        assert text.text_embed(stub_conn, "Schraube M8", kind="query") == [11.0, 5.0]

    @pytest.mark.parametrize("missing", [None, float("nan"), pd.NA])
    def test_missing_is_none(self, stub_conn, missing):
        assert text.text_embed(stub_conn, missing) is None

    def test_bound_arguments(self, monkeypatch):
        seen = []
        monkeypatch.setattr(text, "fetch_one", lambda conn, sql, params: seen.append((sql, params)))
        assert text.text_embed(None, "it's", "query", "multilingual-e5-small", False) is None
        assert seen == [(
            "SELECT anofox_tab_text_embed(?, ?, ?::VARCHAR, ?::BOOLEAN)",
            ["it's", "query", "multilingual-e5-small", False],
        )]

    @BOTH
    def test_dataframe(self, stub_conn, to_frame):
        df = to_frame(pd.DataFrame({'te"xt': ["ab", None, "abcd"]}))
        out = text.text_embed(stub_conn, df, column='te"xt')
        assert type(out) is type(df)
        first, missing, last = out["text_embed"]
        assert (list(first), list(last)) == ([2.0, 7.0], [4.0, 7.0])
        assert is_missing(missing)

    def test_pandas_index_is_kept(self, stub_conn):
        out = text.text_embed(stub_conn, pd.DataFrame({"t": ["ab", "c"]}, index=[7, 3]), column="t")
        assert out.index.tolist() == [7, 3]

    def test_input_errors(self, stub_conn):
        df = pd.DataFrame({"t": ["a"]})
        with pytest.raises(ValueError, match="'column' is required"):
            text.text_embed(stub_conn, df)
        with pytest.raises(ValueError, match="'nope' not found"):
            text.text_embed(stub_conn, df, column="nope")
        with pytest.raises(TypeError, match="Series"):
            text.text_embed(stub_conn, df["t"])
        with pytest.raises(TypeError, match="got int"):
            text.text_embed(stub_conn, 3)


class TestTextExtract:
    SPAN = {"type": "person", "text": "Ada", "start_pos": 0, "end_pos": 3, "confidence": 0.5}

    def test_scalar_is_a_list_of_dicts(self, stub_conn):
        assert text.text_extract(stub_conn, "Ada", ["person", "city"]) == [self.SPAN]

    def test_single_label_is_not_split_into_characters(self, stub_conn):
        assert text.text_extract(stub_conn, "Ada", "person") == [self.SPAN]

    @pytest.mark.parametrize("missing", [None, float("nan"), pd.NA])
    def test_missing_is_none(self, stub_conn, missing):
        assert text.text_extract(stub_conn, missing, ["person"]) is None

    def test_bound_arguments(self, monkeypatch):
        seen = []

        def fetch_one(conn, sql, params):
            seen.append((sql, params))
            return []

        monkeypatch.setattr(text, "fetch_one", fetch_one)
        assert text.text_extract(None, "x", ("person",), 0.8, "gliner2-multi-v1") == []
        assert seen == [(
            "SELECT anofox_tab_text_extract(?, ?::VARCHAR[], ?::DOUBLE, ?::VARCHAR)",
            ["x", ["person"], 0.8, "gliner2-multi-v1"],
        )]

    @BOTH
    def test_dataframe(self, stub_conn, to_frame):
        df = to_frame(pd.DataFrame({"note": ["Ada", None]}))
        out = text.text_extract(stub_conn, df, "person", column="note")
        assert type(out) is type(df)
        first, second = out["text_extract"]
        assert list(first) == [self.SPAN]
        assert second is None

    def test_dataframe_needs_a_column(self, stub_conn):
        with pytest.raises(ValueError, match="'column' is required"):
            text.text_extract(stub_conn, pd.DataFrame({"note": ["Ada"]}), "person")


class TestTextMapToCatalogue:
    def test_default_sql(self, sql_calls):
        text.text_map_to_catalogue(None, "items", "body", "cat", "sku", "name")
        [call] = sql_calls
        assert call.sql == (
            "SELECT * FROM anofox_tab_text_map_to_catalogue(?, ?, ?, ?, ?, numbers := ?::BOOLEAN)"
        )
        assert call.params == ["items", "body", "cat", "sku", "name", True]

    def test_options(self, sql_calls):
        text.text_map_to_catalogue(None, "items", 0, "cat", 1, 2, min_score=0.0, numbers=False,
                                   embed_model="multilingual-e5-small")
        [call] = sql_calls
        assert "min_score := ?::DOUBLE" in call.sql and "embed_model := ?" in call.sql
        assert call.params[:5] == ["items", "0", "cat", "1", "2"]
        assert sorted(map(str, call.params[5:])) == ["0.0", "False", "multilingual-e5-small"]

    @BOTH
    def test_two_dataframes(self, stub_conn, to_frame):
        items = to_frame(pd.DataFrame({"body": ["Schraube M8"]}))
        catalogue = to_frame(pd.DataFrame({"sku": ["S-8"], "name": ["Schraube"]}))
        out = text.text_map_to_catalogue(stub_conn, items, "body", catalogue, "sku", "name", min_score=0.4)
        assert type(out) is type(items)
        [row] = _records(out)
        assert row["source"].startswith("_anofox_") and row["catalogue"].startswith("_anofox_")
        assert row["source"] != row["catalogue"]
        assert (row["text_column"], row["id_column"], row["catalogue_text_column"]) == ("body", "sku", "name")
        assert (row["min_score"], row["numbers"]) == (0.4, True)
        assert _leftovers(stub_conn) == 0

    def test_errors_name_the_dataframes(self, conn):
        """Bind errors are raised before a model is needed."""
        items = pd.DataFrame({"body": ["Schraube M8"]})
        catalogue = pd.DataFrame({"sku": ["S-8"], "name": ["Schraube"]})
        with pytest.raises(duckdb.Error, match="the source DataFrame") as source:
            text.text_map_to_catalogue(conn, items, "bdy", catalogue, "sku", "name")
        with pytest.raises(duckdb.Error, match="the catalogue DataFrame") as target:
            text.text_map_to_catalogue(conn, items, "body", catalogue, "skuu", "name")
        assert "_anofox_" not in str(source.value) + str(target.value)
        assert _leftovers(conn) == 0


class TestTextDownloadModel:
    def test_returns_a_dict(self, stub_conn):
        out = text.text_download_model(stub_conn, "bert-multi")
        assert out["size_mb"] == 1.5
        assert {**out, "size_mb": None} == {
            "model": "bert-multi", "task": "ner", "path": "/tmp/m", "size_mb": None, "status": "ready"
        }
        # register() raises on DuckDB 2.0 while a result is still open.
        stub_conn.register("_probe", pd.DataFrame({"a": [1]}))

    def test_unknown_model_fails_before_any_download(self, conn):
        with pytest.raises(duckdb.Error, match="unknown model 'nope'"):
            text.text_download_model(conn, "nope")


# ---------------------------------------------------------------------------
# Generated SQL of the record functions
# ---------------------------------------------------------------------------

RECORD_CALLS = {
    "text_match_records": lambda **kw: text.text_match_records(None, "pairs", "id", ["a"], ["b"], **kw),
    "text_match_types": lambda **kw: text.text_match_types(None, "pairs", ["a"], ["b"], **kw),
    "text_dedupe_clusters": lambda **kw: text.text_dedupe_clusters(None, "pairs", "id", ["a", "b"], **kw),
}
each_record_function = pytest.mark.parametrize("name", list(RECORD_CALLS))


class TestRecordOptions:
    @each_record_function
    def test_defaults_leave_unset_options_to_sql(self, sql_calls, name):
        RECORD_CALLS[name]()
        [call] = sql_calls
        assert f"FROM anofox_tab_{name}(" in call.sql
        assert ":=" not in call.sql

    @each_record_function
    def test_allow_remote_without_decide_reaches_sql(self, sql_calls, name):
        """SQL rejects the unused option; the wrapper does not hide the mistake."""
        RECORD_CALLS[name](allow_remote=True)
        assert "allow_remote := " in sql_calls[0].sql

    @each_record_function
    @pytest.mark.parametrize("remote", [True, False])
    def test_decide_options(self, sql_calls, name, remote):
        RECORD_CALLS[name](use_decide=True, allow_remote=remote, decide_model="stub")
        [call] = sql_calls
        assert "use_decide := true" in call.sql and "decide_model := ?" in call.sql
        assert ("allow_remote := true" in call.sql) is remote
        assert call.params[-1] == "stub"

    @each_record_function
    def test_kinds_region_and_sample_size(self, sql_calls, name):
        RECORD_CALLS[name](kinds={"a": "email", "it's": "phone"}, region="DE", sample_size=50)
        [call] = sql_calls
        assert "kinds := map(?::VARCHAR[], ?::VARCHAR[])" in call.sql
        assert "region := ?" in call.sql and "sample_size := ?::BIGINT" in call.sql
        assert ["a", "it's"] in call.params and ["email", "phone"] in call.params
        assert "it's" not in call.sql

    @each_record_function
    def test_empty_kinds(self, sql_calls, name):
        RECORD_CALLS[name](kinds={})
        assert "kinds := map(?::VARCHAR[], ?::VARCHAR[])" in sql_calls[0].sql
        assert sql_calls[0].params[-2:] == [[], []]

    @each_record_function
    @pytest.mark.parametrize("kinds", [["email"], "email", 3])
    def test_invalid_kinds(self, sql_calls, name, kinds):
        with pytest.raises(TypeError, match="kinds"):
            RECORD_CALLS[name](kinds=kinds)
        assert sql_calls == []

    def test_column_names(self, sql_calls):
        text.text_match_records(None, "pairs", 0, 1, "email", truncate=False)
        assert sql_calls[0].params[:4] == ["pairs", "0", ["1"], ["email"]]
        assert "truncate := false" in sql_calls[0].sql

    def test_dedupe_options(self, sql_calls):
        text.text_dedupe_clusters(None, "crm", "id", "name", block_by="country", threshold=0.0, output="pairs",
                                  retrieval="exact", block_k=5, max_strict_group=10, truncate=False)
        [call] = sql_calls
        assert call.sql == (
            "SELECT * FROM anofox_tab_text_dedupe_clusters(?, ?, ?::VARCHAR[], block_by := ?::VARCHAR[], "
            "threshold := ?::DOUBLE, output := ?, retrieval := ?, block_k := ?::BIGINT, "
            "max_strict_group := ?::BIGINT, truncate := false)"
        )
        assert call.params == ["crm", "id", ["name"], ["country"], 0.0, "pairs", "exact", 5, 10]


# ---------------------------------------------------------------------------
# Against the extension, without a model
# ---------------------------------------------------------------------------

class TestTextMatchScore:
    def test_email(self, conn):
        same = text.text_match_score(conn, "ana@example.com", "ana@example.com")
        assert isinstance(same, dict)
        assert (same["kind"], same["status"], same["score"]) == ("email", "ok", 1.0)
        assert text.text_match_score(conn, "ana@example.com", "bob@example.com")["score"] == 0.0

    @pytest.mark.parametrize("kind,a,b", [("number", "1200", "1200.0"), ("date", "2026-01-02", "2026-01-02")])
    def test_number_and_date(self, conn, kind, a, b):
        result = text.text_match_score(conn, a, b, kind=kind)
        assert (result["kind"], result["status"], result["score"]) == (kind, "ok", 1.0)

    def test_region(self, conn):
        result = text.text_match_score(conn, "+49 30 123456", "030 123456", kind="phone", region="DE")
        assert (result["status"], result["score"]) == ("ok", 1.0)

    @pytest.mark.parametrize("a,b", [(None, "a@b.com"), ("a@b.com", None), (None, None), (float("nan"), pd.NA)])
    def test_missing_is_none(self, conn, a, b):
        assert text.text_match_score(conn, a, b) is None

    def test_bound_arguments(self, monkeypatch):
        seen = []

        def fetch_one(conn, sql, params):
            seen.append((sql, params))
            return {"score": 1.0}

        monkeypatch.setattr(text, "fetch_one", fetch_one)
        assert text.text_match_score(None, "it's", "b", "phone", "DE", False) == {"score": 1.0}
        assert text.text_match_score(None, "a", pd.NA) is None  # runs no SQL
        assert seen == [(
            "SELECT anofox_tab_text_match_score(?, ?, ?, ?::VARCHAR, ?::BOOLEAN)",
            ["it's", "b", "phone", "DE", False],
        )]


@pytest.fixture
def pairs():
    return pd.DataFrame({
        "pair": [1, 2],
        "mail_l": ["ana@example.com", "x@y.org"], "mail_r": ["ana@example.com", "z@y.org"],
        "tel_l": ["+49 30 123456", "+49 30 123456"], "tel_r": ["030 123456", "+49 30 999999"],
    })


class TestRecordFunctions:
    KINDS = {"mail_l": "email", "tel_l": "phone"}
    LEFT, RIGHT = ["mail_l", "tel_l"], ["mail_r", "tel_r"]

    @BOTH
    def test_match_records(self, conn, pairs, to_frame):
        df = to_frame(pairs)
        out = text.text_match_records(conn, df, "pair", self.LEFT, self.RIGHT, kinds=self.KINDS, region="DE")
        assert type(out) is type(df)
        rows = {row["record_pair_id"]: row for row in _records(out)}
        assert rows[1]["record_score"] == 1.0 and rows[1]["record_strict_conflicts"] == 0
        assert rows[2]["record_score"] == 0.0 and rows[2]["record_strict_conflicts"] == 2
        assert _leftovers(conn) == 0

    @BOTH
    def test_match_types(self, conn, pairs, to_frame):
        df = to_frame(pairs)
        out = text.text_match_types(conn, df, self.LEFT, self.RIGHT, region="DE")
        assert type(out) is type(df)
        assert {row["column_name"]: row["kind"] for row in _records(out)} == {"mail_l": "email", "tel_l": "phone"}

    def test_table_name(self, conn, pairs):
        conn.execute("CREATE OR REPLACE TABLE _match_pairs AS SELECT 1 AS id, 'a@b.com' AS l, 'a@b.com' AS r")
        try:
            out = text.text_match_types(conn, "_match_pairs", "l", "r", kinds={})
            assert isinstance(out, pd.DataFrame)
            assert out["kind"].tolist() == ["email"]
        finally:
            conn.execute("DROP TABLE _match_pairs")

    def test_unused_allow_remote_is_rejected_by_sql(self, conn, pairs):
        with pytest.raises(duckdb.Error, match="use_decide"):
            text.text_match_types(conn, pairs, self.LEFT, self.RIGHT, allow_remote=True)

    def test_error_names_the_dataframe(self, conn, pairs):
        with pytest.raises(duckdb.Error) as error:
            text.text_match_types(conn, pairs, ["mail"], ["mail_r"])
        assert "_anofox_" not in str(error.value) and "the DataFrame" in str(error.value)

    @BOTH
    def test_dedupe_clusters(self, conn, to_frame):
        df = to_frame(pd.DataFrame({
            "id": [1, 2, 3],
            "email": ["ana@example.com", "ana@example.com", "bob@example.org"],
            "phone": ["+49 30 123456", "+49 30 123456", "+49 30 999999"],
        }))
        kinds = {"email": "email", "phone": "phone"}
        out = text.text_dedupe_clusters(conn, df, "id", ["email", "phone"], kinds=kinds, region="DE")
        assert type(out) is type(df)
        cluster = {row["id"]: row["cluster_id"] for row in _records(out)}
        assert cluster[1] == cluster[2] != cluster[3]
        found = text.text_dedupe_clusters(conn, df, "id", ["email", "phone"], kinds=kinds, region="DE",
                                          output="pairs")
        assert len(found) == 1
        assert _leftovers(conn) == 0


class TestTextModelStatus:
    def test_status(self, conn):
        out = text.text_model_status(conn)
        assert isinstance(out, pd.DataFrame)
        assert list(out.columns) == ["model", "task", "status", "path", "size_mb", "languages", "backend", "active"]
        assert "bert-multi" in out["model"].tolist()
        assert all(type(languages) is list for languages in out["languages"])
        assert "de" in out.set_index("model").loc["bert-multi", "languages"]


# ---------------------------------------------------------------------------
# AnofoxConnection
# ---------------------------------------------------------------------------

@pytest.mark.parametrize("name", FUNCTIONS)
def test_connection_method_has_the_functions_signature(name):
    function = inspect.signature(getattr(text, name))
    method = inspect.signature(getattr(AnofoxConnection, name))
    assert list(method.parameters.values())[1:] == list(function.parameters.values())[1:]


def test_connection_methods(conn, pairs):
    assert conn.text_match_score("a@b.com", "a@b.com")["score"] == 1.0
    assert conn.text_embed(None) is None
    assert conn.text_extract(None, "person") is None
    assert len(conn.text_model_status()) > 0
    assert len(conn.text_match_types(pairs, ["mail_l"], ["mail_r"])) == 1
    assert len(conn.text_match_records(pairs, "pair", ["mail_l"], ["mail_r"])) == 2
    assert len(conn.text_dedupe_clusters(pairs, "pair", ["mail_l", "tel_l"], region="DE",
                                         kinds={"mail_l": "email", "tel_l": "phone"})) == 2
    with pytest.raises(duckdb.Error, match="unknown model"):
        conn.text_download_model("nope")
    with pytest.raises(duckdb.Error, match="the source DataFrame"):
        conn.text_map_to_catalogue(pairs, "nope", pairs, "pair", "mail_l")
