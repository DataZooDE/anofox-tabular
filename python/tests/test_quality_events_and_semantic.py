"""
Tests for quality.semantic_check, run_checks_spec and the *_events wrappers, and for
profile.profile_semantic_types. All of them run offline: semantic_check uses Python
stand-ins for the decide functions.
"""

import datetime
import inspect
import json
import sys
from decimal import Decimal
from pathlib import Path
from types import SimpleNamespace

import duckdb
import pytest

sys.path.insert(0, str(Path(__file__).parent.parent / "src"))

pd = pytest.importorskip("pandas")
pl = pytest.importorskip("polars")

from _recording import RecordingConnection, wrapped  # noqa: E402
from anofox import AnofoxConnection, profile, quality, validate  # noqa: E402

BOTH = pytest.mark.parametrize("to_frame", [lambda d: d, pl.from_pandas], ids=["pandas", "polars"])
EVENT_KEYS = ["ds", "kind", "label", "severity", "value", "threshold", "series"]
SPIKE = datetime.date(2026, 3, 10)


# ---------------------------------------------------------------------------
# semantic_check
# ---------------------------------------------------------------------------

@pytest.fixture
def decide_conn(ext_path):
    """The extension plus an instrumented decide_probability; ``calls`` records its arguments."""
    if ext_path is None:
        pytest.skip("Build anofox_tabular or set ANOFOX_EXT_PATH first")
    import anofox

    calls = []

    def probability(text, question, model):
        calls.append((text, question, model))
        return {"yes": 0.9, "no": 0.1}[text]

    with anofox.connect(extension_path=ext_path, allow_unsigned=True) as con:
        con.native.create_function(
            "decide_probability", probability, ["VARCHAR", "VARCHAR", "VARCHAR"], "DOUBLE",
            null_handling="special", side_effects=True,
        )
        con.execute(
            "CREATE MACRO decide_models() AS TABLE "
            "SELECT 'stub' AS model, 'stub' AS provider, 'local' AS mode, true AS is_default"
        )
        yield SimpleNamespace(con=con, calls=calls)


class TestSemanticCheck:
    FRAME = pd.DataFrame({"body": ["yes", "no", "yes", None]})

    @BOTH
    def test_dataframe(self, decide_conn, to_frame):
        result = quality.semantic_check(decide_conn.con, to_frame(self.FRAME), "body", "A refund?", min_rate=0.6)
        assert result["status"] == "pass"
        assert (result["compliant_count"], result["total_count"]) == (2, 3)
        assert result["compliance_rate"] == pytest.approx(2 / 3)
        assert {call[1:] for call in decide_conn.calls} == {("A refund?", "stub")}

    def test_result_keeps_both_thresholds(self, decide_conn):
        """SQL's `threshold` column is the minimum rate; the caller's is `probability_threshold`."""
        result = decide_conn.con.semantic_check(self.FRAME, "body", "A refund?", 0.9, 0.05, model="stub")
        assert result["status"] == "pass"
        assert result["threshold"] == 0.9
        assert result["probability_threshold"] == 0.05
        assert result["min_rate"] == 0.9
        assert (result["column"], result["question"], result["model"], result["allow_remote"]) == (
            "body", "A refund?", "stub", False)

    def test_table_name(self, decide_conn):
        decide_conn.con.execute("CREATE TABLE tickets AS SELECT 'no' AS body")
        assert quality.semantic_check(decide_conn.con, "tickets", "body", "A refund?")["status"] == "fail"

    @pytest.mark.parametrize("model", [None, "stub"])
    def test_sql(self, monkeypatch, model):
        seen = []
        monkeypatch.setattr(quality, "execute", lambda conn, sql, params: seen.append((sql, params)))
        monkeypatch.setattr(quality, "_parse_table_result", lambda cursor, extra: extra)
        quality.semantic_check(None, "tickets", "body", "it's?", allow_remote=True, model=model)
        assert seen == [(
            "SELECT * FROM anofox_tab_semantic_check(?, ?, ?, min_rate := ?::DOUBLE, threshold := ?::DOUBLE, "
            "allow_remote := ?::BOOLEAN" + (", model := ?)" if model else ")"),
            ["tickets", "body", "it's?", 1.0, 0.5, True] + ([model] if model else []),
        )]

    def test_hosted_model_is_refused_by_default(self, decide_conn):
        decide_conn.con.execute(
            "CREATE OR REPLACE MACRO decide_models() AS TABLE "
            "SELECT 'cloud' AS model, 'openai' AS provider, 'remote' AS mode, true AS is_default"
        )
        with pytest.raises(duckdb.Error, match="allow_remote"):
            quality.semantic_check(decide_conn.con, self.FRAME, "body", "A refund?", model="cloud")
        assert decide_conn.calls == []


# ---------------------------------------------------------------------------
# run_checks_spec
# ---------------------------------------------------------------------------

@pytest.fixture
def orders(conn):
    conn.execute("CREATE OR REPLACE TABLE _spec_orders AS SELECT i AS id, DATE '2026-03-01' AS d FROM range(5) t(i)")
    yield "_spec_orders"
    conn.execute("DROP TABLE IF EXISTS _spec_orders")
    conn.execute("DROP TABLE IF EXISTS _spec_results")


def _spec(table):
    return [
        {"check_name": "z_volume", "check_type": "volume", "table_name": table, "lower_threshold": Decimal("1")},
        {"check_name": "a_fresh", "check_type": "freshness", "table_name": table, "column_name": "d",
         "params": {"reference_time": datetime.datetime(2026, 3, 20)}, "upper_threshold": 60},
    ]


class TestRunChecksSpec:
    @pytest.mark.parametrize("form", ["list", "tuple", "json"])
    def test_spec_forms(self, conn, orders, form):
        spec = _spec(orders)
        if form == "tuple":
            spec = tuple(spec)
        elif form == "json":
            spec = json.dumps(spec[:1], default=float)
        rows = quality.run_checks_spec(conn, spec)
        expected = [("z_volume", "pass")] if form == "json" else [("a_fresh", "fail"), ("z_volume", "pass")]
        assert [(row["check_name"], row["status"]) for row in rows] == expected
        assert set(rows[0]) == {"run_ts", "check_name", "check_type", "table_name", "column_name", "identifier",
                                "value", "lower_threshold", "upper_threshold", "status", "message"}

    def test_result_table(self, conn, orders):
        for _ in range(2):
            rows = conn.run_checks_spec(_spec(orders), result_table="_spec_results")
            assert [row["check_name"] for row in rows] == ["a_fresh", "z_volume"]
        assert conn.execute("SELECT count(*), count(DISTINCT run_ts) FROM _spec_results").fetchall() == [(4, 2)]

    @pytest.mark.parametrize("spec", [b"[]", {"check_name": "x"}, None, 3, ["volume"]])
    def test_invalid_spec(self, spec):
        with pytest.raises(TypeError, match="spec"):
            quality.run_checks_spec(None, spec)


# ---------------------------------------------------------------------------
# *_events
# ---------------------------------------------------------------------------

@pytest.fixture(scope="module")
def daily():
    """10 rows on each day (2026-03-06 has none), then a spike with bad values on 2026-03-10."""
    days = [datetime.datetime(2026, 3, day) for day in range(1, 10) if day != 6 for _ in range(10)]
    days += [datetime.datetime(2026, 3, 10)] * 60
    return pd.DataFrame({"day": days, "state": ["ok"] * 80 + ["bad"] * 60, "n": range(140)})


class TestEvents:
    def _check(self, events, kind):
        assert [list(event) for event in events] == [EVENT_KEYS]
        [event] = events
        assert (event["ds"], event["kind"], event["severity"]) == (SPIKE, kind, "alarm")
        assert "_anofox_" not in repr(event)

    @BOTH
    def test_dataframes(self, conn, daily, to_frame):
        df = to_frame(daily)
        self._check(quality.rel_count_change_events(conn, df, "day"), "rel_count_change")
        self._check(quality.metric_anomaly_iqr_events(conn, df, "day"), "metric_anomaly_iqr")
        self._check(quality.rolling_values_in_set_events(conn, df, "state", ["ok"], "day"), "rolling_values_in_set")

    def test_table_and_date_range(self, conn, daily):
        conn.register("_events_view", daily)
        try:
            conn.execute("CREATE OR REPLACE TABLE _events_daily AS SELECT * FROM _events_view")
            args = {"start_date": "2026-03-08", "end_date": datetime.date(2026, 3, 10)}
            self._check(conn.rel_count_change_events("_events_daily", "day", **args), "rel_count_change")
            self._check(conn.metric_anomaly_iqr_events("_events_daily", "day", **args), "metric_anomaly_iqr")
            self._check(conn.rolling_values_in_set_events("_events_daily", "state", ["ok"], "day", **args),
                        "rolling_values_in_set")
        finally:
            conn.unregister("_events_view")
            conn.execute("DROP TABLE IF EXISTS _events_daily")

    def test_passing_dates_are_no_events(self, conn, daily):
        for events in (
            quality.rel_count_change_events(conn, daily, "day", reference_date="2026-03-09"),
            quality.metric_anomaly_iqr_events(conn, daily, "day", reference_date="2026-03-09"),
            quality.rolling_values_in_set_events(conn, daily, "state", ["ok"], "day", reference_date="2026-03-09"),
        ):
            assert events == []

    def test_fill_missing_days(self, conn, daily):
        """The empty 2026-03-06 lowers the baseline average, so the change grows."""
        def change(**kwargs):
            return quality.rel_count_change(conn, daily, "day", **kwargs)["rel_change"]

        def value(**kwargs):
            return quality.rel_count_change_events(conn, daily, "day", **kwargs)[0]["value"]

        for measure in (change, value):
            assert measure() == measure(fill_missing_days=False) == pytest.approx(5.0)
            assert measure(fill_missing_days=True) == pytest.approx(6.0)

    def test_invalid_mode(self):
        with pytest.raises(ValueError, match="mode must be"):
            quality.metric_anomaly_iqr_events(None, "t", "day", mode="sideways")


RANGE = {"start_date": "2026-03-01", "end_date": "2026-03-02"}
RANGE_SQL = ", start_date := ?::DATE, end_date := ?::DATE"


class TestGeneratedSql:
    """The SQL and bound values, on a plain DuckDB: no extension needed."""

    @pytest.mark.parametrize("name,args,head,params", [
        ("rel_count_change_events", ("orders", "day"),
         "?, ?, ?::VARCHAR, ?::BIGINT, ?::DOUBLE, ?::DOUBLE, ?::DATE",
         ["orders", "day", None, 7, -0.5, 0.5, None]),
        ("metric_anomaly_iqr_events", ("orders", "day", "n", 14, 2.0, "UPPER"),
         "?, ?, ?::VARCHAR, ?::BIGINT, ?::DOUBLE, ?, ?::DATE",
         ["orders", "day", "n", 14, 2.0, "upper", None]),
        ("rolling_values_in_set_events", ("orders", "state", ["ok", 1], "day"),
         "?, ?, ?::VARCHAR[], ?, ?::BIGINT, ?::DOUBLE, ?::DATE",
         ["orders", "state", ["ok", "1"], "day", 7, 1.0, None]),
    ])
    def test_events(self, name, args, head, params):
        recorder = RecordingConnection("SELECT DATE '2026-03-01' AS ds, 'alarm' AS severity")
        rows = getattr(wrapped(recorder), name)(*args)
        assert rows == [{"ds": datetime.date(2026, 3, 1), "severity": "alarm"}]
        assert recorder.extension_call == (f"SELECT * FROM anofox_tab_{name}({head})", params)
        recorder.assert_no_pending_result()

        recorder = RecordingConnection()
        getattr(quality, name)(recorder, *args, **RANGE)
        assert recorder.extension_call == (
            f"SELECT * FROM anofox_tab_{name}({head}{RANGE_SQL})", params + ["2026-03-01", "2026-03-02"])

    @pytest.mark.parametrize("name", ["rel_count_change", "rel_count_change_events"])
    def test_fill_missing_days(self, name):
        for fill in (False, True):
            recorder = RecordingConnection("SELECT 'pass' AS status")
            getattr(quality, name)(recorder, "orders", "day", fill_missing_days=fill)
            assert recorder.extension_call[0].endswith(", fill_missing_days := true)") is fill

    def test_dataframe_is_staged_as_temp_table(self):
        recorder = RecordingConnection()
        quality.rel_count_change_events(recorder, pd.DataFrame({"day": [datetime.date(2026, 3, 1)]}), "day")
        [(table, temporary)] = recorder.staged
        assert temporary and recorder.extension_call[1][0] == table
        assert recorder.tables() == []

    def test_run_checks_spec(self):
        recorder = RecordingConnection("SELECT 'z_volume' AS check_name")
        spec = [{"check_name": "it's", "lower_threshold": Decimal("1.5"), "upper_threshold": 2,
                 "params": {"day": datetime.date(2026, 3, 1)}}]
        assert quality.run_checks_spec(recorder, spec) == [{"check_name": "z_volume"}]
        sql, [document] = recorder.extension_call
        assert sql == ("SELECT * FROM anofox_tab_run_checks_spec(?) "
                       "ORDER BY check_name NULLS LAST, identifier NULLS LAST")
        [check] = json.loads(document)
        assert check["check_name"] == "it's" and check["params"] == {"day": "2026-03-01"}
        assert float(check["lower_threshold"]) == 1.5
        recorder.assert_no_pending_result()

    def test_run_checks_spec_passes_json_through(self):
        recorder = RecordingConnection()
        quality.run_checks_spec(recorder, "[]")
        assert recorder.extension_call[1] == ["[]"]


def test_phonenumber_aliases():
    """The SQL functions are called phonenumber_*; the wrappers have both names."""
    for name in ("is_valid", "parse", "format", "region"):
        assert getattr(validate, f"phonenumber_{name}") is getattr(validate, f"phone_{name}")


# ---------------------------------------------------------------------------
# profile_semantic_types
# ---------------------------------------------------------------------------

class TestProfileSemanticTypes:
    FRAME = pd.DataFrame({
        "email": ["a@example.com", "b@example.org"], "id": [1, 2],
        "iban": ["DE89370400440532013000", "GB82WEST12345698765432"],
    })

    @BOTH
    def test_validators_without_decide(self, conn, to_frame):
        df = to_frame(self.FRAME)
        out = profile.profile_semantic_types(conn, df, columns=["email", "iban"], use_decide=False)
        assert type(out) is type(df)
        assert dict(zip(out["column_name"], out["semantic_type"])) == {"email": "email", "iban": "iban"}
        assert set(out["method"]) == {"validator"}

    def test_single_column_method(self, conn):
        out = conn.profile_semantic_types(self.FRAME, "email", use_decide=False)
        assert out["column_name"].tolist() == ["email"]

    @pytest.fixture
    def sql(self, monkeypatch):
        seen = []

        def fetch_frame(conn, query, params, df_type):
            assert query.count("?") == len(params)
            seen.append((query, params))
            return pd.DataFrame()

        monkeypatch.setattr(profile, "fetch_frame", fetch_frame)
        return seen

    @pytest.mark.parametrize("use_decide", [False, True])
    @pytest.mark.parametrize("allow_remote", [False, True])
    def test_unset_decide_options_are_left_out(self, sql, use_decide, allow_remote):
        """SQL rejects a decide option it does not use, also one set to its default."""
        profile.profile_semantic_types(None, "t", use_decide=use_decide, allow_remote=allow_remote)
        assert sql == [(
            "SELECT * FROM anofox_tab_profile_semantic_types(?, sample_size := ?::BIGINT, "
            "use_decide := ?::BOOLEAN" + (", allow_remote := true)" if allow_remote else ")"),
            ["t", 200, use_decide],
        )]

    def test_options(self, sql):
        profile.profile_semantic_types(None, "t", columns=0, labels="city", sample_size=5, model="stub")
        profile.profile_semantic_types(None, "t", labels=("city", "country"))
        assert ["0"] in sql[0][1] and ["city"] in sql[0][1] and "stub" in sql[0][1] and 5 in sql[0][1]
        assert ["city", "country"] in sql[1][1]


@pytest.mark.parametrize("module,name", [
    (quality, "semantic_check"), (quality, "run_checks_spec"), (quality, "rel_count_change_events"),
    (quality, "metric_anomaly_iqr_events"), (quality, "rolling_values_in_set_events"),
    (profile, "profile_semantic_types"),
])
def test_connection_method_has_the_functions_signature(module, name):
    function = inspect.signature(getattr(module, name))
    method = inspect.signature(getattr(AnofoxConnection, name))
    assert list(method.parameters.values())[1:] == list(function.parameters.values())[1:]


def test_connect_errors_are_duckdb_errors(conn):
    """A misspelled column keeps DuckDB's exception type and names the DataFrame."""
    with pytest.raises(duckdb.Error, match="the DataFrame"):
        quality.rel_count_change_events(conn, pd.DataFrame({"d": [datetime.date(2026, 1, 1)]}), "day")
