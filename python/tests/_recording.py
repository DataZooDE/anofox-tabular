"""
A DuckDB connection without the extension that records the SQL a wrapper runs.

Statements naming an ``anofox_tab_*`` function are answered by a canned query on
a real DuckDB, so a wrapper's staging, fetching and cleanup run for real while
its SQL text and bound parameters can be checked without the extension.
"""

from __future__ import annotations

from typing import Any, Optional

import duckdb


class RecordingConnection:
    """
    Records ``(sql, params)`` of every statement in ``calls``.

    *canned* is the query run in place of an extension call; *error* is raised
    instead when given. ``staged`` holds the ``(table_name, temporary)`` pairs
    present during the last extension call.
    """

    def __init__(self, canned: str = "SELECT 1 AS result", error: Optional[BaseException] = None) -> None:
        self.db = duckdb.connect(":memory:")
        self.canned = canned
        self.error = error
        self.calls: list = []
        self.staged: list = []

    def execute(self, query: str, params: Any = None) -> Any:
        self.calls.append((query, list(params) if params is not None else []))
        if "anofox_tab_" in query:
            self.staged = self.db.execute(
                "SELECT table_name, temporary FROM duckdb_tables() ORDER BY table_name"
            ).fetchall()
            if self.error is not None:
                raise self.error
            return self.db.execute(self.canned)
        return self.db.execute(query, params) if params else self.db.execute(query)

    def __getattr__(self, name: str) -> Any:
        return getattr(self.__dict__["db"], name)

    @property
    def extension_call(self) -> tuple:
        """``(sql, params)`` of the one extension call made."""
        calls = [call for call in self.calls if "anofox_tab_" in call[0]]
        assert len(calls) == 1, calls
        return calls[0]

    def tables(self) -> list:
        return self.db.execute("SELECT table_name FROM duckdb_tables()").fetchall()

    def assert_no_pending_result(self) -> None:
        """register() raises on DuckDB 2.0 while a result is still open."""
        import pandas as pd

        self.db.register("_probe", pd.DataFrame({"a": [1]}))
        self.db.unregister("_probe")


def wrapped(recorder: RecordingConnection) -> Any:
    """An AnofoxConnection around *recorder*, without loading the extension."""
    from anofox import AnofoxConnection

    connection = AnofoxConnection.__new__(AnofoxConnection)
    connection._conn = recorder
    return connection
