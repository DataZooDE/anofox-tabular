"""Portable collector contracts; no native extension or platform tools required."""
import builtins
import importlib.util
import json
from pathlib import Path, PureWindowsPath
import sys
from types import SimpleNamespace

import psutil
import pytest

import run
import runtime


@pytest.mark.parametrize('platform,raw,expected', [
    ('linux', 12345, 12345 * 1024), ('darwin', 12345, 12345), ('win32', 12345, 12345),
])
def test_peak_is_current_worker_high_water_bytes(monkeypatch, platform, raw, expected):
    monkeypatch.setattr(sys, 'platform', platform)
    resource = SimpleNamespace(RUSAGE_SELF=0)
    def getrusage(who):
        assert who == resource.RUSAGE_SELF  # Never parent or cumulative children.
        return SimpleNamespace(ru_maxrss=raw)
    resource.getrusage = getrusage
    monkeypatch.setitem(sys.modules, 'resource', resource)
    if hasattr(run, 'resource'):
        monkeypatch.setattr(run, 'resource', resource)
    def process(pid):
        assert pid == run.os.getpid()
        return SimpleNamespace(memory_info=lambda: SimpleNamespace(peak_wset=raw, rss=1))
    monkeypatch.setattr(psutil, 'Process', process)
    assert run.peak_rss() == expected


@pytest.mark.parametrize('platform', ['linux', 'darwin', 'win32'])
@pytest.mark.parametrize('value', [0, -1, None, float('nan'), float('inf')])
def test_missing_or_invalid_peak_is_fatal(monkeypatch, platform, value):
    monkeypatch.setattr(sys, 'platform', platform)
    resource = SimpleNamespace(RUSAGE_SELF=0, getrusage=lambda _: SimpleNamespace(ru_maxrss=value))
    monkeypatch.setitem(sys.modules, 'resource', resource)
    if hasattr(run, 'resource'):
        monkeypatch.setattr(run, 'resource', resource)
    monkeypatch.setattr(psutil, 'Process', lambda pid: SimpleNamespace(
        memory_info=lambda: SimpleNamespace(peak_wset=value)))
    with pytest.raises(RuntimeError, match='peak RSS'):
        run.peak_rss()


def test_windows_missing_peak_field_does_not_fall_back_to_current_rss(monkeypatch):
    monkeypatch.setattr(sys, 'platform', 'win32')
    monkeypatch.setattr(psutil, 'Process', lambda pid: SimpleNamespace(
        memory_info=lambda: SimpleNamespace(rss=123)))
    with pytest.raises(RuntimeError, match='peak RSS'):
        run.peak_rss()


def test_import_does_not_require_unix_resource(monkeypatch):
    original = builtins.__import__
    def no_resource(name, *args, **kwargs):
        if name == 'resource':
            raise ModuleNotFoundError('resource unavailable on Windows')
        return original(name, *args, **kwargs)
    monkeypatch.setattr(builtins, '__import__', no_resource)
    spec = importlib.util.spec_from_file_location('portable_runner', run.__file__)
    spec.loader.exec_module(importlib.util.module_from_spec(spec))


def test_load_average_on_windows(monkeypatch):
    monkeypatch.delattr(run.os, 'getloadavg', raising=False)
    monkeypatch.setattr(psutil, 'getloadavg', lambda: (1.0, 2.0, 3.0))
    assert run.system_load() == (1.0, 2.0, 3.0)


@pytest.mark.parametrize('platform,names', [
    ('linux', ['libopenvino.so.2500', 'libtbb.so.12']),
    ('darwin', ['libopenvino.2500.dylib', 'libtbb.12.dylib']),
    ('win32', ['openvino.dll', 'tbb12.DLL']),
])
def test_loaded_inference_plugins(monkeypatch, tmp_path, platform, names):
    monkeypatch.setattr(sys, 'platform', platform)
    paths = [tmp_path / name for name in [*names, 'unrelated.dll']]
    for path in paths:
        path.write_bytes(b'plugin')
    # macOS psutil has no memory_maps; its dyld images must be used instead.
    monkeypatch.setattr(run, 'loaded_library_paths', lambda: [str(p) for p in paths], raising=False)
    assert run.loaded_plugins() == sorted(str(p) for p in paths[:2])


def test_linux_inventory_spaces_recursion_and_system_exclusions(monkeypatch, tmp_path):
    monkeypatch.setattr(sys, 'platform', 'linux')
    directory = tmp_path / 'shipped libs'
    directory.mkdir()
    ext, lib, child = [directory / n for n in ('anofox_tabular.duckdb_extension', 'libner.so', 'libdependency.so')]
    for p in (ext, lib, child):
        p.write_bytes(p.name.encode())
    outputs = {ext: f'libner.so => {lib} (0x123)\nlibc.so.6 => /lib/libc.so.6 (0x1)',
               lib: f'libdependency.so => {child} (0x2)', child: '/lib64/ld-linux-x86-64.so.2 (0x3)'}
    def command(cmd, **kwargs):
        assert cmd[0] == 'ldd'
        return SimpleNamespace(stdout=outputs[Path(cmd[1])])
    monkeypatch.setattr(run.subprocess, 'run', command)
    files = run.runtime_manifest(ext, [str(lib)])
    assert {f['path'] for f in files} == {str(p) for p in (ext, lib, child)}
    assert sum(f['bytes'] for f in files) == sum(p.stat().st_size for p in (ext, lib, child))
    assert all(len(f['sha256']) == 64 for f in files)


def test_macos_inventory_resolves_rpaths_loader_paths_and_excludes_os(monkeypatch, tmp_path):
    monkeypatch.setattr(sys, 'platform', 'darwin')
    libs = tmp_path / 'shipped libs'
    libs.mkdir()
    ext = tmp_path / 'anofox_tabular.duckdb_extension'
    lib, child = libs / 'libner.dylib', libs / 'libchild.dylib'
    for p in (ext, lib, child):
        p.write_bytes(b'library')
    dependencies = {ext: '@rpath/libner.dylib', lib: '@loader_path/libchild.dylib', child: '@rpath/libner.dylib'}
    def command(cmd, **kwargs):
        assert cmd[:1] == ['otool']
        path = Path(cmd[-1])
        if cmd[1] == '-l':
            return SimpleNamespace(stdout=('Load command 1\n cmd LC_RPATH\n cmdsize 48\n'
                ' path @loader_path/shipped libs (offset 12)\n') if path == ext else '')
        assert cmd[1] == '-L'
        return SimpleNamespace(stdout=f'{path}:\n\t{dependencies[path]} (compatibility version 1.0.0, current version 1.0.0)\n'
            '\t/usr/lib/libSystem.B.dylib (compatibility version 1.0.0, current version 1.0.0)\n'
            '\t/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation (compatibility version 1.0.0, current version 1.0.0)\n')
    monkeypatch.setattr(run.subprocess, 'run', command)
    assert {f['path'] for f in run.runtime_manifest(ext, [])} == {str(p) for p in (ext, lib, child)}


def test_windows_inventory_recursive_case_insensitive_and_system_paths(monkeypatch, tmp_path):
    monkeypatch.setattr(sys, 'platform', 'win32')
    shipped, system = tmp_path / 'Program Files', tmp_path / 'Windows' / 'System32'
    shipped.mkdir()
    system.mkdir(parents=True)
    ext, lib, child = [shipped / n for n in ('anofox_tabular.duckdb_extension', 'ner.DLL', 'child.dll')]
    for p in (ext, lib, child, system / 'KERNEL32.dll'):
        p.write_bytes(b'library')
    monkeypatch.setenv('SystemRoot', str(system.parent))
    monkeypatch.setenv('PATH', str(shipped))
    dependencies = {ext: 'ner.dll\n    KERNEL32.dll\n    api-ms-win-core-synch-l1-2-0.dll', lib: 'CHILD.dll', child: 'KERNEL32.dll'}
    def command(cmd, **kwargs):
        assert cmd[:2] == ['dumpbin', '/DEPENDENTS']
        return SimpleNamespace(stdout=f'Dump of file {cmd[-1]}\n\n  Image has the following dependencies:\n\n    {dependencies[Path(cmd[-1])]}\n\n  Summary\n')
    monkeypatch.setattr(run.subprocess, 'run', command)
    files = run.runtime_manifest(ext, [str(lib)])
    assert {f['path'] for f in files} == {str(p) for p in (ext, lib, child)}


@pytest.mark.parametrize('platform,output', [
    ('linux', 'libner.so => not found'),
    ('darwin', 'extension:\n\t@rpath/missing.dylib (compatibility version 1.0.0, current version 1.0.0)'),
    ('win32', '  Image has the following dependencies:\n\n    missing.dll\n\n  Summary'),
])
def test_unresolved_dependency_is_fatal(monkeypatch, tmp_path, platform, output):
    monkeypatch.setattr(sys, 'platform', platform)
    ext = tmp_path / 'anofox_tabular.duckdb_extension'
    ext.write_bytes(b'extension')
    monkeypatch.setenv('PATH', str(tmp_path))
    monkeypatch.setattr(run.subprocess, 'run', lambda *a, **k: SimpleNamespace(stdout=output))
    with pytest.raises(RuntimeError, match='not found|resolve|missing'):
        run.runtime_manifest(ext, [])


@pytest.mark.parametrize('platform', ['linux', 'darwin', 'win32'])
def test_missing_inventory_tool_is_fatal(monkeypatch, tmp_path, platform):
    monkeypatch.setattr(sys, 'platform', platform)
    ext = tmp_path / 'anofox_tabular.duckdb_extension'
    ext.write_bytes(b'extension')
    def unavailable(*a, **k):
        raise FileNotFoundError('missing inventory tool')
    monkeypatch.setattr(run.subprocess, 'run', unavailable)
    with pytest.raises((RuntimeError, FileNotFoundError), match='missing|inventory'):
        run.runtime_manifest(ext, [])


def test_extension_filename_and_windows_sql_path(monkeypatch, tmp_path):
    monkeypatch.delenv('ANOFOX_EXT_PATH', raising=False)
    monkeypatch.setattr(runtime, 'ROOT', tmp_path)
    expected = tmp_path / 'build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension'
    expected.parent.mkdir(parents=True)
    expected.write_bytes(b'extension')
    assert runtime.extension_path() == expected
    windows = PureWindowsPath("C:/Program Files/O'Brien/anofox_tabular.duckdb_extension")
    monkeypatch.setattr(runtime, 'extension_path', lambda: windows)
    statements = []
    class Connection:
        def execute(self, sql, *args):
            statements.append(sql)
            return self
        def fetchone(self):
            return [.5]
    monkeypatch.setitem(sys.modules, 'duckdb', SimpleNamespace(connect=lambda **kw: Connection()))
    runtime.connect('distilbert-en')
    assert statements[0] == "LOAD 'C:\\Program Files\\O''Brien\\anofox_tabular.duckdb_extension'"


@pytest.mark.parametrize('platform', ['linux', 'darwin', 'win32'])
def test_worker_records_own_peak_and_utf8_or_aborts(monkeypatch, tmp_path, platform):
    monkeypatch.setattr(sys, 'platform', platform)
    monkeypatch.setitem(sys.modules, 'duckdb', SimpleNamespace(__version__='test'))
    connection = SimpleNamespace(execute=lambda *a: SimpleNamespace(fetchone=lambda: ['test']))
    monkeypatch.setattr(run, 'connect', lambda *a: connection)
    monkeypatch.setattr(run, 'detect', lambda *a: [dict(type='NAME', text='李')])
    monkeypatch.setattr(run, 'require_loaded', lambda *a: dict(model_status='LOADED'))
    monkeypatch.setattr(run, 'loaded_plugins', lambda: [])
    monkeypatch.setattr(run, 'system_load', lambda: (1., 2., 3.), raising=False)
    monkeypatch.setattr(run, 'peak_rss', lambda: 45678)
    corpus = tmp_path / 'corpus.jsonl'
    corpus.write_text('{"text": "李"}\n', encoding='utf-8')
    args = SimpleNamespace(worker='cold', model='distilbert-en', threads=1, corpus=corpus, out=tmp_path / 'worker.json')
    # Require explicit UTF-8 even when this test runs on a UTF-8 Linux host.
    read, write = Path.read_text, Path.write_text
    def read_utf8(path, *a, **kw):
        assert kw.get('encoding') == 'utf-8'
        return read(path, *a, **kw)
    def write_utf8(path, *a, **kw):
        assert kw.get('encoding') == 'utf-8'
        return write(path, *a, **kw)
    monkeypatch.setattr(Path, 'read_text', read_utf8)
    monkeypatch.setattr(Path, 'write_text', write_utf8)
    run.worker(args)
    assert json.loads(args.out.read_text(encoding='utf-8'))['peak_rss_bytes'] == 45678
    args.out.unlink()
    def missing():
        raise RuntimeError('Cannot measure peak RSS')
    monkeypatch.setattr(run, 'peak_rss', missing)
    with pytest.raises(RuntimeError, match='peak RSS'):
        run.worker(args)
    assert not args.out.exists()


def test_macos_enumerates_dyld_images_without_psutil_maps(monkeypatch):
    import ctypes
    class Function:
        def __init__(self, call):
            self.call = call
        def __call__(self, *args):
            return self.call(*args)
    images = [b'/usr/lib/libSystem.B.dylib', b'/opt/shipped/libopenvino.dylib']
    dyld = SimpleNamespace(_dyld_image_count=Function(lambda: len(images)),
                           _dyld_get_image_name=Function(lambda i: images[i]))
    monkeypatch.setattr(sys, 'platform', 'darwin')
    monkeypatch.setattr(ctypes, 'CDLL', lambda name: dyld)
    monkeypatch.setattr(psutil, 'Process', lambda *a: pytest.fail('macOS memory_maps is unavailable'))
    assert run.loaded_library_paths() == [p.decode() for p in images]
    assert dyld._dyld_get_image_name.restype is ctypes.c_char_p
    assert dyld._dyld_image_count.restype is ctypes.c_uint32


@pytest.mark.parametrize('platform', ['linux', 'win32'])
def test_mapped_libraries_belong_to_worker(monkeypatch, platform):
    monkeypatch.setattr(sys, 'platform', platform)
    def process(pid):
        assert pid == run.os.getpid()
        return SimpleNamespace(memory_maps=lambda: [SimpleNamespace(path='loaded-library')])
    monkeypatch.setattr(psutil, 'Process', process)
    assert run.loaded_library_paths() == ['loaded-library']


@pytest.mark.parametrize('platform', ['linux', 'darwin', 'win32'])
def test_empty_inventory_cannot_silently_report_extension_only(monkeypatch, tmp_path, platform):
    monkeypatch.setattr(sys, 'platform', platform)
    ext = tmp_path / 'anofox_tabular.duckdb_extension'
    ext.write_bytes(b'extension')
    monkeypatch.setattr(run.subprocess, 'run', lambda *a, **k: SimpleNamespace(stdout=''))
    with pytest.raises(RuntimeError, match='inventory'):
        run.runtime_manifest(ext, [])


def test_gate_cli_reads_utf8_independent_of_windows_code_page(monkeypatch, tmp_path):
    import gates
    paths = [tmp_path / name for name in ('baseline.json', 'candidate.json', 'reference.json')]
    for path in paths:
        path.write_text('{"machine": {"cpu": "李"}}', encoding='utf-8')
    read = Path.read_text
    def read_utf8(path, *a, **kw):
        assert kw.get('encoding') == 'utf-8'
        return read(path, *a, **kw)
    monkeypatch.setattr(Path, 'read_text', read_utf8)
    monkeypatch.setattr(sys, 'argv', ['gates.py', '--baseline', str(paths[0]), '--candidate', str(paths[1]),
                                    '--reference', str(paths[2]), '--platform-mode', 'cross'])
    def compare(baseline, candidate, mode, reference, **kwargs):
        assert baseline == candidate == reference == {'machine': {'cpu': '李'}}
        assert mode == 'cross'
        return []
    monkeypatch.setattr(gates, 'compare', compare)
    assert gates.main() == 0


def test_windows_inventory_follows_delay_imports_on_path(monkeypatch, tmp_path):
    monkeypatch.setattr(sys, 'platform', 'win32')
    dll_dir = tmp_path / 'runtime DLLs'
    dll_dir.mkdir()
    ext, dll = tmp_path / 'anofox_tabular.duckdb_extension', dll_dir / 'delayed.dll'
    ext.write_bytes(b'extension')
    dll.write_bytes(b'library')
    monkeypatch.setenv('PATH', f'{tmp_path / "unused"};"{dll_dir}"')
    def command(cmd, **kwargs):
        output = ('  Image has the following delay load dependencies:\n\n    delayed.dll\n'
                  if Path(cmd[-1]) == ext else '')
        return SimpleNamespace(stdout=output + '\n  Summary\n')
    monkeypatch.setattr(run.subprocess, 'run', command)
    assert {f['path'] for f in run.runtime_manifest(ext, [])} == {str(ext), str(dll)}


def test_macos_executable_relative_rpath(monkeypatch, tmp_path):
    executable = tmp_path / 'python bin' / 'python'
    executable.parent.mkdir()
    executable.write_bytes(b'host')
    monkeypatch.setattr(sys, 'executable', str(executable))
    assert run.macos_expand('@executable_path/../lib', tmp_path / 'extension') == executable.parent / '../lib'


def test_windows_plugin_paths_preserve_backslashes(monkeypatch):
    paths = [r'C:\Program Files\NER\openvino.dll', r'C:\Program Files\NER\tbb12.dll']
    monkeypatch.setattr(run, 'loaded_library_paths', lambda: paths)
    monkeypatch.setattr(Path, 'is_file', lambda self: True)
    assert run.loaded_plugins() == paths
