"""SQL cache contract against the real locally provisioned model; no network."""
import os
import subprocess
from pathlib import Path
import pytest

ROOT = Path(__file__).resolve().parents[2]


@pytest.mark.parametrize('name,format_name', [('granite-embedding-278m-multilingual', 'granite-f32-v1'),
                                            ('multilingual-e5-small', 'e5-f32-v1')])
def test_process_cache_loads_once_across_expressions_and_statements(name, format_name):
    model = Path.home()/f'.duckdb/extensions/anofox/text/{name}/{format_name}/f32.safetensors'
    cli = ROOT/'build/release/duckdb'
    extension = ROOT/'build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension'
    if not model.exists() or not cli.exists() or not extension.exists():
        pytest.skip('local embedding artifacts and release build required')
    sql = f"""LOAD '{extension}';
    SET anofox_tab_trace_level='info';
    SET anofox_tab_text_auto_download=false;
    SET anofox_tab_text_embed_model='{name}';
    SET threads=4;
    SELECT array_cosine_similarity(text_embed(t,'query'), text_embed(t,'passage'))
      FROM (VALUES ('steel screw'),('Müller GmbH')) v(t);
    SELECT text_embed(t) IS NOT NULL FROM (VALUES ('steel screw')) v(t);
    """
    run = subprocess.run([str(cli),'-unsigned','-c',sql],env=dict(os.environ,DATAZOO_DISABLE_TELEMETRY='1'),
                         text=True,capture_output=True,timeout=120)
    assert run.returncode == 0,run.stderr
    assert run.stderr.count(f'text_embed: process cache loaded {name}@') == 1,run.stderr
    assert run.stderr.count('unigram_tokenizer: loaded') == 1,run.stderr


@pytest.mark.parametrize('name,format_name', [('granite-embedding-278m-multilingual', 'granite-f32-v1'),
                                            ('multilingual-e5-small', 'e5-f32-v1')])
def test_truncation_is_logged_once_per_chunk(name, format_name):
    model = Path.home()/f'.duckdb/extensions/anofox/text/{name}/{format_name}/f32.safetensors'
    cli = ROOT/'build/release/duckdb'
    extension = ROOT/'build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension'
    if not model.exists() or not cli.exists() or not extension.exists():
        pytest.skip('local embedding artifacts and release build required')
    sql = f"""LOAD '{extension}'; SET anofox_tab_trace_level='info'; SET anofox_tab_text_auto_download=false; SET threads=4;
    SET anofox_tab_text_embed_model='{name}';
    SELECT text_embed(t) IS NOT NULL
      FROM (VALUES (repeat('ü',32768)),(repeat('📦',16384))) v(t);
    """
    run = subprocess.run([str(cli),'-unsigned','-c',sql],env=dict(os.environ,DATAZOO_DISABLE_TELEMETRY='1'),
                         text=True,capture_output=True,timeout=120)
    assert run.returncode == 0,run.stderr
    assert run.stderr.count('text_embed: truncated ') == 1,run.stderr
    assert 'truncated 2 row(s) in chunk' in run.stderr
