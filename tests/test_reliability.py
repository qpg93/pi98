"""Offline checks for request limits, disclosure boundaries and large projects."""

import os
from pathlib import Path
import subprocess
import sys
import tempfile

from test_engineering import Gateway
from test_search import APPROVE
from test_workflow import Fixture, approved


def budgets(f):
    for n in range(3):
        (f.work / ('u%d' % n)).write_bytes((b'a' * 127 + b'\n') * 400)
    (f.work / 'notes file').write_bytes(b'first\r\nreview\r\nlast')
    (f.work / 'literal#L1').write_text('literal name')
    for mode in ('--stream', '--no-stream'):
        for flags in ((), ('--max-tokens', '4096', '--no-auto-compact')):
            t = f.chat(mode, '--context-window', '32000', *flags)
            try:
                before = len(f.server.requests)
                t.send('compare @u0 @u1 @u2')
                preview = t.expect(APPROVE)
                assert preview.count(b'51200 bytes, ~') == 3
                out = t.command('y')
                assert b'contextWindow' in out and b'Request not sent' in out and b'#L1-L20' in out, out
                assert len(f.server.requests) == before and b'~0/32000' in t.command('/context')
                prompt = 'compare @u0#L1-L2 @u0#L1-L2 @"notes file"#L2-L3 @"literal#L1"'
                assert b'Finished.' in approved(t, prompt, b'256 bytes')
                req = f.server.requests[-1]
                assert len(req['messages']) == 1 and ('max_tokens' in req) == bool(flags)
                text = req['messages'][0]['content']
                assert text.count('a' * 127) == 2 and 'first' not in text
                assert 'review\r\nlast' in text and 'literal name' in text
                assert len(f.server.requests) == before + 1
            finally:
                t.close()
    t = f.chat('--no-session', '--context-window', '5000')
    try:
        before = len(f.server.requests)
        for suffix in ('#L0', '#L1-L401', '#L3-L2', '#L1-L', '#L-1', '#Lxx', '#L999999999999999999999'):
            t.command('check @u0' + suffix)
        assert b'Finished.' in approved(t, 'check @u0#L400', b'128 bytes')
        assert len(f.server.requests) == before + 1
    finally:
        t.close()
    # Skill and project data must count before curl is started, too.
    skill = f.agent / 'skills' / 'large'
    skill.mkdir(parents=True)
    (skill / 'SKILL.md').write_text('---\nname: large\ndescription: sample\n---\n' + 'q' * 20000)
    agents = f.work / 'AGENTS.md'
    agents.write_text('x' * 20000)
    before = len(f.server.requests)
    t = f.chat('--no-session', '--context-window', '4000')
    try:
        assert b'Request not sent' in approved(t, 'review', b'Include AGENTS.md')
        t.send('/skill:large check')
        t.expect(APPROVE)
        assert b'Request not sent' in t.command('n')
        assert len(f.server.requests) == before
    finally:
        t.close()
        agents.unlink()
    # An explicit small cap needs less headroom than the provider default.
    for cap, ok in [((), False), (('--max-tokens', '10'), True)]:
        proc = subprocess.run([f.binary, '--agent-dir', f.agent, '--context-window', '1000', *cap],
                              input=b'b' * 3700, capture_output=True, cwd=f.work)
        assert (proc.returncode == 0) == ok, proc.stderr
        assert (b'Request not sent' in proc.stderr) != ok
    assert len(f.server.requests) == before + 1


def main():
    with tempfile.TemporaryDirectory() as tmp:
        os.environ['HOME'] = tmp
        f = Fixture(str(Path(sys.argv[1]).resolve()), Path(tmp), Gateway)
        try:
            budgets(f)
        finally:
            f.close()
    print('Reliability tests passed')


if __name__ == '__main__':
    main()
