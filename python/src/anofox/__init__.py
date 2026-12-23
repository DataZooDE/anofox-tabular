"""
anofox — Python wrapper for the anofox-tabular DuckDB extension.

Quick start::

    import anofox

    with anofox.connect() as conn:
        print(conn.execute("SELECT anofox_tab_email_is_valid('hi@example.com')").fetchone())

Or with a local dev build::

    conn = anofox.connect(
        extension_path="../build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension"
    )
"""

from __future__ import annotations

import importlib.metadata as _metadata
import os
from typing import Optional

from ._connection import AnofoxConnection
from ._loader import _DEFAULT_S3_BASE, UnsupportedDuckDBVersionError
from . import anomaly, diff, money, pii, postal, profile, quality, text, validate, vat


def _package_version() -> str:
    # The version of the installed distribution (pyproject.toml); a source
    # checkout on sys.path without an installed distribution has none
    try:
        return _metadata.version("anofox-tabular")
    except _metadata.PackageNotFoundError:
        return "0.0.0+unknown"


__version__ = _package_version()

__all__ = [
    "__version__",
    "connect",
    "AnofoxConnection",
    "UnsupportedDuckDBVersionError",
    "anomaly",
    "diff",
    "money",
    "pii",
    "postal",
    "profile",
    "quality",
    "text",
    "validate",
    "vat",
]


def connect(
    database: str = ":memory:",
    *,
    duckdb_version: Optional[str] = None,
    extension_path: Optional[str] = None,
    allow_unsigned: Optional[bool] = None,
    s3_base_url: str = _DEFAULT_S3_BASE,
    offline: bool = False,
) -> AnofoxConnection:
    """
    Open a DuckDB connection with the anofox_tabular extension loaded.

    Parameters
    ----------
    database:
        Path to a DuckDB database file, or ``":memory:"`` (default).
    duckdb_version:
        Override the DuckDB version used for extension lookup.
        Defaults to the version of the installed ``duckdb`` package.
    extension_path:
        Absolute path to a locally-built ``.duckdb_extension`` binary.
        When provided, skips all download logic.  The environment variable
        ``ANOFOX_EXT_PATH`` is also checked as a fallback.
    allow_unsigned:
        DuckDB's ``allow_unsigned_extensions``.  ``None`` (default) leaves it
        off, as signed builds need nothing else, and reopens the database with
        it on only when DuckDB refuses the build at *extension_path*, or the
        direct download described below, as unsigned.  ``False`` never allows
        unsigned builds: loading one fails.  ``True`` allows them from the
        start.  Community builds are signature-checked in every case.
    s3_base_url:
        Override the S3 mirror base URL used for downloading.  A
        non-default URL is tried before the community repository.
    offline:
        ``True`` keeps the wrapper and the extension off the network.  The
        extension is only taken from *extension_path*, from DuckDB's installed
        extensions or from a verified ``~/.anofox`` cache entry (which needs
        ``allow_unsigned=True`` if it is unsigned); otherwise
        :class:`RuntimeError` is raised.  Telemetry (for the whole process) and
        the automatic model and postal data downloads (for the whole database)
        are turned off.  Calls that ask for the network still use it: the
        ``text_download_model`` and ``postal_load_data`` functions, the
        ``"dns"`` and ``"smtp"`` email modes, ``allow_remote=True`` and SQL of
        your own.  Default: ``False``.

    Without a local binary the extension comes from
    ``INSTALL anofox_tabular FROM community``, else from a checksum-verified
    download (``~/.anofox`` cache, then ``s3_base_url``).

    Returns
    -------
    AnofoxConnection
    """
    # Environment variable takes precedence over the auto-download logic
    # but is overridden by an explicit argument.
    if extension_path is None:
        extension_path = os.environ.get("ANOFOX_EXT_PATH")

    return AnofoxConnection(
        database=database,
        extension_path=extension_path,
        allow_unsigned=allow_unsigned,
        duckdb_version=duckdb_version,
        s3_base_url=s3_base_url,
        offline=offline,
    )
