"""Durable batch checkpoints for a single frozen evaluation, with process locking."""
import fcntl
import json
import os
from datetime import datetime,timezone
from pathlib import Path

def atomic_json(path,value):
    temporary=path.with_suffix(path.suffix+'.tmp')
    with temporary.open('w') as stream:
        json.dump(value,stream,ensure_ascii=False,allow_nan=False)
        stream.flush();os.fsync(stream.fileno())
    os.replace(temporary,path)
    fd=os.open(path.parent,os.O_RDONLY|os.O_DIRECTORY)
    try:os.fsync(fd)
    finally:os.close(fd)

class Checkpoints:
    def __init__(self,directory,name,plan):
        self.path=directory/(name+'-chunks');self.path.mkdir(exist_ok=True)
        self.lock=(self.path/'lock').open('a')
        fcntl.flock(self.lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
        marker=directory/(name+'.started')
        expected=dict(plan=plan)
        was_existing=marker.exists()
        if was_existing:
            previous=json.loads(marker.read_text())
            if previous['plan']!=plan:raise ValueError('Refusing to resume a different evaluation plan')
        else:
            with marker.open('x') as out:
                json.dump(dict(expected,started_at=datetime.now(timezone.utc).isoformat()),out)
                out.flush();os.fsync(out.fileno())
        self.resumed=was_existing
        event=dict(at=datetime.now(timezone.utc).isoformat(),resume=was_existing,
                   committed_batches=len(list(self.path.glob('*.json'))),
                   temporary_batches=len(list(self.path.glob('*.json.tmp'))))
        with (directory/(name+'.attempts.jsonl')).open('a') as audit:
            audit.write(json.dumps(event)+'\n');audit.flush();os.fsync(audit.fileno())
    def read(self,index):
        path=self.path/f'{index}.json'
        if path.exists():return json.loads(path.read_text())
        temporary=path.with_suffix(path.suffix+'.tmp')
        if not temporary.exists():return None
        # A complete temporary batch can survive a kill between fsync and rename.
        # Invalid/partial JSON stops recovery rather than silently re-scoring it.
        value=json.loads(temporary.read_text())
        with temporary.open('r') as stream:os.fsync(stream.fileno())
        os.replace(temporary,path)
        fd=os.open(path.parent,os.O_RDONLY|os.O_DIRECTORY)
        try:os.fsync(fd)
        finally:os.close(fd)
        return value
    def write(self,index,value):
        path=self.path/f'{index}.json'
        if path.exists():raise FileExistsError('Refusing to overwrite completed scores')
        atomic_json(path,value)
    def close(self):
        fcntl.flock(self.lock,fcntl.LOCK_UN);self.lock.close()
