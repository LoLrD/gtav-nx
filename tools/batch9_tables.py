import fcntl
import os
import pickle
import sys
import traceback

shared = None
told = None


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


def once(name, make, still=False):
    return here(name, lambda: _once(name, make, still))


def here(name, make):
    return told(name, make) if told else make()


def _once(name, make, still):
    if not shared:
        return apart(make)
    path = f'{os.path.dirname(shared)}/{name}' if still else f'{shared}.{name}'
    with open(path, 'a+b') as f:
        fcntl.flock(f, fcntl.LOCK_EX)
        if f.seek(0, os.SEEK_END):
            f.seek(0)
            return pickle.load(f)
        got = apart(make)
        pickle.dump(got, f, pickle.HIGHEST_PROTOCOL)
        f.flush()
        return got
