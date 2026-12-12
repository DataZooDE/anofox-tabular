"""Local TLS transfer limits and cancellation; no external service is contacted."""
import http.server
import os
from pathlib import Path
import shutil
import ssl
import subprocess
import threading
import time

import duckdb
import pytest


@pytest.fixture
def tls_mirror(tmp_path, monkeypatch):
    openssl=shutil.which('openssl')
    if not openssl: pytest.skip('openssl CLI required for local TLS fixture')
    cert,key=tmp_path/'cert.pem',tmp_path/'key.pem'
    subprocess.run([openssl,'req','-x509','-newkey','rsa:2048','-nodes','-days','1',
                    '-subj','/CN=127.0.0.1','-addext','subjectAltName=IP:127.0.0.1',
                    '-keyout',str(key),'-out',str(cert)],check=True,capture_output=True)
    started,release=threading.Event(),threading.Event()
    requests=[]
    class Handler(http.server.BaseHTTPRequestHandler):
        def log_message(self,*args): pass
        def do_GET(self):
            requests.append(self.path)
            if self.path.startswith('/stall/'):
                self.send_response(200); self.send_header('Content-Length','1000000'); self.end_headers()
                self.wfile.write(b'x'); self.wfile.flush(); started.set(); release.wait(20)
            else:
                scheme='http' if self.path.startswith('/downgrade/') else 'https'
                self.send_response(302)
                self.send_header('Location',f'{scheme}://127.0.0.1:{self.server.server_port}{self.path}')
                self.send_header('Content-Length','0'); self.end_headers()
    try:
        server=http.server.ThreadingHTTPServer(('127.0.0.1',0),Handler)
    except PermissionError:
        pytest.skip('sandbox denies loopback sockets; local TLS transfer tests require an allowed host')
    context=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); context.load_cert_chain(cert,key)
    server.socket=context.wrap_socket(server.socket,server_side=True)
    thread=threading.Thread(target=server.serve_forever,daemon=True); thread.start()
    monkeypatch.setenv('CURL_CA_BUNDLE',str(cert))
    monkeypatch.setenv('HOME',str(tmp_path)); monkeypatch.setenv('USERPROFILE',str(tmp_path))
    yield f'https://127.0.0.1:{server.server_port}',started,release,requests
    release.set(); server.shutdown(); server.server_close(); thread.join(timeout=3)


def connection(ext_path):
    c=duckdb.connect(config={'allow_unsigned_extensions':True})
    c.execute(f"LOAD '{ext_path}'")
    return c


@pytest.mark.parametrize('route,limit',[('redirect',6),('downgrade',1)])
def test_redirect_limits(ext_path,tls_mirror,route,limit):
    base,_,_,requests=tls_mirror
    with connection(ext_path) as c:
        c.execute(f"SET anofox_tab_text_model_base_url='{base}/{route}/'")
        with pytest.raises(duckdb.Error):
            c.execute("SELECT * FROM text_download_model('distilbert-en')")
        assert len(requests)==limit


def test_interrupt_stalled_transfer(ext_path,tls_mirror,tmp_path):
    base,started,release,_=tls_mirror
    with connection(ext_path) as c:
        c.execute(f"SET anofox_tab_text_model_base_url='{base}/stall/'")
        errors=[]
        def download():
            try: c.execute("SELECT * FROM text_download_model('distilbert-en')").fetchall()
            except duckdb.Error as e: errors.append(str(e))
        worker=threading.Thread(target=download,daemon=True); worker.start()
        assert started.wait(5)
        start=time.monotonic(); c.interrupt(); worker.join(timeout=5)
        release.set()
        assert not worker.is_alive(), 'transfer did not react to cancellation'
        assert time.monotonic()-start<5
        assert errors and 'interrupt' in errors[0].lower()
        assert not list(tmp_path.rglob('*.tmp.*'))
        # Cancellation releases the provisioning lock for another connection.
        with connection(ext_path) as other:
            other.execute("SET anofox_tab_text_model_base_url='file:///missing-review-mirror/'")
            with pytest.raises(duckdb.Error):
                other.execute("SELECT * FROM text_download_model('distilbert-en')")


def test_sql_oversized_file(ext_path,tmp_path,monkeypatch):
    source=tmp_path/'mirror/distilbert-en'; source.mkdir(parents=True)
    with (source/'model.q8_0.safetensors').open('wb') as f: f.truncate(100_000_000)
    monkeypatch.setenv('HOME',str(tmp_path)); monkeypatch.setenv('USERPROFILE',str(tmp_path))
    with connection(ext_path) as c:
        c.execute(f"SET anofox_tab_text_model_base_url='file://{tmp_path.as_posix()}/mirror/'")
        with pytest.raises(duckdb.Error,match='maximum download size'):
            c.execute("SELECT * FROM text_download_model('distilbert-en')")
    assert not list(tmp_path.rglob('*.tmp.*'))
