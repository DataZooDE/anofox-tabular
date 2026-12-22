"""
Text model wrappers: embeddings, typed matching, catalogue mapping,
deduplication, entity extraction and model management.

The models run locally. One that is not on disk is downloaded on first use
unless the setting ``anofox_tab_text_auto_download`` is off (as it is with
``anofox.connect(offline=True)``); see :func:`text_model_status`.

A missing value (``None``, ``pandas.NA``, NaN) gives ``None``, like SQL
``NULL``. Functions taking a table name also take a DataFrame, which is copied
into a session-scoped ``TEMP`` table for the call; they return a DataFrame of
the input's library (polars for a polars DataFrame, else pandas).
"""

from __future__ import annotations

from collections.abc import Mapping
from typing import Any, Optional, Sequence, Union

from ._sql import execute, fetch_frame, fetch_one, finish, quote_ident
from ._table import (
    DataFrame,
    TableLike,
    apply_scalar,
    check_row_input,
    column_as_lists,
    column_label,
    column_list,
    is_missing,
    output_df_type,
    table_inputs,
)


# ---------------------------------------------------------------------------
# Row-wise functions
# ---------------------------------------------------------------------------

def text_embed(
    conn: Any,
    text_or_df: Union[str, Any],
    kind: str = "passage",
    model: Optional[str] = None,
    truncate: bool = True,
    column: Optional[str] = None,
) -> Union[Optional[list[float]], DataFrame]:
    """
    L2-normalized embedding of a text.

    Parameters
    ----------
    conn:
        An :class:`~anofox.AnofoxConnection`.
    text_or_df:
        A single string or a pandas/polars DataFrame.
    kind:
        ``"passage"`` (default) or ``"query"``; matters for models that embed
        the two differently.
    model:
        Embedding model; ``None`` uses the setting ``anofox_tab_text_embed_model``.
    truncate:
        ``True`` (default) cuts a text longer than the model's input;
        ``False`` gives a missing value for it.
    column:
        Column holding the texts when a DataFrame is passed.

    Returns
    -------
    list of float or None
        When *text_or_df* is a string; ``None`` for a missing value.
    DataFrame
        When *text_or_df* is a DataFrame: a copy with an added ``text_embed`` column.
    """
    params = [kind, model, bool(truncate)]
    if is_missing(text_or_df):
        return None
    if isinstance(text_or_df, str):
        raw = fetch_one(
            conn, "SELECT anofox_tab_text_embed(?, ?, ?::VARCHAR, ?::BOOLEAN)", [text_or_df, *params]
        )
        return None if raw is None else [float(x) for x in raw]

    df_type = check_row_input(text_or_df, column)
    return apply_scalar(
        conn, text_or_df, df_type,
        f"anofox_tab_text_embed({quote_ident(column)}, ?, ?::VARCHAR, ?::BOOLEAN)", params,
        "text_embed", text_columns=[column],
    )


def text_extract(
    conn: Any,
    text_or_df: Union[str, Any],
    labels: Union[str, Sequence[str]],
    threshold: float = 0.5,
    model: Optional[str] = None,
    column: Optional[str] = None,
) -> Union[Optional[list[dict]], DataFrame]:
    """
    Extract the spans of a text that match any of *labels*.

    Parameters
    ----------
    conn:
        An :class:`~anofox.AnofoxConnection`.
    text_or_df:
        A single string or a pandas/polars DataFrame.
    labels:
        Entity types to look for, e.g. ``["person", "product"]`` (a single
        string means that one label).
    threshold:
        Minimum confidence of a span, 0 to 1 (default 0.5).
    model:
        Extraction model; ``None`` uses the setting ``anofox_tab_text_extract_model``.
    column:
        Column holding the texts when a DataFrame is passed.

    Returns
    -------
    list of dict or None
        When *text_or_df* is a string: one dict per span (``type``, ``text``,
        ``start_pos``, ``end_pos``, ``confidence``); ``None`` for a missing value.
    DataFrame
        When *text_or_df* is a DataFrame: a copy with an added
        ``text_extract`` column holding such a list per row.
    """
    params = [[labels] if isinstance(labels, str) else list(labels), threshold, model]
    if is_missing(text_or_df):
        return None
    if isinstance(text_or_df, str):
        raw = fetch_one(
            conn, "SELECT anofox_tab_text_extract(?, ?::VARCHAR[], ?::DOUBLE, ?::VARCHAR)",
            [text_or_df, *params],
        )
        return None if raw is None else [dict(span) for span in raw]

    df_type = check_row_input(text_or_df, column)
    result = apply_scalar(
        conn, text_or_df, df_type,
        f"anofox_tab_text_extract({quote_ident(column)}, ?::VARCHAR[], ?::DOUBLE, ?::VARCHAR)", params,
        "text_extract", text_columns=[column],
    )
    return column_as_lists(result, "text_extract")


def text_match_score(
    conn: Any,
    a: Optional[str],
    b: Optional[str],
    kind: str = "auto",
    region: Optional[str] = None,
    truncate: bool = True,
) -> Optional[dict]:
    """
    Compare two values of the same kind.

    Parameters
    ----------
    conn:
        An :class:`~anofox.AnofoxConnection`.
    a / b:
        The values to compare.
    kind:
        ``"auto"`` (default) detects the kind. Validated kinds need no model:
        ``email``, ``phone``, ``vat``, ``iban``, ``number``, ``date``,
        ``money``, ``identifier``. The fuzzy ones are ``person_name``,
        ``company_name``, ``address``, ``material_text`` and ``free_text``.
    region:
        Phone region hint, e.g. ``"DE"``; ``None`` uses the setting
        ``anofox_tab_phonenumber_default_region``.
    truncate:
        ``True`` (default) cuts a text longer than the model's input.

    Returns
    -------
    dict or None
        ``score`` (0 to 1, ``None`` unless ``status`` is ``"ok"``), ``kind``,
        ``status``, ``components``, ``evidence``, ``truncated_a`` and
        ``truncated_b``; ``None`` when either value is missing.
    """
    if is_missing(a) or is_missing(b):
        return None
    raw = fetch_one(
        conn, "SELECT anofox_tab_text_match_score(?, ?, ?, ?::VARCHAR, ?::BOOLEAN)",
        [a, b, kind, region, bool(truncate)],
    )
    return None if raw is None else dict(raw)


# ---------------------------------------------------------------------------
# Table functions
# ---------------------------------------------------------------------------

def text_match_records(
    conn: Any,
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
    """
    Score record pairs, one pair per row, over several column pairs.

    Parameters
    ----------
    conn:
        An :class:`~anofox.AnofoxConnection`.
    table_or_df:
        Table name or pandas/polars DataFrame with both records of a pair in one row.
    pair_id_column:
        Column identifying the pair; returned as ``record_pair_id``.
    left_columns / right_columns:
        The columns of the first and the second record, paired by position.
    kinds:
        ``{left_column: kind}`` for columns whose kind should not be inferred
        (kinds as in :func:`text_match_score`).
    region:
        Phone region hint, e.g. ``"DE"``.
    sample_size:
        Values sampled per column to infer its kind (20 to 10,000).
    use_decide:
        Let a model of the ``anofox_decide`` extension classify columns the
        validators leave open (default ``False``).
    decide_model:
        Name of that model; needs *use_decide*.
    allow_remote:
        Allow a hosted decide model, which sends the sampled values to its
        provider; needs *use_decide*.
    truncate:
        ``True`` (default) cuts texts longer than the model's input.

    Returns
    -------
    DataFrame (pandas, or polars for a polars input)
        One row per pair: ``record_pair_id``, ``record_score``,
        ``record_status``, coverage and column counts, and ``record_fields``.
    """
    with table_inputs(conn, table_or_df) as (table_name,):
        params: list = [table_name, column_label(pair_id_column),
                        column_list(left_columns), column_list(right_columns)]
        options = _match_options(params, kinds, region, sample_size, use_decide,
                                 decide_model, allow_remote, truncate)
        return fetch_frame(
            conn,
            f"SELECT * FROM anofox_tab_text_match_records(?, ?, ?::VARCHAR[], ?::VARCHAR[]{options})",
            params, output_df_type(table_or_df),
        )


def text_match_types(
    conn: Any,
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
    """
    The kind :func:`text_match_records` infers for each column pair, without scoring.

    The parameters are those of :func:`text_match_records`.

    Returns
    -------
    DataFrame (pandas, or polars for a polars input)
        One row per column pair with the kind, how it was found and the evidence.
    """
    with table_inputs(conn, table_or_df) as (table_name,):
        params: list = [table_name, column_list(left_columns), column_list(right_columns)]
        options = _match_options(params, kinds, region, sample_size, use_decide, decide_model, allow_remote)
        return fetch_frame(
            conn,
            f"SELECT * FROM anofox_tab_text_match_types(?, ?::VARCHAR[], ?::VARCHAR[]{options})",
            params, output_df_type(table_or_df),
        )


def text_map_to_catalogue(
    conn: Any,
    table_or_df: TableLike,
    text_column: str,
    catalogue: TableLike,
    catalogue_id_column: str,
    catalogue_text_column: str,
    min_score: Optional[float] = None,
    numbers: bool = True,
    embed_model: Optional[str] = None,
) -> DataFrame:
    """
    Map each row's text to the best matching entry of a catalogue.

    Parameters
    ----------
    conn:
        An :class:`~anofox.AnofoxConnection`.
    table_or_df:
        Table name or pandas/polars DataFrame with the texts to map.
    text_column:
        Column of *table_or_df* holding the text.
    catalogue:
        Table name or DataFrame with the catalogue.
    catalogue_id_column / catalogue_text_column:
        Key and description columns of *catalogue*.
    min_score:
        Report no match below this score (default ``None``: always the best
        entry). The score is not calibrated; choose the cutoff on your data.
    numbers:
        Also compare the numbers and units in the texts (default ``True``).
    embed_model:
        Embedding model; ``None`` uses the setting ``anofox_tab_text_embed_model``.

    Returns
    -------
    DataFrame
        Every input row and column plus the match columns (polars when the
        first DataFrame passed is one, else pandas).
    """
    labels = ["the source DataFrame", "the catalogue DataFrame"]
    with table_inputs(conn, table_or_df, catalogue, labels=labels) as (table_name, catalogue_name):
        params: list = [table_name, column_label(text_column), catalogue_name,
                        column_label(catalogue_id_column), column_label(catalogue_text_column)]
        options = _option("min_score", min_score, params, "::DOUBLE")
        options += _option("numbers", bool(numbers), params, "::BOOLEAN")
        options += _option("embed_model", embed_model, params)
        return fetch_frame(
            conn, f"SELECT * FROM anofox_tab_text_map_to_catalogue(?, ?, ?, ?, ?{options})", params,
            output_df_type(table_or_df, catalogue),
        )


def text_dedupe_clusters(
    conn: Any,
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
    """
    Group the records of a table that describe the same entity.

    An option left at ``None`` uses the extension's default.

    Parameters
    ----------
    conn:
        An :class:`~anofox.AnofoxConnection`.
    table_or_df:
        Table name or pandas/polars DataFrame.
    id_column:
        Unique, non-missing key of each record.
    columns:
        The columns to compare, at least two.
    block_by:
        Only records equal in these columns are compared.
    threshold:
        Minimum record score of a duplicate pair, 0 to 1 (SQL default 0.93).
    output:
        ``"clusters"`` (SQL default: one row per record) or ``"pairs"`` (one
        row per duplicate pair).
    retrieval:
        Candidate search: ``"auto"`` (SQL default), ``"exact"``, ``"duckir"``
        or ``"vss"`` (the last two need DuckDB 2.0).
    block_k:
        Nearest neighbours retrieved per record (SQL default 20).
    max_strict_group:
        Largest group of records sharing an exact key that is compared in full
        (SQL default 1000).
    kinds, region, sample_size, use_decide, decide_model, allow_remote, truncate:
        As for :func:`text_match_records`.

    Returns
    -------
    DataFrame (pandas, or polars for a polars input)
        The clusters or the pairs, depending on *output*.
    """
    with table_inputs(conn, table_or_df) as (table_name,):
        params: list = [table_name, column_label(id_column), column_list(columns)]
        options = _option("block_by", column_list(block_by), params, "::VARCHAR[]")
        options += _option("threshold", threshold, params, "::DOUBLE")
        options += _option("output", output, params)
        options += _option("retrieval", retrieval, params)
        options += _option("block_k", block_k, params, "::BIGINT")
        options += _option("max_strict_group", max_strict_group, params, "::BIGINT")
        options += _match_options(params, kinds, region, sample_size, use_decide,
                                  decide_model, allow_remote, truncate)
        return fetch_frame(
            conn, f"SELECT * FROM anofox_tab_text_dedupe_clusters(?, ?, ?::VARCHAR[]{options})", params,
            output_df_type(table_or_df),
        )


# ---------------------------------------------------------------------------
# Models
# ---------------------------------------------------------------------------

def text_model_status(conn: Any) -> DataFrame:
    """
    The registered text models and whether each is on disk; never downloads.

    Returns
    -------
    pandas.DataFrame
        One row per model with its name, task, status, path, size and
        ``languages`` (a list of language codes), and whether it is active.
    """
    result = fetch_frame(conn, "SELECT * FROM anofox_tab_text_model_status()", [], "pandas")
    return column_as_lists(result, "languages")


def text_download_model(conn: Any, model: str) -> dict:
    """
    Download and verify a registered model.

    An explicit call downloads also when ``anofox_tab_text_auto_download`` is
    off, and so on a connection opened with ``offline=True``.

    Returns
    -------
    dict
        ``model``, ``task``, ``path``, ``size_mb`` and ``status``.
    """
    try:
        cursor = execute(conn, "SELECT * FROM anofox_tab_text_download_model(?)", [model])
        names = [d[0] for d in cursor.description]
        return dict(zip(names, cursor.fetchone()))
    finally:
        finish(conn)


# ---------------------------------------------------------------------------
# Internal helpers
# ---------------------------------------------------------------------------

def _option(name: str, value: Any, params: list, cast: str = "") -> str:
    """The ``, name := ?`` argument (appending *value* to *params*), or ``""`` for ``None``."""
    if value is None:
        return ""
    params.append(value)
    return f", {name} := ?{cast}"


def _match_options(
    params: list,
    kinds: Optional[Mapping[str, str]],
    region: Optional[str],
    sample_size: Optional[int],
    use_decide: bool,
    decide_model: Optional[str],
    allow_remote: bool,
    truncate: bool = True,
) -> str:
    """The named arguments the record functions share, each only when it is set."""
    sql = ""
    if kinds is not None:
        if not isinstance(kinds, Mapping):
            raise TypeError(f"kinds must be a dict of column name to kind, got {type(kinds).__qualname__}")
        sql += ", kinds := map(?::VARCHAR[], ?::VARCHAR[])"
        params += [column_list(kinds.keys()), list(kinds.values())]
    sql += _option("region", region, params)
    sql += _option("sample_size", sample_size, params, "::BIGINT")
    if use_decide:
        sql += ", use_decide := true"
    sql += _option("decide_model", decide_model, params)
    if allow_remote:
        sql += ", allow_remote := true"
    if not truncate:
        sql += ", truncate := false"
    return sql
