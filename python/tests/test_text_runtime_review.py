"""PR 159 boundary and caller-ownership regressions (offline)."""
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
import threading

import duckdb
import pytest

ROOT = Path(__file__).resolve().parents[2]


def connect(ext_path):
    c = duckdb.connect(config={'allow_unsigned_extensions': True})
    c.execute(f"LOAD '{ext_path}'")
    return c


@pytest.mark.parametrize('url', ['http://example.test/', 'gopher://example.test/', 'ftp://example.test/'])
@pytest.mark.parametrize('name', ['anofox_tab_text_model_base_url', 'anofox_ner_model_base_url'])
def test_transport_scheme(ext_path, name, url):
    with connect(ext_path) as c:
        with pytest.raises(duckdb.Error, match='https://.*file://'):
            c.execute(f"SET {name} = '{url}'")


@pytest.mark.parametrize('name,value', [('anofox_tab_text_model_base_url','NULL'),
    ('anofox_tab_text_cache_size','-1'), ('anofox_tab_text_ner_model','NULL'),
    ('anofox_tab_text_auto_download','NULL')])
def test_canonical_error_names(ext_path, name, value):
    with connect(ext_path) as c:
        with pytest.raises(duckdb.Error, match=name):
            c.execute(f'SET {name} = {value}')


def test_external_access_explicit(ext_path):
    with connect(ext_path) as c:
        c.execute('SET enable_external_access=false')
        with pytest.raises(duckdb.Error, match='enable_external_access'):
            c.execute("SELECT * FROM text_download_model('distilbert-en')")


def test_connection_selection(ext_path):
    with connect(ext_path) as a, connect(ext_path) as b:
        a.execute("SET anofox_tab_text_ner_model='distilbert-en'")
        b.execute("SET anofox_tab_text_ner_model='bert-multi'")
        for c, name in [(a,'distilbert-en'), (b,'bert-multi')]:
            assert c.execute("SELECT model FROM text_model_status() WHERE active AND task='ner'").fetchone()[0] == name
            assert c.execute("SELECT current_setting('anofox_ner_model')").fetchone()[0] == name


def test_concurrent_global_aliases(ext_path):
    with connect(ext_path) as root:
        a, b = root.cursor(), root.cursor()
        barrier = threading.Barrier(2)
        failures = []
        def writer(c, name, value):
            try:
                for _ in range(100):
                    barrier.wait()
                    c.execute(f'SET GLOBAL {name}={value}')
                    barrier.wait()
                    x,y=c.execute("SELECT current_setting('anofox_tab_text_cache_size'),current_setting('anofox_ner_cache_size')").fetchone()
                    if x != y: failures.append((x,y))
                    barrier.wait()
            except BaseException as e:
                failures.append(str(e)); barrier.abort()
        threads=[threading.Thread(target=writer,args=(a,'anofox_tab_text_cache_size',17)),
                 threading.Thread(target=writer,args=(b,'anofox_ner_cache_size',23))]
        for t in threads: t.start()
        for t in threads: t.join(timeout=30)
        assert not any(t.is_alive() for t in threads)
        assert not failures


def isolated(ext_path, home, script):
    preamble=f"import duckdb\nc=duckdb.connect(config={{'allow_unsigned_extensions':True}})\nc.execute(\"LOAD '{ext_path}'\")\n"
    return subprocess.run([sys.executable,'-c',preamble+script],env=dict(os.environ,HOME=str(home),USERPROFILE=str(home),DATAZOO_DISABLE_TELEMETRY='1'),capture_output=True,text=True,timeout=60)


def test_external_access_implicit(ext_path,tmp_path):
    r=isolated(ext_path,tmp_path,"""
c.execute("SET anofox_tab_text_model_base_url='file:///missing-review-mirror/'")
c.execute('SET anofox_ner_required=true')
c.execute('SET enable_external_access=false')
try:
 c.execute("SELECT pii_detect('John Smith works at Microsoft in Seattle.')")
except duckdb.Error as e:
 assert 'enable_external_access' in str(e), str(e)
else: raise AssertionError('download allowed')
""")
    assert r.returncode==0,r.stderr


def test_status_uses_sizes_only(ext_path,tmp_path):
    manifest=json.loads((ROOT/'tools/export_ner/manifest.json').read_text())
    dest=tmp_path/'.duckdb/extensions/anofox/ner/distilbert-en/2'
    dest.mkdir(parents=True)
    for name in ('model.q8_0.safetensors','vocab.txt','config.json'):
        with (dest/name).open('wb') as f: f.truncate(manifest['models']['distilbert-en']['files'][name]['size'])
    r=isolated(ext_path,tmp_path,"assert c.execute(\"SELECT status FROM text_model_status() WHERE model='distilbert-en'\").fetchone()[0]=='ready'")
    assert r.returncode==0,r.stderr


def generator():
    spec=importlib.util.spec_from_file_location('registry',ROOT/'scripts/generate_ner_registry.py')
    module=importlib.util.module_from_spec(spec); spec.loader.exec_module(module)
    return module


@pytest.mark.parametrize('field,value', [('name','../escape'),('format','/tmp/escape'),('format','..'),
    ('runtime_files',[]),('runtime_files',['../config.json']),('runtime_files',['C:\\escape']),('runtime_files',['/tmp/config'])])
def test_registry_rejects_paths(tmp_path,field,value):
    manifest={'format_version':1,'hf_revision':'a'*40,'models':{'safe':{'license':'MIT','task':'embed','runtime_files':['config.json']}}}
    if field=='name': manifest['models'][value]=manifest['models'].pop('safe')
    else: manifest['models']['safe'][field]=value
    with pytest.raises(ValueError):
        generator().generate(manifest,tmp_path,'datazoo/anofox-text-models')


def test_two_connections_load_different_models(ext_path):
    with connect(ext_path) as root:
        a,b=root.cursor(),root.cursor()
        for c,model in [(a,'distilbert-en'),(b,'bert-multi')]:
            c.execute(f"SET anofox_tab_text_ner_model='{model}'")
            c.execute('SET anofox_tab_text_auto_download=false')
            c.execute('SET anofox_ner_required=true')
        # Real-model regression, opt in only where assets have been provisioned.
        if a.execute("SELECT count(*) FROM text_model_status() WHERE model IN ('distilbert-en','bert-multi') AND status='ready'").fetchone()[0]!=2:
            pytest.skip('two verified NER models required')
        for c,model in [(a,'distilbert-en'),(b,'bert-multi'),(a,'distilbert-en')]:
            c.execute("SELECT pii_detect('John Smith works at Microsoft in Seattle.')").fetchall()
            path,status=c.execute("SELECT model_path,model_status FROM anofox_ner_status()").fetchone()
            assert status=='LOADED' and f'/{model}/' in path
        a.execute('SET anofox_tab_text_cache_size=0')
        b.execute('SET anofox_tab_text_cache_size=13')
        assert a.execute("SELECT current_setting('anofox_ner_cache_size')").fetchone()[0]==0
        assert b.execute("SELECT current_setting('anofox_ner_cache_size')").fetchone()[0]==13


def test_mirror_selection_and_repair(ext_path,tmp_path):
    source=Path(os.environ.get('ANOFOX_TEST_NER_MODEL_DIR',Path.home()/'.cache/anofox-ner-models'))
    if not (source/'distilbert-en/config.json').is_file(): pytest.skip('verified NER mirror required')
    r=isolated(ext_path,tmp_path,f"""
a,b=c.cursor(),c.cursor()
a.execute("SET anofox_tab_text_model_base_url='file://{source.as_posix()}/'")
b.execute("SET anofox_tab_text_model_base_url='file:///missing-review-mirror/'")
for con in (a,b):
 con.execute("SET anofox_tab_text_ner_model='distilbert-en'")
 con.execute('SET anofox_ner_required=true')
try: b.execute("SELECT pii_detect('John Smith works at Microsoft in Seattle.')")
except duckdb.Error: pass
else: raise AssertionError('bad mirror succeeded')
a.execute("SELECT pii_detect('John Smith works at Microsoft in Seattle.')")
assert a.execute('SELECT model_status FROM anofox_ner_status()').fetchone()[0]=='LOADED'
assert b.execute('SELECT model_status FROM anofox_ner_status()').fetchone()[0]=='FAILED'
from pathlib import Path
config=Path.home()/'.duckdb/extensions/anofox/ner/distilbert-en/2/config.json'
config.write_bytes(b'broken')
a.execute('SET anofox_tab_text_auto_download=false')
assert a.execute("SELECT status FROM text_download_model('distilbert-en')").fetchone()[0]=='ready'
assert config.read_bytes()==Path('{source.as_posix()}/distilbert-en/config.json').read_bytes()
""")
    assert r.returncode==0,r.stderr
