#!/usr/bin/env python3
import os
import signal
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
HEAVY = os.path.join(ROOT, 'tools', 'mac', 'heavy.sh')
TOOLS = {'sysctl': 'echo "total = 45056.00M  used = $(cat "$FAKE/swap")M  free = 1012.62M  (encrypted)"',
         'memory_pressure': 'echo "System-wide memory free percentage: $(cat "$FAKE/free")%"'}


class Mac:
    def __init__(self, work, name):
        self.dir = os.path.join(work, name)
        os.makedirs(os.path.join(self.dir, 'bin'))
        for tool, body in TOOLS.items():
            path = os.path.join(self.dir, 'bin', tool)
            with open(path, 'w') as f:
                f.write(f'#!/bin/sh\n{body}\n')
            os.chmod(path, 0o755)
        self.put('swap', '100.50')
        self.put('free', '60')
        self.put('log', '')
        self.tasks = []

    def path(self, name):
        return os.path.join(self.dir, name)

    def put(self, name, text=''):
        with open(self.path(name), 'w') as f:
            f.write(text)

    def env(self, lane):
        env = {key: value for key, value in os.environ.items() if not key.startswith('HEAVY_')}
        return dict(env, FAKE=self.dir, PATH=self.path('bin') + ':' + env['PATH'],
                    HEAVY_LOCK_DIR=self.path(lane + '.lock'), HEAVY_QUEUE_DIR=self.path(lane + '.queue'))

    def start(self, lane, name, seconds=2.0, label=None, command=None):
        body = command or f'echo "+ {name}" >> "$FAKE/log"; sleep {seconds}; echo "- {name}" >> "$FAKE/log"'
        task = subprocess.Popen(['bash', HEAVY, label or name, 'sh', '-c', body], env=self.env(lane),
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        self.tasks.append(task)
        return task

    def log(self):
        with open(self.path('log')) as f:
            return f.read().split('\n')[:-1]

    def until(self, line, seconds=30):
        end = time.monotonic() + seconds
        while line not in self.log():
            if time.monotonic() > end:
                raise AssertionError(f'no "{line}" in {seconds} s: {self.log()}')
            time.sleep(0.05)

    def finish(self, seconds=60):
        end = time.monotonic() + seconds
        for task in self.tasks:
            task.communicate(timeout=max(0.1, end - time.monotonic()))
        return [task.returncode for task in self.tasks]

    def together(self):
        running, most = 0, 0
        for line in self.log():
            running += 1 if line[0] == '+' else -1
            most = max(most, running)
        return most

    def clean(self):
        left = [name for name in os.listdir(self.dir) if name.endswith('.lock')]
        return left + [name for lane in os.listdir(self.dir) if lane.endswith('.queue') for name in os.listdir(self.path(lane))]


def refused(mac, name, value):
    mac.put(name, value)
    task = mac.start('heavy', 'a')
    err = task.communicate()[1]
    assert task.returncode == 75 and mac.log() == [] and len(err.splitlines()) == 1 and 'NOT STARTED "a"' in err, (task.returncode, err)


def swap_full(mac):
    refused(mac, 'swap', '8193.25')


def memory_low(mac):
    refused(mac, 'free', '24')


def memory_at_the_limits(mac):
    mac.put('swap', '8192.00')
    mac.put('free', '25')
    mac.start('heavy', 'a', 0)
    assert mac.finish() == [0] and mac.log() == ['+ a', '- a']


def memory_low_after_waiting(mac):
    mac.start('build', 'a')
    mac.until('+ a')
    mac.start('build', 'b')
    time.sleep(0.5)
    mac.put('swap', '9000.00')
    assert mac.finish() == [0, 75] and mac.log() == ['+ a', '- a']


def two_lanes(mac):
    mac.start('build', 'a', 3)
    mac.start('heavy', 'b', 3)
    assert mac.finish() == [0, 0] and mac.together() == 2, mac.log()


def one_at_a_time(mac):
    mac.put('one_at_a_time')
    for i in range(3):
        mac.start('build', f'build{i}', 0.5)
        mac.start('heavy', f'game{i}', 0.5)
    assert mac.finish() == [0] * 6 and mac.together() == 1 and len(mac.log()) == 12, mac.log()


def file_during_a_build(mac):
    mac.start('build', 'a', 4)
    mac.until('+ a')
    mac.put('one_at_a_time')
    mac.start('heavy', 'b', 0.5)
    assert mac.finish() == [0, 0] and mac.log() == ['+ a', '- a', '+ b', '- b'], mac.log()


def file_gone_while_waiting(mac):
    mac.put('one_at_a_time')
    mac.start('build', 'a', 9)
    mac.until('+ a')
    mac.start('heavy', 'b', 0.5)
    time.sleep(1)
    assert '+ b' not in mac.log()
    os.remove(mac.path('one_at_a_time'))
    assert mac.finish() == [0, 0] and mac.log() == ['+ a', '+ b', '- b', '- a'], mac.log()


def nested(mac):
    mac.put('one_at_a_time')
    inner = 'echo "+ in" >> "$FAKE/log"; echo "- in" >> "$FAKE/log"'
    for lane, other in (('heavy', 'build'), ('build', 'heavy')):
        mac.start(lane, 'out', command=f'HEAVY_LOCK_DIR="$FAKE/{other}.lock" HEAVY_QUEUE_DIR="$FAKE/{other}.queue" bash "{HEAVY}" in sh -c \'{inner}\'')
    assert mac.finish(30) == [0, 0] and mac.log() == ['+ in', '- in'] * 2, mac.log()


def held_games(mac):
    mac.put('one_at_a_time')
    mac.put('free', '10')
    mac.start('heavy', 'hold', 9, label='hold port no games')
    mac.until('+ hold')
    mac.put('free', '60')
    mac.start('heavy', 'game', 0.5)
    time.sleep(0.5)
    mac.start('build', 'build', 0.5)
    assert mac.finish() == [0, 0, 0] and mac.log() == ['+ hold', '+ build', '- build', '- hold', '+ game', '- game'], mac.log()


def killed(mac, number):
    mac.put('one_at_a_time')
    mac.start('build', 'a', 60)
    mac.until('+ a')
    waiting = mac.start('heavy', 'b', 0.5)
    time.sleep(1.5)
    mac.start('heavy', 'c', 0.5)
    waiting.send_signal(number)
    waiting.communicate()
    mac.tasks[0].send_signal(number)
    mac.finish()
    assert mac.log() == ['+ a', '+ c', '- c'], mac.log()


def killed_politely(mac):
    killed(mac, signal.SIGTERM)


def killed_hard(mac):
    killed(mac, signal.SIGKILL)


def light_lane(mac):
    mac.put('one_at_a_time')
    mac.start('build', 'a', 4)
    mac.until('+ a')
    mac.start('light', 'b', 0.5)
    assert mac.finish() == [0, 0] and mac.log() == ['+ a', '+ b', '- b', '- a'], mac.log()


if sys.platform != 'darwin':
    print('heavy_lock_test: left out: the queues are for the Mac')
    sys.exit(0)

CASES = (swap_full, memory_low, memory_at_the_limits, memory_low_after_waiting, two_lanes, one_at_a_time, file_during_a_build,
         file_gone_while_waiting, nested, held_games, killed_politely, killed_hard, light_lane)


def check(work, case):
    mac = Mac(work, case.__name__)
    try:
        case(mac)
        left = mac.clean()
        return f'left behind: {left}' if left else ''
    except (AssertionError, subprocess.TimeoutExpired) as error:
        return repr(error)
    finally:
        for task in mac.tasks:
            if task.poll() is None:
                task.kill()


with tempfile.TemporaryDirectory() as work, ThreadPoolExecutor(5) as pool:
    results = list(pool.map(lambda case: check(work, case), CASES))
for case, result in zip(CASES, results):
    print(f'  {"FAIL" if result else "ok  "}  {case.__name__}{": " + result if result else ""}')
print('heavy_lock_test:', 'FAILED' if any(results) else 'passed')
sys.exit(any(results))
