"""Task completion regressions with a local gateway and isolated terminal."""

import os
from pathlib import Path
import sys
import tempfile

from test_engineering import Gateway
from test_search import APPROVE, results
from test_workflow import Fixture


def compaction(f):
    body = '{"a":"b","c":"d"}\n' * 1950
    for name in ('one', 'two'):
        (f.work / name).write_text(body)
    (f.work / 'extra').write_text('z' * 16000)
    for mode in ('--stream', '--no-stream'):
        for flags in ((), ('--no-auto-compact',)):
            t = f.chat(mode, '--no-session', '--context-window', '32000', *flags)
            try:
                start = len(f.server.requests)
                t.send('review @one @two')
                t.expect(APPROVE)
                out = t.command('y')
                if flags:
                    assert len(f.server.requests) == start + 1
                    out = t.command('/compact')
                assert b'Compacted' in out, out[-500:]
                assert len(f.server.requests) == start + 2
                req = f.server.requests[-1]
                assert 'tools' not in req and req['messages'][0]['role'] == 'system'
                assert req['messages'][1]['content'].count(body) == 2
                t.send('continue @extra')
                t.expect(APPROVE)
                assert b'Finished.' in t.command('y')
                assert len(f.server.requests) == start + 3
                assert f.server.requests[-1]['messages'][1]['content'].startswith('Summary.')
            finally:
                t.close()
        # A local preflight failure can reduce the number of complete turns,
        # but not partial messages or the number of provider attempts.
        t = f.chat(mode, '--no-session', '--no-tools', '--no-auto-compact', '--context-window', '1000')
        try:
            assert b'Finished.' in t.command('a' * 1250)
            assert b'Finished.' in t.command('b' * 2130)
            before = len(f.server.requests)
            out = t.command('/compact')
            assert b'shorter prefix locally (turns: 1)' in out and b'kept 1 recent turns' in out, out
            assert len(f.server.requests) == before + 1
            transcript = f.server.requests[-1]['messages'][1]['content']
            assert 'a' * 1250 in transcript and 'b' * 2130 not in transcript
            t.command('next')
            assert f.server.requests[-1]['messages'][2]['content'] == 'b' * 2130
            t.command('/clear')
            assert b'Finished.' in t.command('p' * 3350)
            before = len(f.server.requests)
            assert b'No request sent' in t.command('/compact')
            assert len(f.server.requests) == before
        finally:
            t.close()


def tool_quality(f):
    target = f.work / 'demo.cpp'
    source = 'first\nitem\nitem\nlast\nPRIVATE_LINE\n'
    a = ('grep', {'path': 'demo.cpp', 'pattern': 'item', 'offset': 1})
    b = ('grep', {'offset': 1, 'pattern': 'item', 'path': 'demo.cpp'})
    c = ('grep', dict(a[1], offset=2))
    f.server.cases['repeat'] = [[a], [b], [a]]
    f.server.cases['different'] = [[a], [b], [c]]
    f.server.cases['ordered'] = [[a, c], [c, b], [a, c]]
    def edit(*words):
        return ('edit', {'path': 'demo.cpp', 'edits': [{'oldText': word, 'newText': 'updated'} for word in words]})
    f.server.cases['errors'] = [[edit('last', 'absent'), edit('first', 'item'), edit('last', 'irst', 'first')]]
    f.server.cases['repair'] = [[edit('missing')], [('read', {'path': 'demo.cpp', 'limit': 1})], [edit('first')]]
    for mode in ('--stream', '--no-stream'):
        target.write_text(source)
        t = f.chat(mode, '--no-session', '--no-auto-compact')
        try:
            t.command('errors')
            missing, multiple, overlap = results(f.server, 3)
            assert 'Edit 2/2 failed: oldText not found' in missing
            assert 'Edit 2/2 failed: oldText has multiple matches' in multiple
            assert 'Edits 3 and 2 overlap' in overlap
            assert 'PRIVATE_LINE' not in str(f.server.requests[-1]) and target.read_text() == source
            t.send('repeat')
            t.expect(APPROVE)
            out = t.command('t')
            assert b'third identical' in out and out.count(b'[ok] grep') == 2
            for scenario, count in [('different', 3), ('ordered', 6)]:
                t.send(scenario)
                t.expect(APPROVE)
                out = t.command('t')
                assert b'Finished.' in out and out.count(b'[ok] grep') == count
            t.send('repair')
            assert b'Read and send' in t.expect(APPROVE)
            t.send('y')
            assert b'Update demo.cpp' in t.expect(APPROVE)
            assert b'Finished.' in t.command('y')
            assert target.read_text() == source.replace('first', 'updated')
            assert 'PRIVATE_LINE' not in str(f.server.requests[-1])
            assert t.command('/changes').count(b'updated demo.cpp') == 1
        finally:
            t.close()


def main():
    with tempfile.TemporaryDirectory() as tmp:
        os.environ['HOME'] = tmp
        f = Fixture(str(Path(sys.argv[1]).resolve()), Path(tmp), Gateway)
        try:
            compaction(f)
            tool_quality(f)
        finally:
            f.close()
    print('Task completion tests passed')


if __name__ == '__main__':
    main()
