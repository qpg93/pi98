"""Optional Linux offline benchmark: alternate binaries on the same synthetic project."""

import hashlib
import json
import os
from pathlib import Path
from statistics import median
import sys
import tempfile
import time

from test_engineering import Gateway
from test_search import APPROVE, results
from test_terminal import Chat
from test_workflow import Fixture


def prepare(f):
    with (f.work / 'trace').open('wb') as trace:
        for i in range(32):
            trace.write(('%015d\n' % i).encode() * 65536)
        trace.seek((1900000 - 1) * 16)
        for line in range(1900000, 1900080):
            trace.write(('%015d\n' % line).encode())
    tree = f.work / 'tree'
    tree.mkdir()
    for n in range(16):
        path = tree / ('item%02d.cpp' % n)
        path.write_bytes(b'target\n' + b'0123456789abcde\n' * 65535)
    names = f.work / 'names'
    names.mkdir()
    for n in range(5000):
        (names / ('module%05d.cpp' % n)).touch()
    (names / 'TimingReportParser.cpp').write_text('unique')
    f.server.cases['deep'] = [[('read', {'path': 'trace', 'offset': 1900000 + 5 * n, 'limit': 5})
                               for n in range(16)]]
    f.server.cases['pages'] = [[('grep', {'path': 'tree', 'pattern': 'target', 'offset': n + 1, 'limit': 1})
                                for n in range(16)]]


def counter(pid, name, key):
    rows = Path('/proc/%d/%s' % (pid, name)).read_text().splitlines()
    return next(int(row.split()[1]) for row in rows if row.startswith(key + ':'))


def measure(f, case):
    flags = ('--no-session', '--no-stream', '--no-banner')
    if case == 'completion':
        t = Chat(f.binary, f.work, flags=('--agent-dir', f.agent) + flags)
        t.ready()
    else:
        t = f.chat(*flags)
    try:
        pid = t.child.pid
        before = counter(pid, 'io', 'rchar')
        start = time.monotonic()
        if case == 'completion':
            for _ in range(12):
                t.write(b'@names/tmrppsr\t\r')
                assert b'TimingReportParser.cpp' in t.expect(APPROVE)
                t.write(b'n\r')
                t.ready()
            text = 'TimingReportParser.cpp'
        else:
            t.send(case)
            t.expect(APPROVE)
            assert b'Finished.' in t.command('a')
            output = results(f.server, 16)
            for n, row in enumerate(output):
                if case == 'deep':
                    start_line = 1900000 + 5 * n
                    assert row.startswith(''.join('%015d\n' % line for line in range(start_line, start_line + 5)))
                else:
                    assert row.startswith('tree/item%02d.cpp:1:target\n' % n)
            text = json.dumps(output)
        elapsed = time.monotonic() - start
        read = counter(pid, 'io', 'rchar') - before
        peak = counter(pid, 'status', 'VmHWM')
        return elapsed, read, peak, hashlib.sha256(text.encode()).hexdigest()
    finally:
        t.close()
        f.server.requests.clear()


def main():
    paths = [str(Path(arg).resolve()) for arg in sys.argv[1:] or ['build/pi98']]
    with tempfile.TemporaryDirectory(prefix='pi98-workspace-') as temp:
        os.environ['HOME'] = temp
        f = Fixture(paths[0], Path(temp), Gateway)
        try:
            prepare(f)
            for case in ('deep', 'pages', 'completion'):
                runs = {path: [] for path in paths}
                for i in range(5):
                    for path in paths[::1 if i % 2 == 0 else -1]:
                        f.binary = path
                        runs[path].append(measure(f, case))
                assert len({r[3] for path in paths for r in runs[path]}) == 1, 'Different results'
                for path in paths:
                    seconds, read, peak, _ = zip(*runs[path])
                    print('%s %s: %.3f s, rchar %d bytes, peak RSS %d KiB' %
                          (case, path, median(seconds), median(read), median(peak)), flush=True)
        finally:
            f.close()


if __name__ == '__main__':
    main()
