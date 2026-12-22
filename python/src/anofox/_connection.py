"""
AnofoxConnection — thin wrapper around a DuckDB connection with the
anofox_tabular extension pre-loaded.
"""

from __future__ import annotations

import os
from collections.abc import Mapping
from contextlib import contextmanager
from pathlib import Path
from typing import Any, Iterator, Optional, Sequence, Union

import duckdb

from . import postal as _postal
from . import profile as _profile
from . import quality as _quality
from . import text as _text
from ._loader import AnofoxLoader, _DEFAULT_S3_BASE, _load_file
from ._sql import bind_params, execute, fetch_one, finish, quote_ident, run
from ._table import DataFrame, TableLike

_TELEMETRY_OPT_OUT = "DATAZOO_DISABLE_TELEMETRY"


def _open_database(database: str, allow_unsigned: bool) -> Any:
    """``duckdb.connect()``, with ``allow_unsigned_extensions`` left at its strict default unless asked."""
    config: dict[str, Any] = {"allow_unsigned_extensions": "true"} if allow_unsigned else {}
    return duckdb.connect(database, config=config)


@contextmanager
def _telemetry_opt_out(active: bool) -> Iterator[None]:
    """
    Opt out of telemetry through the environment for the block, if *active*.

    Loading the extension already sends an event; the setting
    ``anofox_telemetry_enabled`` exists only after that.
    """
    if not active:
        yield
        return
    previous = os.environ.get(_TELEMETRY_OPT_OUT)
    os.environ[_TELEMETRY_OPT_OUT] = "1"
    try:
        yield
    finally:
        if previous is None:
            os.environ.pop(_TELEMETRY_OPT_OUT, None)
        else:
            os.environ[_TELEMETRY_OPT_OUT] = previous


def _describe_table(conn: Any, name: str) -> tuple[str, list[tuple[str, str]]]:
    """
    Return ``(table_sql, [(column, type), ...])`` for the table *name* refers to.

    *name* is a table name as DuckDB resolves it in a query (the search path
    decides between same-named tables in different schemas), or a qualified
    ``"schema.table"`` / ``"catalog.schema.table"``. A name that is itself a
    table (even one containing dots) wins over the qualified reading.
    """
    def describe(table_sql: str) -> list[tuple[str, str]]:
        return [(row[0], row[1]) for row in conn.execute(f"DESCRIBE {table_sql}").fetchall()]

    table_sql = quote_ident(name)
    try:
        return table_sql, describe(table_sql)
    except duckdb.CatalogException:
        parts = name.split(".")
        if not 2 <= len(parts) <= 3 or not all(parts):
            raise
    table_sql = ".".join(quote_ident(part) for part in parts)
    return table_sql, describe(table_sql)


class AnofoxConnection:
    """
    A DuckDB connection with the anofox_tabular extension loaded.

    Use :func:`anofox.connect` to create instances rather than calling
    this constructor directly.

    Supports the context-manager protocol::

        with anofox.connect() as conn:
            result = conn.execute("SELECT anofox_tab_email_is_valid('hi@example.com')")
    """

    def __init__(
        self,
        database: str = ":memory:",
        extension_path: Optional[str] = None,
        allow_unsigned: Optional[bool] = None,
        duckdb_version: Optional[str] = None,
        s3_base_url: str = _DEFAULT_S3_BASE,
        offline: bool = False,
    ) -> None:
        self._offline = bool(offline)
        loader = AnofoxLoader(
            extension_name="anofox_tabular",
            s3_base_url=s3_base_url,
            duckdb_version=duckdb_version,
            offline=self._offline,
        )
        self._conn = self._open(database, extension_path, allow_unsigned)
        try:
            with _telemetry_opt_out(self._offline):
                # "local", "community", "download" or "cache": where the extension came from.
                self._extension_source = self._load(loader, database, extension_path, allow_unsigned)
            if self._offline:
                self._disable_network_settings()
        except BaseException:
            self._conn.close()
            raise

    def _open(self, database: str, extension_path: Optional[str], allow_unsigned: Optional[bool]) -> Any:
        """Open *database*, with unsigned extensions allowed only for ``allow_unsigned=True``."""
        try:
            return _open_database(database, bool(allow_unsigned))
        except duckdb.Error as exc:
            # DuckDB requires one configuration for all connections of a process to
            # a database: an earlier connect() may have reopened it for an unsigned build.
            may_allow = allow_unsigned is None and (
                not self._offline or bool(extension_path and Path(extension_path).is_file())
            )
            if not may_allow or "different configuration" not in str(exc):
                raise
            return _open_database(database, True)

    def _load(
        self,
        loader: AnofoxLoader,
        database: str,
        extension_path: Optional[str],
        allow_unsigned: Optional[bool],
    ) -> str:
        """
        Load the extension and return its source.

        With ``allow_unsigned=None`` the database is reopened with unsigned
        extensions allowed when DuckDB refuses the caller's local build, or the
        direct download (checksum-verified unless the caller set
        ``ANOFOX_ALLOW_INSECURE_DOWNLOAD``), as unsigned.
        """
        try:
            return loader.load_into(self._conn, local_path=extension_path)
        except Exception:
            if allow_unsigned is not None or loader.rejected_unsigned is None:
                raise
        path, source = loader.rejected_unsigned
        self._conn.close()
        self._conn = _open_database(database, True)
        _load_file(self._conn, path)
        return source

    def _disable_network_settings(self) -> None:
        """Turn off telemetry and automatic downloads for every connection to this database."""
        # GLOBAL: a plain SET would not reach the cursors of this connection.
        for setting in ("anofox_telemetry_enabled", "anofox_tab_text_auto_download"):
            run(self._conn, f"SET GLOBAL {setting} = false")
        # Not in every build, and the NER setting normally follows the text setting.
        rows = execute(
            self._conn,
            "SELECT name FROM duckdb_settings() WHERE lower(value) <> 'false' "
            "AND name IN ('anofox_ner_auto_download', 'anofox_tab_postal_auto_download')",
        ).fetchall()
        finish(self._conn)
        for (setting,) in rows:
            run(self._conn, f"SET GLOBAL {setting} = false")

    # ------------------------------------------------------------------
    # Context manager
    # ------------------------------------------------------------------

    def __enter__(self) -> "AnofoxConnection":
        return self

    def __exit__(self, *args: Any) -> None:
        self.close()

    # ------------------------------------------------------------------
    # Delegation to underlying duckdb connection
    # ------------------------------------------------------------------

    def execute(self, query: str, parameters: Any = None) -> Any:
        """
        Execute a SQL statement and return the DuckDB result object.

        On DuckDB 2.0 the result stays open until a fetch returns no more
        rows (``fetchone()`` on a one-row result does not end it). The other
        methods of this class, and the anofox functions taking this
        connection, first run such a pending result to its end, so a partly
        read result never blocks them.

        numpy scalars among *parameters* (a value taken from a DataFrame,
        such as ``df["a"].max()``) are bound as the equivalent Python values.
        """
        if parameters is not None:
            return self._conn.execute(query, bind_params(parameters))
        return self._conn.execute(query)

    def complete(self) -> None:
        """Run the pending result of :meth:`execute` to its end (no-op on DuckDB 1.x)."""
        finish(self._conn)

    def sql(self, query: str) -> Any:
        """Execute a SQL statement and return a DuckDB relation."""
        finish(self._conn)
        return self._conn.sql(query)

    def register(self, name: str, df: Any) -> None:
        """Register a DataFrame as a named view."""
        finish(self._conn)
        self._conn.register(name, df)

    def unregister(self, name: str) -> None:
        """Remove a previously registered view."""
        finish(self._conn)
        self._conn.unregister(name)

    def close(self) -> None:
        """Close the underlying DuckDB connection."""
        self._conn.close()

    @property
    def native(self) -> duckdb.DuckDBPyConnection:
        """Access the underlying DuckDB connection directly."""
        return self._conn

    @property
    def offline(self) -> bool:
        """True if the connection was opened with ``offline=True`` (read-only)."""
        return self._offline

    # ------------------------------------------------------------------
    # High-level convenience methods
    # ------------------------------------------------------------------

    def is_extension_loaded(self) -> bool:
        """Return True if the anofox_tabular extension is loaded."""
        count = fetch_one(
            self._conn,
            "SELECT count(*) FROM duckdb_functions() WHERE function_name LIKE 'anofox_%'",
        )
        return count is not None and count > 0

    def profile(self, df_or_table: Any) -> Any:
        """
        Profile a DataFrame or named table.

        Returns a DataFrame with per-column quality metrics: null_rate,
        distinct_count, and row volume. The DataFrame is a polars DataFrame
        when *df_or_table* is one, else a pandas DataFrame.

        Parameters
        ----------
        df_or_table:
            A pandas/polars DataFrame, a pyarrow Table or a table name. The name is
            resolved like in a query (the search path picks among same-named
            tables in different schemas); ``"schema.table"`` names a table in
            another schema. An unknown table raises ``duckdb.CatalogException``.
        """
        from ._table import output_df_type, table_inputs

        with table_inputs(self, df_or_table) as (table_name,):
            # DESCRIBE resolves the name like any query does (search path,
            # "schema.table"), so a same-named table in another schema is not
            # mixed in, as it would be with a lookup in information_schema.
            table_sql, cols_result = _describe_table(self._conn, table_name)

            # Volume (total rows)
            total = fetch_one(self._conn, f"SELECT count(*) FROM {table_sql}")

            rows = []
            for col_name, col_type in cols_result:
                col_sql = quote_ident(col_name)
                null_count = fetch_one(
                    self._conn, f"SELECT count(*) FROM {table_sql} WHERE {col_sql} IS NULL"
                )
                distinct_count = fetch_one(
                    self._conn, f"SELECT count(DISTINCT {col_sql}) FROM {table_sql}"
                )

                null_rate = null_count / total if total > 0 else 0.0
                rows.append({
                    "column": col_name,
                    "type": col_type,
                    "row_count": total,
                    "null_count": null_count,
                    "null_rate": round(null_rate, 4),
                    "distinct_count": distinct_count,
                    "distinct_rate": round(distinct_count / total if total > 0 else 0.0, 4),
                })

            return _rows_to_frame(
                rows,
                ["column", "type", "row_count", "null_count", "null_rate",
                 "distinct_count", "distinct_rate"],
                output_df_type(df_or_table),
            )

    def validate(
        self,
        df: Any,
        schema: dict,
        include_nulls: bool = False,
        id_column: Optional[str] = None,
    ) -> "ValidationResult":
        """
        Validate a DataFrame against a schema of rules.

        Parameters
        ----------
        df:
            pandas or polars DataFrame.
        schema:
            Mapping of ``{column_name: rule}`` where each rule is an
            :class:`~anofox.validate.EmailRule` or
            :class:`~anofox.validate.PhoneRule`
            (``PhoneRule(region_column="country")`` reads each row's region
            from a column of *df*). Any other rule (including a plain string
            such as ``"email"``) raises :class:`TypeError`. A key (or a
            ``region_column``) that is not a column of *df* raises
            :class:`ValueError`.
        include_nulls:
            ``False`` (default): a missing value (``None``, ``NaN``, ``null``)
            is skipped, as in SQL (the check functions return NULL for it)
            and the row-wise helpers in :mod:`anofox.validate`. ``True``:
            report each missing value as a failure, with the rule name
            followed by ``" missing"`` (e.g. ``"email(regex) missing"``).
            A value the check cannot judge, such as a phone number with an
            unknown region code or country code (the SQL check returns NULL
            for it), is always a failure, with the rule name followed by
            ``" not judged"`` (e.g. ``"phone(DE) not judged"``).
        id_column:
            Optional column of *df* holding the business key (e.g.
            ``"customer_id"``). Its value of each failing row is added to the
            failures in a column of that name, directly after ``row_id``. A
            name that is not a column of *df*, or that is one of the failure
            columns (``column``, ``row_id``, ``value``, ``rule``), raises
            :class:`ValueError`.

        Returns
        -------
        ValidationResult
            Contains ``passed`` (bool) and ``failures``, a DataFrame (polars
            for a polars *df*, else pandas) with the
            columns ``column``, ``row_id``, (*id_column*,) ``value`` and ``rule``.
            ``row_id`` identifies the failing row of *df*: its index label for
            a pandas DataFrame, its 0-based row position for a polars DataFrame.
            Failures are ordered by schema key, then row.
        """
        from .validate import EmailRule, PhoneRule
        from ._table import check_columns, column_label
        from ._utils import detect_df_type, registered_view

        df_type = detect_df_type(df)
        id_column = column_label(id_column)
        result_columns = ["column", "row_id", "value", "rule"]
        if id_column is not None:
            if id_column in result_columns:
                raise ValueError(
                    f"id_column {id_column!r} has the name of a failure column "
                    f"({', '.join(result_columns)}); rename it first"
                )
            check_columns(df, [id_column])
            result_columns.insert(2, id_column)
        labels = list(df.index) if df_type == "pandas" else None

        # Resolve every rule before checking any, so a schema with an
        # unsupported rule fails as a whole instead of silently passing it.
        checks = []
        for col, rule in schema.items():
            if isinstance(rule, EmailRule):
                mode = rule.mode
                checks.append((col, "anofox_tab_email_is_valid", mode, f"email({mode})", None))
            elif isinstance(rule, PhoneRule):
                region, region_column = rule.region, rule.region_column
                rule_name = (f"phone(region_column={region_column})" if region_column
                             else f"phone({region or 'default region'})")
                checks.append((col, "anofox_tab_phonenumber_is_valid", region, rule_name, region_column))
            else:
                raise TypeError(
                    f"unsupported rule for column {col!r}: got {rule!r}; "
                    "use one of EmailRule, PhoneRule (from anofox.validate), "
                    "e.g. EmailRule(mode='regex') or PhoneRule(region='DE')"
                )

        # A missing column would surface as a BinderException naming the
        # internal view; report it like the row-wise validators instead.
        check_columns(df, [name for check in checks for name in (check[0], check[4]) if name])

        failure_rows = []
        with registered_view(self._conn, df) as (view, position_column):
            for col, check_sql, param, rule_name, param_column in checks:
                # The second argument is a bound value, or a column of the row.
                argument, params = (quote_ident(param_column), []) if param_column else ("?", [param])
                key_sql = quote_ident(id_column) if id_column is not None else "NULL"
                results = execute(
                    self._conn,
                    f"SELECT {quote_ident(position_column)}, {key_sql}, {quote_ident(col)}, "
                    f"{check_sql}({quote_ident(col)}, {argument}) AS valid "
                    f"FROM {quote_ident(view)} ORDER BY 1",
                    params,
                ).fetchall()
                for position, key, value, valid in results:
                    if value is None:
                        # The check returns NULL for a missing value: not a failure
                        # unless asked for.
                        if not include_nulls:
                            continue
                        rule = f"{rule_name} missing"
                    elif valid:
                        continue
                    elif valid is None:
                        # NULL for a value: the check cannot judge it (a phone
                        # number of an unknown region or country code)
                        rule = f"{rule_name} not judged"
                    else:
                        rule = rule_name
                    failure = {
                        "column": col,
                        "row_id": labels[position] if labels is not None else position,
                        "value": value,
                        "rule": rule,
                    }
                    if id_column is not None:
                        failure[id_column] = key
                    failure_rows.append(failure)

        failures_df = _rows_to_frame(failure_rows, result_columns, df_type)
        return ValidationResult(passed=len(failure_rows) == 0, failures=failures_df)

    def quality_check(self, df: Any, rules: dict) -> "QualityResult":
        """
        Run quality checks on a DataFrame.

        Parameters
        ----------
        df:
            pandas or polars DataFrame, or a pyarrow Table.
        rules:
            Mapping of ``{check_name: params_dict}``. Supported checks and
            their keys:

            - ``"volume"``: ``min_rows`` (default 1), ``max_rows``
            - ``"null_rate"``: ``column`` (required), ``max_null_rate``
              (default 0.0)
            - ``"distinct_count"``: ``column`` (required), ``min_distinct``
              (default 1), ``max_distinct``

            For example ``{"volume": {"min_rows": 100}, "null_rate":
            {"column": "email", "max_null_rate": 0.05}}``. Any other check
            name, a key a check does not know, a missing ``column`` or a value
            that is not a dict raises :class:`ValueError` before a check runs.
            Use :mod:`anofox.quality` for the other checks.

        Returns
        -------
        QualityResult
            ``status`` (``"pass"`` when every check passes, else ``"fail"``)
            and ``checks`` (``{check_name: result_dict}``, the dicts of
            :mod:`anofox.quality`). ``result["status"]`` and
            ``result["checks"]`` work too.
        """
        from ._table import table_inputs
        from ._utils import detect_df_type, is_arrow_table
        from . import quality as q

        if not is_arrow_table(df):
            detect_df_type(df)  # validate type
        unknown = [name for name in rules if name not in _QUALITY_CHECK_RULES]
        if unknown:
            raise ValueError(
                f"unknown quality_check rule(s): {', '.join(map(repr, unknown))}; "
                f"supported: {', '.join(map(repr, _QUALITY_CHECK_RULES))}. "
                "Use anofox.quality for the other checks."
            )
        for check_name, params in rules.items():
            _check_rule_params(check_name, params)
        results = {}
        with table_inputs(self, df) as (table_name,):
            for check_name, params in rules.items():
                if check_name == "volume":
                    results[check_name] = q.volume(
                        self, table_name,
                        min_rows=params.get("min_rows", 1),
                        max_rows=params.get("max_rows"),
                    )
                elif check_name == "null_rate":
                    results[check_name] = q.null_rate(
                        self, table_name,
                        column_name=params["column"],
                        max_null_rate=params.get("max_null_rate", 0.0),
                    )
                elif check_name == "distinct_count":
                    results[check_name] = q.distinct_count(
                        self, table_name,
                        column_name=params["column"],
                        min_distinct=params.get("min_distinct", 1),
                        max_distinct=params.get("max_distinct"),
                    )

        overall_passed = all(r.get("status") == "pass" for r in results.values())
        return QualityResult(
            status="pass" if overall_passed else "fail",
            checks=results,
        )

    # ------------------------------------------------------------------
    # Text models (anofox.text)
    # ------------------------------------------------------------------

    def text_embed(
        self,
        text_or_df: Union[str, Any],
        kind: str = "passage",
        model: Optional[str] = None,
        truncate: bool = True,
        column: Optional[str] = None,
    ) -> Union[Optional[list[float]], DataFrame]:
        """See :func:`anofox.text.text_embed`."""
        return _text.text_embed(self, text_or_df, kind=kind, model=model, truncate=truncate, column=column)

    def text_match_score(
        self,
        a: Optional[str],
        b: Optional[str],
        kind: str = "auto",
        region: Optional[str] = None,
        truncate: bool = True,
    ) -> Optional[dict]:
        """See :func:`anofox.text.text_match_score`."""
        return _text.text_match_score(self, a, b, kind=kind, region=region, truncate=truncate)

    def text_match_records(
        self,
        table_or_df: TableLike,
        pair_id_column: str,
        left_columns: Union[str, Sequence[str]],
        right_columns: Union[str, Sequence[str]],
        kinds: Optional[Mapping[str, str]] = None,
        region: Optional[str] = None,
        sample_size: Optional[int] = None,
        use_decide: bool = False,
        decide_model: Optional[str] = None,
        allow_remote: bool = False,
        truncate: bool = True,
    ) -> DataFrame:
        """See :func:`anofox.text.text_match_records`."""
        return _text.text_match_records(
            self, table_or_df, pair_id_column, left_columns, right_columns, kinds=kinds, region=region,
            sample_size=sample_size, use_decide=use_decide, decide_model=decide_model,
            allow_remote=allow_remote, truncate=truncate,
        )

    def text_match_types(
        self,
        table_or_df: TableLike,
        left_columns: Union[str, Sequence[str]],
        right_columns: Union[str, Sequence[str]],
        kinds: Optional[Mapping[str, str]] = None,
        region: Optional[str] = None,
        sample_size: Optional[int] = None,
        use_decide: bool = False,
        decide_model: Optional[str] = None,
        allow_remote: bool = False,
    ) -> DataFrame:
        """See :func:`anofox.text.text_match_types`."""
        return _text.text_match_types(
            self, table_or_df, left_columns, right_columns, kinds=kinds, region=region,
            sample_size=sample_size, use_decide=use_decide, decide_model=decide_model,
            allow_remote=allow_remote,
        )

    def text_map_to_catalogue(
        self,
        table_or_df: TableLike,
        text_column: str,
        catalogue: TableLike,
        catalogue_id_column: str,
        catalogue_text_column: str,
        min_score: Optional[float] = None,
        numbers: bool = True,
        embed_model: Optional[str] = None,
    ) -> DataFrame:
        """See :func:`anofox.text.text_map_to_catalogue`."""
        return _text.text_map_to_catalogue(
            self, table_or_df, text_column, catalogue, catalogue_id_column, catalogue_text_column,
            min_score=min_score, numbers=numbers, embed_model=embed_model,
        )

    def text_dedupe_clusters(
        self,
        table_or_df: TableLike,
        id_column: str,
        columns: Union[str, Sequence[str]],
        block_by: Union[str, Sequence[str], None] = None,
        kinds: Optional[Mapping[str, str]] = None,
        threshold: Optional[float] = None,
        output: Optional[str] = None,
        retrieval: Optional[str] = None,
        block_k: Optional[int] = None,
        max_strict_group: Optional[int] = None,
        region: Optional[str] = None,
        sample_size: Optional[int] = None,
        use_decide: bool = False,
        decide_model: Optional[str] = None,
        allow_remote: bool = False,
        truncate: bool = True,
    ) -> DataFrame:
        """See :func:`anofox.text.text_dedupe_clusters`."""
        return _text.text_dedupe_clusters(
            self, table_or_df, id_column, columns, block_by=block_by, kinds=kinds, threshold=threshold,
            output=output, retrieval=retrieval, block_k=block_k, max_strict_group=max_strict_group,
            region=region, sample_size=sample_size, use_decide=use_decide, decide_model=decide_model,
            allow_remote=allow_remote, truncate=truncate,
        )

    def text_extract(
        self,
        text_or_df: Union[str, Any],
        labels: Union[str, Sequence[str]],
        threshold: float = 0.5,
        model: Optional[str] = None,
        column: Optional[str] = None,
    ) -> Union[Optional[list[dict]], DataFrame]:
        """See :func:`anofox.text.text_extract`."""
        return _text.text_extract(self, text_or_df, labels, threshold=threshold, model=model, column=column)

    def text_model_status(self) -> DataFrame:
        """See :func:`anofox.text.text_model_status`."""
        return _text.text_model_status(self)

    def text_download_model(self, model: str) -> dict:
        """See :func:`anofox.text.text_download_model`."""
        return _text.text_download_model(self, model)

    # ------------------------------------------------------------------
    # Postal addresses (anofox.postal)
    # ------------------------------------------------------------------

    def postal_parse_address(
        self, address_or_df: Union[str, Any], column: Optional[str] = None
    ) -> Union[Optional[dict], DataFrame]:
        """See :func:`anofox.postal.postal_parse_address`."""
        return _postal.postal_parse_address(self, address_or_df, column=column)

    def postal_expand_address(
        self, address_or_df: Union[str, Any], column: Optional[str] = None
    ) -> Union[Optional[list[str]], DataFrame]:
        """See :func:`anofox.postal.postal_expand_address`."""
        return _postal.postal_expand_address(self, address_or_df, column=column)

    def postal_load_data(self) -> bool:
        """See :func:`anofox.postal.postal_load_data`."""
        return _postal.postal_load_data(self)

    def postal_status(self) -> dict:
        """See :func:`anofox.postal.postal_status`."""
        return _postal.postal_status(self)

    # ------------------------------------------------------------------
    # Checks and profiling (anofox.quality, anofox.profile)
    # ------------------------------------------------------------------

    def semantic_check(
        self,
        table_name: TableLike,
        column_name: str,
        question: str,
        min_rate: float = 1.0,
        threshold: float = 0.5,
        model: Optional[str] = None,
        allow_remote: bool = False,
    ) -> dict:
        """See :func:`anofox.quality.semantic_check`."""
        return _quality.semantic_check(
            self, table_name, column_name, question, min_rate=min_rate, threshold=threshold,
            model=model, allow_remote=allow_remote,
        )

    def run_checks_spec(
        self, spec: Union[str, Sequence[dict]], result_table: Optional[str] = None
    ) -> list[dict]:
        """See :func:`anofox.quality.run_checks_spec`."""
        return _quality.run_checks_spec(self, spec, result_table=result_table)

    def rel_count_change_events(
        self,
        table_name: TableLike,
        date_column: str,
        count_column: Optional[str] = None,
        window_days: int = 7,
        lower_threshold: Optional[float] = -0.5,
        upper_threshold: Optional[float] = 0.5,
        reference_date: Optional[str] = None,
        start_date: Optional[str] = None,
        end_date: Optional[str] = None,
        fill_missing_days: bool = False,
    ) -> list[dict]:
        """See :func:`anofox.quality.rel_count_change_events`."""
        return _quality.rel_count_change_events(
            self, table_name, date_column, count_column=count_column, window_days=window_days,
            lower_threshold=lower_threshold, upper_threshold=upper_threshold,
            reference_date=reference_date, start_date=start_date, end_date=end_date,
            fill_missing_days=fill_missing_days,
        )

    def metric_anomaly_iqr_events(
        self,
        table_name: TableLike,
        date_column: str,
        metric_column: Optional[str] = None,
        window_days: int = 30,
        k: float = 1.5,
        mode: str = "both",
        reference_date: Optional[str] = None,
        start_date: Optional[str] = None,
        end_date: Optional[str] = None,
    ) -> list[dict]:
        """See :func:`anofox.quality.metric_anomaly_iqr_events`."""
        return _quality.metric_anomaly_iqr_events(
            self, table_name, date_column, metric_column=metric_column, window_days=window_days,
            k=k, mode=mode, reference_date=reference_date, start_date=start_date, end_date=end_date,
        )

    def rolling_values_in_set_events(
        self,
        table_name: TableLike,
        column_name: str,
        allowed_values: list[str],
        date_column: str,
        window_days: int = 7,
        min_rate: float = 1.0,
        reference_date: Optional[str] = None,
        start_date: Optional[str] = None,
        end_date: Optional[str] = None,
    ) -> list[dict]:
        """See :func:`anofox.quality.rolling_values_in_set_events`."""
        return _quality.rolling_values_in_set_events(
            self, table_name, column_name, allowed_values, date_column, window_days=window_days,
            min_rate=min_rate, reference_date=reference_date, start_date=start_date, end_date=end_date,
        )

    def profile_semantic_types(
        self,
        table_or_df: Union[str, Any],
        columns: Union[str, Sequence[str], None] = None,
        labels: Union[str, Sequence[str], None] = None,
        sample_size: int = 200,
        use_decide: bool = True,
        model: Optional[str] = None,
        allow_remote: bool = False,
    ) -> DataFrame:
        """See :func:`anofox.profile.profile_semantic_types`."""
        return _profile.profile_semantic_types(
            self, table_or_df, columns=columns, labels=labels, sample_size=sample_size,
            use_decide=use_decide, model=model, allow_remote=allow_remote,
        )


#: The rules of :meth:`AnofoxConnection.quality_check` and the keys each one takes.
_QUALITY_CHECK_KEYS = {
    "volume": ("min_rows", "max_rows"),
    "null_rate": ("column", "max_null_rate"),
    "distinct_count": ("column", "min_distinct", "max_distinct"),
}
_QUALITY_CHECK_RULES = tuple(_QUALITY_CHECK_KEYS)


def _check_rule_params(check_name: str, params: Any) -> None:
    """
    Raise ValueError for a quality_check rule whose parameters are not a dict,
    hold a key the check does not take, or lack a required ``column``.

    A misspelled key (``{"volume": {"min": 10}}``) would otherwise be ignored
    and the check run with its default threshold.
    """
    allowed = _QUALITY_CHECK_KEYS[check_name]
    valid = ", ".join(map(repr, allowed))
    if not isinstance(params, dict):
        raise ValueError(
            f"quality_check rule {check_name!r} takes a dict of parameters "
            f"({valid}), got {params!r}"
        )
    unknown = [key for key in params if key not in allowed]
    if unknown:
        raise ValueError(
            f"unknown key(s) {', '.join(map(repr, unknown))} in quality_check rule "
            f"{check_name!r}; valid keys: {valid}"
        )
    if "column" in allowed and params.get("column") is None:
        raise ValueError(
            f"quality_check rule {check_name!r} needs a 'column', "
            f"e.g. {{{check_name!r}: {{'column': 'email', ...}}}}"
        )


def _rows_to_frame(rows: list[dict], columns: list[str], df_type: str) -> Any:
    """Build a pandas or polars DataFrame with *columns* from a list of row dicts."""
    if df_type == "polars":
        import polars as pl
        if not rows:
            return pl.DataFrame({c: [] for c in columns})
        # Values of several columns can differ in type; strict=False lets
        # polars pick a common supertype instead of raising.
        try:
            return pl.from_dicts(rows, schema=columns, strict=False, infer_schema_length=None)
        except TypeError:  # polars < 1.0 has no 'strict'
            return pl.from_dicts(rows, schema=columns, infer_schema_length=None)
    import pandas as pd
    return pd.DataFrame(rows, columns=columns)


class QualityResult:
    """
    Result of a :meth:`AnofoxConnection.quality_check` run.

    Supports dict-style access for backward compatibility::

        result["status"]  # "pass" or "fail"
        result["checks"]  # {check_name: result_dict}
    """

    def __init__(self, status: str, checks: dict) -> None:
        self.status = status
        self.checks = checks

    def __getitem__(self, key: str) -> Any:
        if key == "status":
            return self.status
        if key == "checks":
            return self.checks
        raise KeyError(key)

    def __repr__(self) -> str:
        check_names = list(self.checks)
        return f"QualityResult(status={self.status!r}, checks={check_names})"

    def _repr_html_(self) -> str:
        _PASS_COLOR = "#27ae60"
        _FAIL_COLOR = "#e74c3c"
        badge_color = _PASS_COLOR if self.status == "pass" else _FAIL_COLOR
        badge_label = "&#10003; PASSED" if self.status == "pass" else "&#10007; FAILED"
        badge = (
            f'<span style="color:{badge_color};font-weight:bold">{badge_label}</span>'
        )
        rows = "".join(
            f"<tr><td>{name}</td>"
            f"<td style='color:{ _PASS_COLOR if r.get('status') == 'pass' else _FAIL_COLOR }'>"
            f"{r.get('status', '?').upper()}</td></tr>"
            for name, r in self.checks.items()
        )
        return (
            f"<div>{badge}"
            f"<table style='margin-top:8px'>"
            f"<tr><th>Check</th><th>Status</th></tr>{rows}"
            f"</table></div>"
        )


class ValidationResult:
    """Result of a schema validation run."""

    def __init__(self, passed: bool, failures: Any) -> None:
        self.passed = passed
        self.failures = failures

    def __repr__(self) -> str:
        n = len(self.failures)
        return f"ValidationResult(passed={self.passed}, failures={n})"

    def _repr_html_(self) -> str:
        _PASS_COLOR = "#27ae60"
        _FAIL_COLOR = "#e74c3c"
        status_color = _PASS_COLOR if self.passed else _FAIL_COLOR
        badge_label = "&#10003; PASSED" if self.passed else "&#10007; FAILED"
        badge = (
            f'<span style="color:{status_color};font-weight:bold">{badge_label}</span>'
        )
        if len(self.failures) == 0:
            failures_html = "<p style='color:#888'>No failures</p>"
        elif hasattr(self.failures, "to_html"):
            failures_html = self.failures.to_html(index=False)
        else:  # polars
            failures_html = self.failures._repr_html_()
        return f"<div>{badge}<br/>{failures_html}</div>"
