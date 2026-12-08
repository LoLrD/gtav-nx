import multiprocessing
import os

_job = None


def jobs():
    return max(1, int(os.environ.get('POST_CODEGEN_JOBS') or os.cpu_count() or 1))


def _call(item):
    func, args = _job
    try:
        return False, func(item, *args)
    except SystemExit as e:
        return True, e.code


def pool_map(func, items, *args):
    global _job
    items = list(items)
    workers = min(jobs(), len(items))
    if workers <= 1:
        return [func(item, *args) for item in items]
    _job = (func, args)
    try:
        with multiprocessing.get_context('fork').Pool(workers) as pool:
            out = pool.map(_call, items, chunksize=1)
    finally:
        _job = None
    results = []
    for exited, value in out:
        if exited:
            raise SystemExit(value)
        results.append(value)
    return results
