"""
Tests for _utils.py — no extension binary required.
"""

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).parent.parent / "src"))

from anofox._utils import detect_df_type, drop_df_table, register_df_as_table, relation_to_dataframe

pandas = pytest.importorskip("pandas")
polars = pytest.importorskip("polars")
duckdb = pytest.importorskip("duckdb")


# ---------------------------------------------------------------------------
# detect_df_type
# ---------------------------------------------------------------------------

class TestDetectDfType:
    def test_pandas_dataframe(self):
        import pandas as pd
        df = pd.DataFrame({"a": [1, 2, 3]})
        assert detect_df_type(df) == "pandas"

    def test_polars_dataframe(self):
        import polars as pl
        df = pl.DataFrame({"a": [1, 2, 3]})
        assert detect_df_type(df) == "polars"

    def test_raises_for_plain_dict(self):
        with pytest.raises(TypeError, match="pandas or polars"):
            detect_df_type({"a": [1, 2, 3]})

    def test_raises_for_list(self):
        with pytest.raises(TypeError, match="pandas or polars"):
            detect_df_type([[1, 2], [3, 4]])

    def test_raises_for_string(self):
        with pytest.raises(TypeError):
            detect_df_type("my_table")

    def test_raises_for_none(self):
        with pytest.raises(TypeError):
            detect_df_type(None)

    @pytest.mark.parametrize("lib", ["pandas", "polars"])
    def test_raises_for_series(self, lib):
        mod = pytest.importorskip(lib)
        with pytest.raises(TypeError, match=r"Series.*to_frame"):
            detect_df_type(mod.Series("email", ["ana@example.com", "bad-email"]) if lib == "polars"
                           else mod.Series(["ana@example.com", "bad-email"], name="email"))

    def test_accepts_dataframe_subclass(self):
        import pandas as pd

        class Orders(pd.DataFrame):
            pass

        assert detect_df_type(Orders({"order_id": [1, 2]})) == "pandas"


# ---------------------------------------------------------------------------
# register_df_as_table
# ---------------------------------------------------------------------------

class TestRegisterDfAsTable:
    def _make_conn(self):
        return duckdb.connect(":memory:")

    def test_registers_pandas_df(self):
        import pandas as pd
        conn = self._make_conn()
        df = pd.DataFrame({"x": [1, 2, 3], "y": ["a", "b", "c"]})
        name = register_df_as_table(conn, df)
        assert isinstance(name, str)
        result = conn.execute(f"SELECT count(*) FROM {name}").fetchone()
        assert result[0] == 3

    def test_registers_polars_df(self):
        import polars as pl
        conn = self._make_conn()
        df = pl.DataFrame({"x": [10, 20], "y": [1.5, 2.5]})
        name = register_df_as_table(conn, df)
        result = conn.execute(f"SELECT count(*) FROM {name}").fetchone()
        assert result[0] == 2

    def test_custom_name(self):
        import pandas as pd
        conn = self._make_conn()
        df = pd.DataFrame({"a": [1]})
        name = register_df_as_table(conn, df, name="my_table")
        assert name == "my_table"
        result = conn.execute("SELECT count(*) FROM my_table").fetchone()
        assert result[0] == 1

    def test_generated_name_is_unique(self):
        import pandas as pd
        conn = self._make_conn()
        df = pd.DataFrame({"a": [1]})
        name1 = register_df_as_table(conn, df)
        name2 = register_df_as_table(conn, df)
        assert name1 != name2

    def test_filtered_pandas_df_adds_no_index_column(self):
        import pandas as pd
        conn = self._make_conn()
        df = pd.DataFrame({"x": [1, 2, 3, 4]}, index=[10, 40, 20, 30])
        filtered = df[df["x"] != 2]  # index [10, 20, 30], not a RangeIndex
        name = register_df_as_table(conn, filtered)
        columns = [r[0] for r in conn.execute(f'DESCRIBE "{name}"').fetchall()]
        assert columns == ["x"]

    def test_named_index_is_not_copied(self):
        import pandas as pd
        conn = self._make_conn()
        df = pd.DataFrame({"x": [1, 2]}, index=pd.Index([7, 9], name="key"))
        name = register_df_as_table(conn, df)
        columns = [r[0] for r in conn.execute(f'DESCRIBE "{name}"').fetchall()]
        assert columns == ["x"]


class TestTempTableStaging:
    """A DataFrame is staged in the session's TEMP catalog, never in the database file."""

    def _frame(self, library="pandas"):
        import pandas as pd
        import polars as pl
        return (pd if library == "pandas" else pl).DataFrame({"email": ["a@example.com", "b@example.com"]})

    @pytest.mark.parametrize("library", ["pandas", "polars"])
    def test_table_is_temporary(self, library):
        with duckdb.connect(":memory:") as conn:
            name = register_df_as_table(conn, self._frame(library))
            assert conn.execute(
                "SELECT temporary FROM duckdb_tables() WHERE table_name = ?", [name]).fetchall() == [(True,)]

    @pytest.mark.parametrize("library", ["pandas", "polars"])
    def test_read_only_database_is_not_modified(self, tmp_path, library):
        path = tmp_path / "customers.duckdb"
        with duckdb.connect(str(path)) as conn:
            conn.execute("CREATE TABLE customers AS SELECT 1 AS id").fetchall()
        before = path.read_bytes()
        with duckdb.connect(str(path), read_only=True) as conn:
            name = register_df_as_table(conn, self._frame(library))
            assert conn.execute(f'SELECT count(*) FROM "{name}"').fetchall() == [(2,)]
            drop_df_table(conn, name)
            assert conn.execute("SELECT table_name FROM duckdb_tables()").fetchall() == [("customers",)]
        assert path.read_bytes() == before
        assert [p.name for p in tmp_path.iterdir()] == ["customers.duckdb"]

    def test_drop_leaves_a_persistent_table_of_the_same_name(self, tmp_path):
        with duckdb.connect(str(tmp_path / "db.duckdb")) as conn:
            conn.execute("CREATE TABLE customers AS SELECT 7 AS id").fetchall()
            register_df_as_table(conn, self._frame(), name="customers")
            assert conn.execute("SELECT count(*) FROM customers").fetchall() == [(2,)]
            drop_df_table(conn, "customers")
            assert conn.execute("SELECT id FROM customers").fetchall() == [(7,)]
            drop_df_table(conn, "customers")  # nothing staged: still not the caller's table
            assert conn.execute("SELECT id FROM customers").fetchall() == [(7,)]

    def test_view_is_unregistered_when_staging_fails(self):
        with duckdb.connect(":memory:") as conn:
            conn.execute("CREATE TEMP TABLE taken AS SELECT 1 AS a").fetchall()
            with pytest.raises(duckdb.CatalogException):
                register_df_as_table(conn, self._frame(), name="taken")
            assert conn.execute(
                "SELECT count(*) FROM duckdb_views() WHERE view_name = 'taken_v'").fetchall() == [(0,)]


# ---------------------------------------------------------------------------
# relation_to_dataframe
# ---------------------------------------------------------------------------

class TestRelationToDataframe:
    def _make_conn(self):
        return duckdb.connect(":memory:")

    def test_to_pandas(self):
        import pandas as pd
        conn = self._make_conn()
        rel = conn.sql("SELECT 1 AS x, 'hello' AS y")
        result = relation_to_dataframe(rel, "pandas")
        assert isinstance(result, pd.DataFrame)
        assert list(result.columns) == ["x", "y"]
        assert result["x"].iloc[0] == 1

    def test_to_polars(self):
        import polars as pl
        conn = self._make_conn()
        rel = conn.sql("SELECT 42 AS n")
        result = relation_to_dataframe(rel, "polars")
        assert isinstance(result, pl.DataFrame)
        assert result["n"][0] == 42

    def test_pandas_roundtrip(self):
        import pandas as pd
        conn = self._make_conn()
        original = pd.DataFrame({"col": [1, 2, 3]})
        name = register_df_as_table(conn, original)
        rel = conn.sql(f"SELECT * FROM {name}")
        restored = relation_to_dataframe(rel, "pandas")
        assert list(restored["col"]) == [1, 2, 3]

    def test_polars_roundtrip(self):
        import polars as pl
        conn = self._make_conn()
        original = pl.DataFrame({"val": [10, 20, 30]})
        name = register_df_as_table(conn, original)
        rel = conn.sql(f"SELECT * FROM {name}")
        restored = relation_to_dataframe(rel, "polars")
        assert restored["val"].to_list() == [10, 20, 30]
