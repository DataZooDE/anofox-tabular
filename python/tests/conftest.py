"""
Pytest fixtures for anofox Python package tests.

The ``conn`` fixture requires a locally-built extension binary.
Set ANOFOX_EXT_PATH to point at the binary, or build first:

    make release  # from repo root
    export ANOFOX_EXT_PATH=../build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension

Tests that depend on ``conn`` are automatically skipped when the binary is absent.

Two switches (``1``, ``true`` or ``yes``) harden CI runs:

ANOFOX_REQUIRE_EXT=1
    A missing extension binary fails the tests instead of skipping them, so a job that is
    meant to test the extension cannot pass without running anything.
ANOFOX_TEST_OFFLINE=1
    ``conn`` starts with ``anofox_tab_text_auto_download = false``: no test using it
    downloads a model (the default NER model alone is ~161 MiB).
"""

import os
from pathlib import Path

import pytest


def _env_flag(name: str) -> bool:
    return os.environ.get(name, "").strip().lower() in {"1", "true", "yes"}


def _require_ext() -> bool:
    """True when a missing extension binary must fail the tests (ANOFOX_REQUIRE_EXT=1)."""
    return _env_flag("ANOFOX_REQUIRE_EXT")


# ---------------------------------------------------------------------------
# Extension path fixture (session-scoped so the binary is resolved once)
# ---------------------------------------------------------------------------

@pytest.fixture(scope="session")
def ext_path() -> str | None:
    """
    Return the path to the extension binary, or None if not available.

    Resolution order:
    1. ANOFOX_EXT_PATH environment variable. When it names a missing file the result is
       None: a stale local build is never tested in its place.
    2. Default build output path relative to the repo root

    With ANOFOX_REQUIRE_EXT=1 a missing binary fails instead of returning None.
    """
    env_path = os.environ.get("ANOFOX_EXT_PATH", "").strip()
    if env_path:
        if Path(env_path).is_file():
            return env_path
        if _require_ext():
            pytest.fail(f"ANOFOX_REQUIRE_EXT is set, but ANOFOX_EXT_PATH does not exist: {env_path}")
        return None

    # Try the default build path (relative to repo root, two levels up from python/tests/)
    repo_root = Path(__file__).parent.parent.parent
    default = repo_root / "build" / "release" / "extension" / "anofox_tabular" / "anofox_tabular.duckdb_extension"
    if default.is_file():
        return str(default)

    if _require_ext():
        pytest.fail(
            "ANOFOX_REQUIRE_EXT is set, but extension binary was not found. "
            "Set ANOFOX_EXT_PATH or run 'make release'."
        )
    return None


# ---------------------------------------------------------------------------
# Connection fixture
# ---------------------------------------------------------------------------

@pytest.fixture(scope="session")
def conn(ext_path):
    """
    Return a live AnofoxConnection using the locally-built extension.

    Skips the test if no extension binary is available (fails with ANOFOX_REQUIRE_EXT=1).
    With ANOFOX_TEST_OFFLINE=1 the connection never downloads a model.
    """
    if ext_path is None:
        message = "Extension binary not found. Set ANOFOX_EXT_PATH or run 'make release'."
        if _require_ext():
            pytest.fail(f"ANOFOX_REQUIRE_EXT is set: {message}")
        pytest.skip(message)

    import sys
    sys.path.insert(0, str(Path(__file__).parent.parent / "src"))
    import anofox

    connection = anofox.connect(extension_path=ext_path, allow_unsigned=True)
    if _env_flag("ANOFOX_TEST_OFFLINE"):
        connection.execute("SET anofox_tab_text_auto_download = false")
    yield connection
    connection.close()
