"""Optional offline task benchmark. Approve only fixed calls in a disposable workspace."""

import json
import os
from pathlib import Path
import re
from statistics import median
import sys
import tempfile
import time

from bench_workspace import counter
from test_engineering import Gateway
from test_search import APPROVE, results
from test_workflow import Fixture


def run(f):
    header = f.work / 'demo.hpp'
    source = f.work / 'demo.cpp'
    header.write_text('const int width = 2;\n')
    source.write_text('#include "demo.hpp"\nint total = width;\n')
    command = 'g++ -std=c++98 -pedantic-errors -fsyntax-only demo.cpp'
    check = ('bash', {'command': command})
    f.server.cases['task'] = [
        [('grep', {'pattern': 'width'})],
        [('read', {'path': source.name}), ('read', {'path': header.name})],
        [('edit', {'path': header.name, 'oldText': 'width = 2', 'newText': 'width = 4'}),
         ('edit', {'path': source.name, 'oldText': 'width;', 'newText': 'missing;'})],
        [check],
        [('edit', {'path': source.name, 'oldText': 'missing;', 'newText': 'width * 2;'})],
        [check],
    ]
    f.server.requests.clear()
    t = f.chat('--no-session', '--no-stream', '--no-live-output', '--no-auto-compact')
    try:
        start = time.monotonic()
        t.send('task')
        assert b'grep .' in t.expect(APPROVE)
        t.send('t')
        for item in ('Update demo.hpp', 'Update demo.cpp', command, 'Update demo.cpp', command):
            preview = t.expect(APPROVE)
            assert item.encode() in preview, preview[-400:]
            t.send('y')
        assert b'Finished.' in t.expect(t.prompt)
        elapsed = time.monotonic() - start
        rows = results(f.server, 8)
        assert len(f.server.requests) == 7 and rows[5].startswith('Exit status: 1')
        assert 'missing' in rows[5] and rows[-1].startswith('Exit status: 0')
        assert header.read_text() == 'const int width = 4;\n'
        assert source.read_text() == '#include "demo.hpp"\nint total = width * 2;\n'
        assert t.command('/changes').count(b'updated ') == 3
        peak = counter(t.child.pid, 'status', 'VmHWM')
        usage = t.command('/usage')
        units = re.search(br'Task tokens: ~(\d+)/', usage)
        if units:
            assert b'Task attempts: 7/' in usage and b'tool calls: 8' in usage
        size = sum(len(json.dumps(r, separators=(',', ':')).encode()) for r in f.server.requests)
        return elapsed, peak, size, int(units.group(1)) if units else 0
    finally:
        t.close()


def main():
    binaries = [str(Path(path).resolve()) for path in sys.argv[1:] or ['build/pi98']]
    with tempfile.TemporaryDirectory(prefix='pi98-task-bench-') as tmp:
        os.environ['HOME'] = tmp
        f = Fixture(binaries[0], Path(tmp), Gateway)
        try:
            runs = {p: [] for p in binaries}
            for i in range(5):
                for binary in binaries[::1 if i % 2 == 0 else -1]:
                    f.binary = binary
                    runs[binary].append(run(f))
            for path, rows in runs.items():
                elapsed, peak, size, units = map(median, zip(*rows))
                print('%s: 7 requests, 8 calls, 3 saves, %.3f s, peak RSS %d KiB, normalized JSON %d bytes, task tokens %s' %
                      (path, elapsed, peak, size, '~%d' % units if units else 'unavailable'))
        finally:
            f.close()


if __name__ == '__main__':
    main()
