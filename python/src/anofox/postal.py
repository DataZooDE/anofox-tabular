"""
Postal address wrappers (libpostal).

The first :func:`postal_parse_address` or :func:`postal_expand_address` call
downloads about 500 MB of data unless ``anofox_tab_postal_auto_download`` is
off (as it is with ``anofox.connect(offline=True)``) and loads it into memory;
:func:`postal_load_data` downloads it ahead of time.

An extension built without libpostal has none of these functions; each wrapper
then raises :class:`RuntimeError`.
"""

from __future__ import annotations

from typing import Any, Callable, Optional, TypeVar, Union

import duckdb

from ._sql import execute, fetch_one, finish, quote_ident
from ._table import (
    DataFrame,
    apply_scalar,
    check_row_input,
    column_as_lists,
    is_missing,
    without_query_excerpt,
)


T = TypeVar("T")

_LIBPOSTAL_MISSING = (
    "libpostal is not available in this build of the anofox_tabular extension, so the postal "
    "functions do not exist. Windows builds do not include it, nor does a build made with "
    "ANOFOX_TABULAR_NO_LIBPOSTAL=1; use a Linux or macOS build that includes libpostal."
)


def postal_parse_address(
    conn: Any,
    address_or_df: Union[str, Any],
    column: Optional[str] = None,
) -> Union[Optional[dict], DataFrame]:
    """
    Parse an address into its components.

    Parameters
    ----------
    conn:
        An :class:`~anofox.AnofoxConnection`.
    address_or_df:
        A single address string or a pandas/polars DataFrame.
    column:
        Column holding the addresses when a DataFrame is passed.

    Returns
    -------
    dict or None
        When *address_or_df* is a string: ``house_number``, ``road``,
        ``city``, ``postcode``, ...; ``None`` for a missing value.
    DataFrame
        When *address_or_df* is a DataFrame: a copy with an added
        ``postal_parse_address`` column.
    """
    if is_missing(address_or_df):
        return None
    if isinstance(address_or_df, str):
        raw = _call_postal(
            lambda: fetch_one(conn, "SELECT anofox_tab_postal_parse_address(?)", [address_or_df])
        )
        return None if raw is None else dict(raw)
    return _apply_postal(conn, address_or_df, column, "postal_parse_address")


def postal_expand_address(
    conn: Any,
    address_or_df: Union[str, Any],
    column: Optional[str] = None,
) -> Union[Optional[list[str]], DataFrame]:
    """
    The normalized spellings of an address, e.g. to compare two addresses.

    Parameters
    ----------
    conn:
        An :class:`~anofox.AnofoxConnection`.
    address_or_df:
        A single address string or a pandas/polars DataFrame.
    column:
        Column holding the addresses when a DataFrame is passed.

    Returns
    -------
    list of str or None
        When *address_or_df* is a string; ``None`` for a missing value.
    DataFrame
        When *address_or_df* is a DataFrame: a copy with an added
        ``postal_expand_address`` column.
    """
    if is_missing(address_or_df):
        return None
    if isinstance(address_or_df, str):
        raw = _call_postal(
            lambda: fetch_one(conn, "SELECT anofox_tab_postal_expand_address(?)", [address_or_df])
        )
        return None if raw is None else list(raw)
    return column_as_lists(
        _apply_postal(conn, address_or_df, column, "postal_expand_address"), "postal_expand_address"
    )


def postal_load_data(conn: Any) -> bool:
    """
    Download the libpostal data (about 500 MB) if it is not on disk yet.

    An explicit call downloads also when ``anofox_tab_postal_auto_download`` is
    off, and so on a connection opened with ``offline=True``.
    """
    return bool(_call_postal(lambda: fetch_one(conn, "SELECT anofox_tab_postal_load_data()")))


def postal_status(conn: Any) -> dict:
    """
    State of the libpostal data; never downloads or loads it.

    Returns
    -------
    dict
        ``initialized`` (loaded into memory), ``data_present`` (on disk) and
        ``data_dir``.
    """
    def status() -> dict:
        try:
            cursor = execute(conn, "SELECT * FROM anofox_tab_postal_status()")
            names = [d[0] for d in cursor.description]
            return dict(zip(names, cursor.fetchone()))
        finally:
            finish(conn)

    return _call_postal(status)


# ---------------------------------------------------------------------------
# Internal helpers
# ---------------------------------------------------------------------------

def _apply_postal(conn: Any, df: Any, column: Optional[str], name: str) -> Any:
    """Add the result column *name* of the postal function of that name to *df*."""
    df_type = check_row_input(df, column)
    return _call_postal(lambda: apply_scalar(
        conn, df, df_type, f"anofox_tab_{name}({quote_ident(column)})", [], name, text_columns=[column],
    ))


def _call_postal(call: Callable[[], T]) -> T:
    """Run *call*, reporting an unregistered postal function as a build without libpostal."""
    try:
        return call()
    except duckdb.CatalogException as error:
        # The query excerpt names the function for any catalog error of the statement.
        if "anofox_tab_postal" not in without_query_excerpt(str(error)):
            raise
        raise RuntimeError(_LIBPOSTAL_MISSING) from error
