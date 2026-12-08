import multiprocessing
import os
import traceback

_job = None


def jobs():
    if multiprocessing.current_process().daemon:
        return 1
    return max(1, int(os.environ.get('POST_CODEGEN_JOBS') or os.cpu_count() or 1))


def spans(count, parts=None):
    parts = max(1, min(count, parts or jobs() * 4))
    edges = [count * k // parts for k in range(parts + 1)]
    return [(edges[k], edges[k + 1]) for k in range(parts)]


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
        with multiprocessing.get_context('fork').Pool(workers) as pool:
            out = pool.map(_call, items, max(1, len(items) // (workers * 32)))
    finally:
        _job = None
    return _results(out)


def _serve(conn, func):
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
    def __init__(self, func, shard):
        self.func, self.shard = func, shard
        self.workers = []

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
        groups = [[] for _ in self.workers]
        where = []
        for item in items:
            k = self.shard(item) % len(self.workers)
            where.append((k, len(groups[k])))
            groups[k].append(item)
        for (process, conn), group in zip(self.workers, groups):
            if group:
                conn.send(group)
        done = {}
        for k, ((process, conn), group) in enumerate(zip(self.workers, groups)):
            if group:
                done[k] = conn.recv()
        for k in sorted(done):
            status, value = done[k]
            if status == 1:
                raise SystemExit(value)
            if status == 2:
                raise RuntimeError(value)
        return [done[k][1][i] for k, i in where]
