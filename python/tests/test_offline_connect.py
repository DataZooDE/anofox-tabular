"""
Tests for connect(offline=...), the allow_unsigned default and TEMP table staging.

The tests with fake connections need no extension binary; the ones using ``ext_path``
load the local (unsigned) build.
"""

import hashlib
import os
import sys
from pathlib import Path

import duckdb
import pytest

sys.path.insert(0, str(Path(__file__).parent.parent / "src"))

import anofox  # noqa: E402
from anofox import _connection  # noqa: E402
from anofox._loader import AnofoxLoader  # noqa: E402

UNSIGNED = {"allow_unsigned_extensions": "true"}
UNSIGNED_ERROR = (
    'Extension "x" could not be loaded because its signature is either missing or invalid and '
    "unsigned extensions are disabled by configuration (allow_unsigned_extensions)"
)
TELEMETRY_ENV = "DATAZOO_DISABLE_TELEMETRY"


def _setting(conn, name):
    return str(conn.execute(f"SELECT current_setting('{name}')").fetchall()[0][0]).lower()


@pytest.fixture(autouse=True)
def isolated(monkeypatch, tmp_path):
    """No ANOFOX_EXT_PATH, an empty home directory and a network that fails the test."""
    def no_network(*args, **kwargs):
        raise AssertionError(f"network request: {args}")

    monkeypatch.delenv("ANOFOX_EXT_PATH", raising=False)
    monkeypatch.delenv("ANOFOX_ALLOW_INSECURE_DOWNLOAD", raising=False)
    home = tmp_path / "home"
    home.mkdir()
    monkeypatch.setenv("HOME", str(home))
    monkeypatch.setenv("USERPROFILE", str(home))
    monkeypatch.setattr("urllib.request.urlopen", no_network)


# ---------------------------------------------------------------------------
# Fake DuckDB: which connections are opened, and what runs on them
# ---------------------------------------------------------------------------

class _Result:
    def __init__(self, *values):
        self._rows = [(value,) for value in values]

    def fetchone(self):
        return self._rows.pop(0) if self._rows else None

    def fetchall(self):
        rows, self._rows = self._rows, []
        return rows


class _FakeDuckDB:
    """Stands in for duckdb.connect(); *unsigned_files* and *installed* describe the machine."""

    def __init__(self, unsigned_files=True, installed=False, community=False, postal=True):
        self.unsigned_files, self.installed, self.community, self.postal = (
            unsigned_files, installed, community, postal)
        self.connections = []

    def connect(self, database=":memory:", config=None):
        connection = _FakeConnection(self, dict(config or {}))
        self.connections.append(connection)
        return connection

    @property
    def statements(self):
        return [sql for connection in self.connections for sql in connection.statements]


class _FakeConnection:
    def __init__(self, machine, config):
        self.machine, self.config = machine, config
        self.statements, self.telemetry_env, self.closed = [], [], False

    def execute(self, sql, parameters=None):
        assert not self.closed, "statement on a closed connection"
        self.statements.append(sql)
        allows_unsigned = self.config == UNSIGNED
        if "current_setting('allow_unsigned_extensions')" in sql:
            return _Result(allows_unsigned)
        if "duckdb_settings()" in sql:
            return _Result(*(["anofox_tab_postal_auto_download"] if self.machine.postal else []))
        if sql.startswith("INSTALL") and not self.machine.community:
            raise duckdb.IOException("Failed to download extension")
        if sql.startswith("LOAD"):
            self.telemetry_env.append(os.environ.get(TELEMETRY_ENV))
            if sql.startswith("LOAD '"):
                if self.machine.unsigned_files and not allows_unsigned:
                    raise duckdb.IOException(UNSIGNED_ERROR)
            elif not (self.machine.installed or self.machine.community):
                raise duckdb.IOException('Extension "anofox_tabular" not found.')
        return _Result()

    def close(self):
        self.closed = True


@pytest.fixture
def machine(monkeypatch):
    def make(**kwargs):
        fake = _FakeDuckDB(**kwargs)
        monkeypatch.setattr(_connection.duckdb, "connect", fake.connect)
        return fake
    return make


@pytest.fixture
def local_file(tmp_path):
    path = tmp_path / "anofox_tabular.duckdb_extension"
    path.write_bytes(b"local build")
    return str(path)


def _fill_cache(payload=b"cached build", checksum=True):
    loader = AnofoxLoader()
    path = loader._cached_path()
    path.parent.mkdir(parents=True)
    path.write_bytes(payload)
    if checksum:
        loader._cached_checksum_path().write_text(hashlib.sha256(payload).hexdigest())
    return str(path)


class TestAllowUnsigned:
    def test_signed_community_build_keeps_the_signature_check(self, machine):
        fake = machine(community=True)
        conn = anofox.connect()
        assert conn._extension_source == "community"
        assert [c.config for c in fake.connections] == [{}]

    def test_signed_local_binary_keeps_the_signature_check(self, machine, local_file):
        fake = machine(unsigned_files=False)
        conn = anofox.connect(extension_path=local_file)
        assert conn._extension_source == "local"
        assert [c.config for c in fake.connections] == [{}]

    @pytest.mark.parametrize("offline", [False, True])
    def test_unsigned_local_binary_reopens_the_database(self, machine, local_file, offline):
        fake = machine()
        conn = anofox.connect(extension_path=local_file, offline=offline)
        assert conn._extension_source == "local"
        first, second = fake.connections
        assert (first.config, first.closed) == ({}, True)
        assert (second.config, second.closed) == (UNSIGNED, False)
        assert second.statements[0] == f"LOAD '{local_file}'"
        assert conn.native is second

    def test_verified_download_reopens_the_database(self, machine):
        fake = machine()
        cached = _fill_cache()
        conn = anofox.connect()
        assert conn._extension_source == "download"
        assert [c.config for c in fake.connections] == [{}, UNSIGNED]
        assert fake.connections[1].statements == [f"LOAD '{cached}'"]

    def test_insecure_download_opt_in_still_loads(self, machine, monkeypatch):
        """ANOFOX_ALLOW_INSECURE_DOWNLOAD=1 is the caller's own decision to load an unverified file."""
        fake = machine()
        _fill_cache(checksum=False)
        monkeypatch.setenv("ANOFOX_ALLOW_INSECURE_DOWNLOAD", "1")
        assert anofox.connect()._extension_source == "download"
        assert [c.config for c in fake.connections] == [{}, UNSIGNED]

    def test_database_already_open_with_unsigned_allowed(self, tmp_path):
        """DuckDB wants one configuration per database file: follow the earlier connection, unless told not to."""
        database = str(tmp_path / "shop.duckdb")
        unopened = anofox.AnofoxConnection.__new__(anofox.AnofoxConnection)
        unopened._offline = False
        with duckdb.connect(database, config=UNSIGNED):
            unopened._open(database, None, None).close()
            with pytest.raises(duckdb.Error, match="different configuration"):
                unopened._open(database, None, False)

    def test_false_never_enables_unsigned(self, machine, local_file):
        fake = machine()
        with pytest.raises(duckdb.IOException, match="allow_unsigned_extensions"):
            anofox.connect(extension_path=local_file, allow_unsigned=False)
        assert [(c.config, c.closed) for c in fake.connections] == [({}, True)]

    def test_true_opens_once(self, machine, local_file):
        fake = machine()
        anofox.connect(extension_path=local_file, allow_unsigned=True)
        assert [c.config for c in fake.connections] == [UNSIGNED]

    def test_other_load_errors_do_not_reopen(self, machine, local_file, monkeypatch):
        fake = machine()

        def broken(self, conn, local_path=None):
            raise duckdb.IOException("The file was built for DuckDB version v1.4.0")

        monkeypatch.setattr(AnofoxLoader, "load_into", broken)
        with pytest.raises(duckdb.IOException, match="v1.4.0"):
            anofox.connect(extension_path=local_file)
        assert [(c.config, c.closed) for c in fake.connections] == [({}, True)]


class TestOffline:
    def test_installed_extension_is_loaded_without_install(self, machine):
        fake = machine(installed=True)
        conn = anofox.connect(offline=True)
        assert conn._extension_source == "community"
        assert conn.offline is True
        assert fake.statements[0] == "LOAD anofox_tabular"
        assert not any("INSTALL" in sql for sql in fake.statements)
        assert [c.config for c in fake.connections] == [{}]

    def test_nothing_available(self, machine):
        fake = machine()
        with pytest.raises(RuntimeError, match="offline") as error:
            anofox.connect(offline=True)
        assert "extension_path" in str(error.value) and "ANOFOX_EXT_PATH" in str(error.value)
        assert not any("INSTALL" in sql for sql in fake.statements)
        assert all(c.closed for c in fake.connections)

    def test_missing_extension_path_is_named(self, machine):
        machine()
        with pytest.raises(RuntimeError, match="/no/such/file"):
            anofox.connect(offline=True, extension_path="/no/such/file")

    def test_unsigned_cache_needs_an_explicit_opt_in(self, machine):
        fake = machine()
        _fill_cache()
        with pytest.raises(RuntimeError, match="allow_unsigned"):
            anofox.connect(offline=True)
        assert [c.config for c in fake.connections] == [{}]
        assert anofox.connect(offline=True, allow_unsigned=True)._extension_source == "cache"

    def test_signed_cache(self, machine):
        fake = machine(unsigned_files=False)
        _fill_cache()
        assert anofox.connect(offline=True)._extension_source == "cache"
        assert [c.config for c in fake.connections] == [{}]

    @pytest.mark.parametrize("postal", [True, False])
    def test_settings(self, machine, postal):
        fake = machine(installed=True, postal=postal)
        anofox.connect(offline=True)
        sets = [sql for sql in fake.statements if sql.startswith("SET")]
        assert sets == [
            "SET GLOBAL anofox_telemetry_enabled = false",
            "SET GLOBAL anofox_tab_text_auto_download = false",
        ] + (["SET GLOBAL anofox_tab_postal_auto_download = false"] if postal else [])

    def test_failing_settings_close_the_connection(self, machine, monkeypatch):
        """A connection that could still reach the network is not handed out."""
        def broken(self):
            raise duckdb.CatalogException("unrecognized configuration parameter")

        fake = machine(installed=True)
        monkeypatch.setattr(anofox.AnofoxConnection, "_disable_network_settings", broken)
        with pytest.raises(duckdb.CatalogException):
            anofox.connect(offline=True)
        assert [c.closed for c in fake.connections] == [True]

    def test_online_changes_no_settings(self, machine):
        fake = machine(community=True)
        conn = anofox.connect()
        assert conn.offline is False
        assert not any(sql.startswith("SET") for sql in fake.statements)
        with pytest.raises(AttributeError):
            conn.offline = True

    @pytest.mark.parametrize("tampered", [False, True])
    def test_unverifiable_cache_is_neither_loaded_nor_deleted(self, machine, tampered):
        fake = machine()
        cached = Path(_fill_cache(checksum=tampered))
        if tampered:
            cached.write_bytes(b"something else")
        with pytest.raises(RuntimeError, match="offline=True"):
            anofox.connect(offline=True, allow_unsigned=True)
        assert cached.exists()
        assert fake.statements == ["LOAD anofox_tabular"]

    def test_loader_reports_disabled_downloads(self):
        assert AnofoxLoader(offline=True)._download_extension() == (
            None, ["offline mode: remote downloads are disabled"])
        with pytest.raises(RuntimeError, match="remote downloads are disabled"):
            AnofoxLoader(offline=True).ensure_extension()

    @pytest.mark.parametrize("before", [None, "0"])
    def test_loading_sends_no_telemetry(self, machine, monkeypatch, before):
        """LOAD itself sends an event, before any SET can run: opt out for the LOAD."""
        if before is None:
            monkeypatch.delenv(TELEMETRY_ENV, raising=False)
        else:
            monkeypatch.setenv(TELEMETRY_ENV, before)
        fake = machine(installed=True)
        anofox.connect(offline=True)
        assert fake.connections[0].telemetry_env == ["1"]
        assert os.environ.get(TELEMETRY_ENV) == before


# ---------------------------------------------------------------------------
# With the local build
# ---------------------------------------------------------------------------

@pytest.fixture
def local_build(ext_path):
    if ext_path is None:
        pytest.skip("Build anofox_tabular or set ANOFOX_EXT_PATH first")
    return ext_path


class TestLocalBuild:
    def test_offline_settings(self, local_build):
        with anofox.connect(extension_path=local_build, offline=True) as conn:
            assert conn._extension_source == "local"
            assert conn.is_extension_loaded()
            assert _setting(conn, "allow_unsigned_extensions") == "true"
            assert _setting(conn, "anofox_telemetry_enabled") == "false"
            assert _setting(conn, "anofox_tab_text_auto_download") == "false"
            registered = conn.execute(
                "SELECT value FROM duckdb_settings() WHERE name = 'anofox_tab_postal_auto_download'"
            ).fetchall()
            assert registered in ([], [("false",)])
            assert conn.native.cursor().execute(
                "SELECT current_setting('anofox_tab_text_auto_download')").fetchall() == [(False,)]

    def test_offline_without_a_binary(self, local_build):
        with pytest.raises(RuntimeError, match="offline"):
            anofox.connect(offline=True)

    def test_false_rejects_the_unsigned_build(self, local_build):
        with pytest.raises(duckdb.Error, match="allow_unsigned_extensions"):
            anofox.connect(extension_path=local_build, allow_unsigned=False)

    @pytest.mark.parametrize("allow_unsigned", [None, True])
    def test_unsigned_build_loads(self, local_build, allow_unsigned):
        with anofox.connect(extension_path=local_build, allow_unsigned=allow_unsigned) as conn:
            assert conn.is_extension_loaded()

    @pytest.mark.parametrize("path_given", [True, False])
    def test_second_connection_to_an_open_file(self, local_build, tmp_path, monkeypatch, path_given):
        """DuckDB refuses a second connection to an open file with another configuration."""
        database = str(tmp_path / "shop.duckdb")
        if not path_given:
            monkeypatch.setattr(AnofoxLoader, "_install_from_community",
                                lambda self, conn: conn.execute(f"LOAD '{local_build}'"))
        path = local_build if path_given else None
        with anofox.connect(database, extension_path=local_build) as first:
            first.execute("CREATE TABLE t AS SELECT 1 AS a")
            with anofox.connect(database, extension_path=path) as second:
                assert second.execute("SELECT a FROM t").fetchall() == [(1,)]


class TestTempStaging:
    @pytest.fixture
    def database(self, tmp_path):
        path = str(tmp_path / "shop.duckdb")
        with duckdb.connect(path) as con:
            con.execute("CREATE TABLE orders AS SELECT 1 AS id")
        return path

    def test_dataframe_check_on_a_read_only_database(self, local_build, database):
        pd = pytest.importorskip("pandas")
        from anofox import quality

        with duckdb.connect(database, read_only=True, config=UNSIGNED) as con:
            con.execute(f"LOAD '{local_build}'")
            result = quality.volume(con, pd.DataFrame({"id": [1, 2, 3]}), min_rows=3)
            assert (result["status"], result["row_count"]) == ("pass", 3)
            assert con.execute("SELECT table_name FROM duckdb_tables()").fetchall() == [("orders",)]

    def test_file_database_gets_no_permanent_table(self, local_build, database):
        pd = pytest.importorskip("pandas")
        from anofox._table import table_inputs

        with anofox.connect(database, extension_path=local_build) as conn:
            with table_inputs(conn, pd.DataFrame({"email": ["ana@example.com"]})) as (name,):
                permanent = conn.execute(
                    "SELECT table_name FROM duckdb_tables() WHERE NOT temporary").fetchall()
                staged = conn.execute("SELECT table_name FROM duckdb_tables() WHERE temporary").fetchall()
                assert permanent == [("orders",)]
                assert staged == [(name,)]
            assert conn.execute("SELECT count(*) FROM duckdb_tables() WHERE temporary").fetchall() == [(0,)]
