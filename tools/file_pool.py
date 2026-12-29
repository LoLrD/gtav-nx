import fcntl
import gc
import multiprocessing
import multiprocessing.connection
import os
import pickle
import sys
import traceback
from concurrent.futures.process import BrokenProcessPool, ProcessPoolExecutor

_job = None
_worker = False
shared = None


def jobs():
    if _worker or multiprocessing.current_process().daemon:
        return 1
    return max(1, int(os.environ.get('POST_CODEGEN_JOBS') or os.cpu_count() or 1))


def spans(count, parts=None):
    parts = max(1, min(count, parts or jobs() * 4))
    edges = [count * k // parts for k in range(parts + 1)]
    return [(edges[k], edges[k + 1]) for k in range(parts)]


def _start_worker():
    global _worker
    _worker = True
    gc.disable()


def _call(item):
    func, args = _job
    try:
        return False, func(item, *args)
    except SystemExit as e:
        return True, e.code


def _results(out):
    results = []
    for exited, value in out:
        if exited:
            raise SystemExit(value)
        results.append(value)
    return results


def pool_map(func, items, *args):
    global _job
    items = list(items)
    workers = min(jobs(), len(items))
    if workers <= 1:
        return [func(item, *args) for item in items]
    _job = (func, args)
    try:
        with ProcessPoolExecutor(workers, multiprocessing.get_context('fork'), _start_worker) as pool:
            out = list(pool.map(_call, items, chunksize=max(1, len(items) // (workers * 32))))
    except BrokenProcessPool:
        raise SystemExit(f'{os.path.basename(sys.argv[0])}: one of {workers} worker processes died (out of memory?); '
                         'run with fewer jobs: JOBS (POST_CODEGEN_JOBS)') from None
    finally:
        _job = None
    return _results(out)


def apart(make):
    here, there = os.pipe()
    pid = os.fork()
    if pid:
        os.close(there)
        with os.fdopen(here, 'rb') as f:
            data = f.read()
        _, status = os.waitpid(pid, 0)
        if status or not data:
            raise SystemExit(f'{os.path.basename(sys.argv[0])}: a worker process died (out of memory?); run with fewer jobs: JOBS (POST_CODEGEN_JOBS)')
        made, got = pickle.loads(data)
        if made:
            return got
        raise got
    code = 1
    try:
        os.close(here)
        try:
            got = True, make()
        except Exception as e:
            got = False, e
        with os.fdopen(there, 'wb') as f:
            pickle.dump(got, f, pickle.HIGHEST_PROTOCOL)
        code = 0
    except BaseException:
        traceback.print_exc()
    finally:
        os._exit(code)


def once(name, make):
    if not shared:
        return apart(make)
    path = f'{shared}.{name}'
    with open(path, 'a+b') as f:
        fcntl.flock(f, fcntl.LOCK_EX)
        if f.seek(0, os.SEEK_END):
            f.seek(0)
            return pickle.load(f)
        got = apart(make)
        pickle.dump(got, f, pickle.HIGHEST_PROTOCOL)
        f.flush()
        return got


def _serve(conn, func):
    _start_worker()
    while True:
        items = conn.recv()
        if items is None:
            return
        try:
            conn.send((0, [func(item) for item in items]))
        except SystemExit as e:
            conn.send((1, e.code))
        except Exception:
            conn.send((2, traceback.format_exc()))


class Shards:
    def __init__(self, func, key):
        self.func, self.key = func, key
        self.workers = []
        self.owner = {}

    def __enter__(self):
        if jobs() > 1:
            context = multiprocessing.get_context('fork')
            for _ in range(jobs()):
                here, there = context.Pipe()
                process = context.Process(target=_serve, args=(there, self.func), daemon=True)
                process.start()
                there.close()
                self.workers.append((process, here))
        return self

    def __exit__(self, *exc):
        for process, conn in self.workers:
            try:
                conn.send(None)
            except OSError:
                pass
        for process, conn in self.workers:
            process.join(5)
            if process.is_alive():
                process.terminate()
        self.workers = []

    def map(self, items):
        items = list(items)
        if not self.workers:
            return [self.func(item) for item in items]
        keys = [self.key(item) for item in items]
        owned = [[] for _ in self.workers]
        free = []
        for k, key in enumerate(keys):
            if key in self.owner:
                owned[self.owner[key]].append(k)
            else:
                free.append(k)
        size = max(1, min(256, len(free) // (len(self.workers) * 8)))
        chunks = iter([free[k:k + size] for k in range(0, len(free), size)])
        pending = [[] for _ in self.workers]

        def send(w, positions):
            for k in positions:
                self.owner.setdefault(keys[k], w)
            self.workers[w][1].send([items[k] for k in positions])
            pending[w].append(positions)

        for w, positions in enumerate(owned):
            chunk = positions or next(chunks, None)
            if chunk:
                send(w, chunk)
        out = [None] * len(items)
        failed = []
        index = {conn: w for w, (process, conn) in enumerate(self.workers)}
        while any(pending):
            for conn in multiprocessing.connection.wait([conn for conn, w in index.items() if pending[w]]):
                w = index[conn]
                status, value = conn.recv()
                positions = pending[w].pop()
                if status:
                    failed.append((positions[0], status, value))
                else:
                    for k, result in zip(positions, value):
                        out[k] = result
                    chunk = next(chunks, None)
                    if chunk:
                        send(w, chunk)
        if failed:
            _, status, value = min(failed)
            if status == 1:
                raise SystemExit(value)
            raise RuntimeError(value)
        return out
