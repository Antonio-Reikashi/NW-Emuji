#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: MIT
from contextlib import contextmanager
from pathlib import Path
import os,time,datetime
@contextmanager
def host_slot(label,wait_seconds=0,lock_path=None):
    lock=Path(lock_path) if lock_path is not None else Path(__file__).resolve().parents[2]/'OpenPS2/Build/HostSlot/BENCH.lock'
    lock.parent.mkdir(parents=True,exist_ok=True)
    deadline=time.monotonic()+wait_seconds
    while True:
        try:fd=os.open(lock,os.O_CREAT|os.O_EXCL|os.O_WRONLY,0o600);break
        except FileExistsError:
            if time.monotonic()>=deadline:
                try:owner=lock.read_text().strip()
                except FileNotFoundError:continue
                raise SystemExit('Host occupied: '+owner)
            time.sleep(1)
    identity=os.fstat(fd).st_ino
    lease=f'build {label} {datetime.datetime.now():%H:%M:%S} pid={os.getpid()}\n'
    try:
        os.write(fd,lease.encode());os.close(fd);yield
    finally:
        try:
            if lock.stat().st_ino==identity and lock.read_text()==lease:lock.unlink()
        except FileNotFoundError:pass

if __name__=='__main__':
    import subprocess,sys
    args=sys.argv[1:];wait=0
    if args and args[0]=='--wait':wait=900;args=args[1:]
    if not args:raise SystemExit('Usage: host_slot.py [--wait] command [args...]')
    with host_slot('UNIFIED-VALIDATION',wait_seconds=wait):
        result=subprocess.run(args)
    raise SystemExit(result.returncode)
