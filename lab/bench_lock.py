"""Pair benchmark gates with the incremental builder's lock; refuse active compiles."""
import fcntl, os, threading
from pathlib import Path
from contextlib import contextmanager
def builds():
    for comm in Path('/proc').glob('[0-9]*/comm'):
        try:
            if comm.read_text().strip() in {"cc1plus","cc1","clang++","clang","rustc","ld.lld","ninja","glslangValidato","glslangValidator","x86_64-w64-ming","lto1","ld.gold"}:
                yield f"{comm.parent.name} {comm.read_text().strip()}"
        except OSError:pass

@contextmanager
def exclusive(lock=None):
    if lock is None:
        lock=os.environ.get("NVR_BENCH_LOCK") or Path(os.environ["XDG_RUNTIME_DIR"])/"nvr-benchmark.lock"
    with open(lock,'a+b') as f:
        fcntl.flock(f,fcntl.LOCK_EX|fcntl.LOCK_NB)
        offenders=set(builds())
        if offenders:raise RuntimeError(sorted(offenders))
        cancelled=threading.Event()
        def monitor():
            while not cancelled.wait(.37):
                offenders.update(builds())
        worker=threading.Thread(target=monitor,daemon=True)
        worker.start()
        try:yield
        finally:
            cancelled.set()
            worker.join()
            if offenders:raise RuntimeError("Compile overlap, reject block "+str(sorted(offenders)))
