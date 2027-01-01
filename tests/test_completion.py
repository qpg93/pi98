"""Task completion regressions with a local gateway and isolated terminal."""

import os
from pathlib import Path
import sys
import tempfile

from test_engineering import Gateway
from test_search import APPROVE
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


def main():
    with tempfile.TemporaryDirectory() as tmp:
        os.environ['HOME'] = tmp
        f = Fixture(str(Path(sys.argv[1]).resolve()), Path(tmp), Gateway)
        try:
            compaction(f)
        finally:
            f.close()
    print('Task completion tests passed')


if __name__ == '__main__':
    main()
