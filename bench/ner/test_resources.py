from types import SimpleNamespace

import pytest

from run import runtime_manifest


def test_dependency_footprint_deduplicates_and_excludes_system_loader(tmp_path, monkeypatch):
    extension = tmp_path / "extension.so"
    library = tmp_path / "libopenvino.so"
    alias = tmp_path / "libopenvino.so.1"
    extension.write_bytes(b"extension")
    library.write_bytes(b"library")
    alias.symlink_to(library)
    monkeypatch.setattr("run.subprocess.run", lambda *a, **k: SimpleNamespace(stdout=(
        f"libopenvino.so.1 => {alias} (0x123)\n"
        "libc.so.6 => /not/needed/libc.so.6 (0x456)\n"
        "/lib64/ld-linux-x86-64.so.2 (0x789)\n")))
    files = runtime_manifest(extension, [str(library)])
    assert {f["path"] for f in files} == {str(extension), str(library)}
    assert sum(f["bytes"] for f in files) == 16


def test_missing_library_fails(tmp_path, monkeypatch):
    extension = tmp_path / "extension.so"
    extension.write_bytes(b"extension")
    monkeypatch.setattr("run.subprocess.run", lambda *a, **k: SimpleNamespace(stdout="libopenvino.so => not found"))
    with pytest.raises(RuntimeError, match="not found"):
        runtime_manifest(extension, [])
