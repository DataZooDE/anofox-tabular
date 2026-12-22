"""
Tests for anofox.postal.

Parsing needs the ~500 MB libpostal data, so the result shapes are tested on a plain
DuckDB connection with macros standing in for the SQL functions. A plain connection
without them raises the same CatalogException as a build without libpostal.
"""

import inspect
import sys
from pathlib import Path

import duckdb
import pytest

sys.path.insert(0, str(Path(__file__).parent.parent / "src"))

pd = pytest.importorskip("pandas")
pl = pytest.importorskip("polars")

from anofox import AnofoxConnection, postal  # noqa: E402
from anofox._table import is_missing  # noqa: E402

FUNCTIONS = ["postal_parse_address", "postal_expand_address", "postal_load_data", "postal_status"]
BOTH = pytest.mark.parametrize("to_frame", [lambda d: d, pl.from_pandas], ids=["pandas", "polars"])


@pytest.fixture
def plain_conn():
    with duckdb.connect() as con:
        yield con


@pytest.fixture
def stub_conn(plain_conn):
    plain_conn.execute(
        "CREATE MACRO anofox_tab_postal_parse_address(a) AS "
        "CASE WHEN a IS NULL THEN NULL ELSE {'road': lower(a), 'city': NULL::VARCHAR} END"
    )
    plain_conn.execute(
        "CREATE MACRO anofox_tab_postal_expand_address(a) AS "
        "CASE WHEN a IS NULL THEN NULL ELSE [lower(a), a] END"
    )
    plain_conn.execute("CREATE MACRO anofox_tab_postal_load_data() AS true")
    plain_conn.execute(
        "CREATE MACRO anofox_tab_postal_status() AS TABLE "
        "SELECT false AS initialized, false AS data_present, '/tmp/libpostal' AS data_dir"
    )
    return plain_conn


class TestResults:
    def test_scalars(self, stub_conn):
        assert postal.postal_parse_address(stub_conn, "Main St") == {"road": "main st", "city": None}
        expanded = postal.postal_expand_address(stub_conn, "Main St")
        assert expanded == ["main st", "Main St"] and type(expanded) is list
        assert postal.postal_load_data(stub_conn) is True

    def test_expand_converts_a_tuple(self, monkeypatch):
        monkeypatch.setattr(postal, "fetch_one", lambda *args: ("main street", "main saint"))
        assert postal.postal_expand_address(None, "main st") == ["main street", "main saint"]

    @pytest.mark.parametrize("missing", [None, float("nan"), pd.NA])
    def test_missing_is_none(self, stub_conn, missing):
        assert postal.postal_parse_address(stub_conn, missing) is None
        assert postal.postal_expand_address(stub_conn, missing) is None

    @BOTH
    def test_dataframes(self, stub_conn, to_frame):
        df = to_frame(pd.DataFrame({'ad"dr': ["Main St", None]}))
        parsed = postal.postal_parse_address(stub_conn, df, column='ad"dr')
        assert type(parsed) is type(df)
        first, second = parsed["postal_parse_address"]
        assert first == {"road": "main st", "city": None}
        assert is_missing(second)
        first, second = postal.postal_expand_address(stub_conn, df, column='ad"dr')["postal_expand_address"]
        assert list(first) == ["main st", "Main St"]
        assert second is None

    def test_status(self, stub_conn):
        assert postal.postal_status(stub_conn) == {
            "initialized": False, "data_present": False, "data_dir": "/tmp/libpostal"
        }
        # register() raises on DuckDB 2.0 while a result is still open.
        stub_conn.register("_probe", pd.DataFrame({"a": [1]}))

    @pytest.mark.parametrize("name", FUNCTIONS[:2])
    def test_input_errors(self, stub_conn, name):
        function = getattr(postal, name)
        with pytest.raises(ValueError, match="'column' is required"):
            function(stub_conn, pd.DataFrame({"a": ["x"]}))
        with pytest.raises(TypeError, match="got int"):
            function(stub_conn, 3)


class TestWithoutLibpostal:
    @pytest.mark.parametrize("call", [
        lambda con: postal.postal_parse_address(con, "Main St"),
        lambda con: postal.postal_expand_address(con, "Main St"),
        lambda con: postal.postal_parse_address(con, pd.DataFrame({"a": ["Main St"]}), column="a"),
        lambda con: postal.postal_expand_address(con, pl.DataFrame({"a": ["Main St"]}), column="a"),
        lambda con: postal.postal_load_data(con),
        lambda con: postal.postal_status(con),
    ], ids=["parse", "expand", "parse_df", "expand_df", "load", "status"])
    def test_missing_function_explains_the_build(self, plain_conn, call):
        with pytest.raises(RuntimeError, match="libpostal is not available") as error:
            call(plain_conn)
        assert "Windows" in str(error.value) and "ANOFOX_TABULAR_NO_LIBPOSTAL=1" in str(error.value)
        assert isinstance(error.value.__cause__, duckdb.CatalogException)

    @pytest.mark.parametrize("message", [
        # The excerpt of the query names the postal function, the error does not.
        "Catalog Error: Table with name customers does not exist!\n\n"
        "LINE 1: SELECT anofox_tab_postal_parse_address(a) FROM customers\n                 ^",
        "Catalog Error: Scalar Function with name lowr does not exist!",
    ])
    def test_unrelated_catalog_errors_pass_through(self, monkeypatch, message):
        def fetch_one(*args):
            raise duckdb.CatalogException(message)

        monkeypatch.setattr(postal, "fetch_one", fetch_one)
        with pytest.raises(duckdb.CatalogException):
            postal.postal_parse_address(None, "Main St")

    def test_other_errors_pass_through(self, monkeypatch):
        def fetch_one(*args):
            raise duckdb.InvalidInputException("anofox_tab_postal_auto_download is false")

        monkeypatch.setattr(postal, "fetch_one", fetch_one)
        with pytest.raises(duckdb.InvalidInputException):
            postal.postal_load_data(None)


def _has_postal(conn):
    return conn.execute(
        "SELECT count(*) FROM duckdb_functions() WHERE function_name = 'anofox_tab_postal_status'"
    ).fetchall()[0][0] > 0


def test_live_status(conn):
    """postal_status never downloads the libpostal data."""
    if not _has_postal(conn):
        with pytest.raises(RuntimeError, match="libpostal is not available"):
            conn.postal_status()
        return
    assert list(conn.postal_status()) == ["initialized", "data_present", "data_dir"]


def test_live_null_needs_no_data(conn):
    assert conn.postal_parse_address(None) is None
    assert conn.postal_expand_address(None) is None


@pytest.mark.parametrize("name", FUNCTIONS)
def test_connection_method_has_the_functions_signature(name):
    function = inspect.signature(getattr(postal, name))
    method = inspect.signature(getattr(AnofoxConnection, name))
    assert list(method.parameters.values())[1:] == list(function.parameters.values())[1:]
