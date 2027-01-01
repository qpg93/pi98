"""Offline checks for request limits, disclosure boundaries and large projects."""

import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile

from test_engineering import Gateway
from test_search import APPROVE, results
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


def scopes(f):
    for directory in ('src', 'src-old', 'src/sub'):
        (f.work / directory).mkdir()
        (f.work / directory / 'data').write_text(directory + ' example\nsecond\n')
    (f.work / 'src/.hidden').write_text('hidden data')
    (f.work / 'src/link').symlink_to(f.work / 'src-old/data')
    os.link(f.work / 'u1', f.work / 'src/hard')
    f.tool('page', 'read', path='./src/data', offset=2)
    f.tool('outside', 'read', path='src-old/data')
    f.tool('hidden', 'read', path='src/.hidden')
    f.tool('search file', 'grep', path='src/data', pattern='example')
    f.tool('search dir', 'grep', path='src/', pattern='example')
    f.tool('list parent', 'ls', path='.')
    f.tool('list child', 'ls', path='src/sub')
    f.tool('linked', 'read', path='src/link')
    f.tool('make change', 'write', path='src/new', content='denied')
    f.tool('command', 'bash', command='touch not-approved')
    f.server.cases['one task'] = [[('read', {'path': 'src/data'})], [('read', {'path': 'src-old/data'})]]
    f.tool('recover', 'read', path='src/data')
    t = f.chat()
    try:
        t.send('page')
        preview = t.expect(APPROVE)
        assert b'[f]' in preview and b'[d]' in preview and b'under src/' in preview
        assert b'Finished.' in t.command('f')
        assert b'File: src/data' in t.command('/permissions')
        assert b'auto-read' in t.command('check @src/data#L1')
        assert b'auto-read' in t.command('search file') and 'example' in f.result()
        t.send('search dir')
        assert b'[f]' not in t.expect(APPROVE)
        t.command('n')
        assert 'Denied' in f.result()
        t.send('check @src/data @src-old/data')
        assert b'[d]' not in t.expect(APPROVE)
        assert b'prompt not sent' in t.command('d')
        t.send('search dir')
        t.expect(APPROVE)
        t.command('d')
        assert b'Subtree: src/' in t.command('/permissions')
        assert b'auto-read' in t.command('list child') and b'auto-read' in t.command('check @src/sub/data')
        assert 'src-old example' not in str(f.server.requests)
        for name in ('outside', 'hidden', 'list parent', 'make change', 'command'):
            t.send(name)
            prompt = t.expect(APPROVE)
            if name in ('hidden', 'make change', 'command'):
                assert b'[a]' not in prompt and b'[t]' not in prompt
            if name == 'list parent':
                assert b'[d]' not in prompt
            t.command('n')
            assert 'Denied' in f.result()
        assert not (f.work / 'src/new').exists() and not (f.work / 'not-approved').exists()
        assert b'symlinks' in t.command('linked')
        assert b'Forked' in t.command('/fork Branch')
        assert b'searches: ask' in t.command('/permissions')
        assert b'No recent' in t.command('/log')
        for bad in ('../escape', '/tmp', 'src/../src', 'src/.hidden', 'src/link', 'src/hard', 'src/data/', '.'):
            assert b'pi98:' in t.command('/permissions allow-read ' + bad)
        assert b'searches: ask' in t.command('/permissions')
        before = len(f.server.requests)
        assert b'Subtree: src/' in approved(t, '/permissions allow-read ./src/', b'under src/')
        assert len(f.server.requests) == before and b'auto-read' in t.command('page')
        t.command('/model offline')
        assert b'searches: ask' in t.command('/permissions')
        assert b'File: src/data' in approved(t, '/permissions allow-read src/data', b'file src/data')
        # A file replaced by a directory must not turn a file grant into a recursive search.
        data = f.work / 'src/data'
        data.rename(f.work / 'src/old')
        data.mkdir()
        t.send('search file')
        t.expect(APPROVE)
        t.command('n')
        assert 'Denied' in f.result()
        data.rmdir()
        (f.work / 'src/old').rename(data)
        t.command('/permissions reset')
        t.send('one task')
        t.expect(APPROVE)
        assert b'auto-read' in t.command('t') and 'src-old example' in f.server.requests[-1]['messages'][-1]['content']
        assert b'searches: ask' in t.command('/permissions')
        t.send('outside')
        t.expect(APPROVE)
        t.command('n')
        f.server.cut = True
        t.send('recover')
        t.expect(APPROVE)
        assert b'Task paused' in t.command('t')
        assert b'searches: task' in t.command('/permissions')
        assert b'searches: ask' in t.command('/permissions reset')
        assert b'Finished.' in t.command('/continue')
        t.command('/new')
        t.send('inspect @src/data')
        t.expect(APPROVE)
        t.command('f')
        assert b'auto-read' in t.command('page')
        assert b'searches: ask' in t.command('/permissions read-only')
    finally:
        t.close()
    t = f.chat('--continue')
    try:
        assert b'searches: ask' in t.command('/permissions')
    finally:
        t.close()


def indexes(f):
    trace = f.work / 'trace'
    lines = [('line %d: ' % i) + 'v' * (i % 17) + '\r\n' for i in range(1, 20101)]
    trace.write_bytes(''.join(lines).encode())
    offsets = (18000, 18002, 17000, 1, 20099)
    f.server.cases['deep'] = [[('read', {'path': 'trace', 'offset': i, 'limit': 2}) for i in offsets]]
    t = f.chat('--no-session')
    try:
        t.send('deep')
        t.expect(APPROVE)
        assert b'Finished.' in t.command('t')
        for offset, page in zip(offsets, results(f.server, len(offsets))):
            assert page.startswith(''.join(lines[offset - 1:offset + 1]) + '\n\n[Showing lines')
        f.server.cases['replace'] = [[('read', {'path': 'trace', 'offset': 18000, 'limit': 2}),
                                      ('ls', {}), ('read', {'path': 'trace', 'offset': 18002, 'limit': 1})]]
        t.send('replace')
        t.expect(APPROVE)
        t.send('f')
        t.expect(APPROVE)
        # A new inode with the same length and mtime must not inherit offsets.
        info = trace.stat()
        other = f.work / 'new-trace'
        other.write_bytes((b'\n' * 18001 + b'replaced\n').ljust(info.st_size, b'x'))
        os.utime(other, ns=(info.st_atime_ns, info.st_mtime_ns))
        other.replace(trace)
        assert b'auto-read' in t.command('y')
        assert results(f.server, 3)[-1].startswith('replaced\n')
        # A populated metadata cache must not bypass a new disclosure choice.
        t.command('/permissions reset')
        call = ('read', {'path': 'trace', 'offset': 18002, 'limit': 1})
        f.server.cases['ask again'] = [[call, call]]
        t.send('ask again')
        t.expect(APPROVE)
        t.send('y')
        t.expect(APPROVE)
        t.command('n')
        first_read, denied = results(f.server, 2)
        assert first_read.startswith('replaced\n') and denied.startswith('Denied')
        tree = f.work / 'tree'
        tree.mkdir()
        first = tree / 'a'
        first.write_text('item one\n')
        (tree / 'b').write_text('item two\nitem three\nITEM four\n')
        page = {'path': 'tree', 'pattern': 'item', 'limit': 1}
        f.server.cases['pages'] = [[('grep', dict(page, offset=i)) for i in (1, 2, 3)] + [
            ('grep', dict(page, offset=4, ignoreCase=True)),
            ('grep', dict(page, offset=2, regex=True, pattern='^item t'))]]
        t.send('pages')
        t.expect(APPROVE)
        t.command('t')
        for row, expected in zip(results(f.server, 5), ['one', 'two', 'three', 'four', 'three']):
            assert expected in row, row
        f.server.cases['changed'] = [[('grep', page), ('grep', dict(page, offset=2))]]
        t.send('changed')
        t.expect(APPROVE)
        t.send('y')
        t.expect(APPROVE)
        first.write_text('item one\nitem added\n')
        t.command('y')
        assert 'item added' in results(f.server, 2)[1]
    finally:
        t.close()


def uncached(f):
    call = ('read', {'path': 'src/data'})
    f.server.cases['uncached'] = [[call, call, ('grep', {'path': 'tree', 'pattern': 'item', 'offset': 2})]]
    t = f.chat('--no-read-cache', '--no-session')
    try:
        assert b'Task read cache: off' in t.command('/tools')
        t.send('uncached')
        t.expect(APPROVE)
        assert b'Finished.' in t.command('t')
        first, second, page = results(f.server, 3)
        assert first == second == (f.work / 'src/data').read_text()
        assert page.startswith('tree/a:2:item added')
    finally:
        t.close()


def scans(f):
    directory = f.work / 'scan'
    directory.mkdir()
    for n in range(16):
        (directory / ('%02d' % n)).write_bytes(b'z\n' * (512 * 1024))
    (directory / 'last').write_text('overflow\noverflow\n')
    f.server.cases['budget'] = [[('grep', {'path': 'scan', 'pattern': 'overflow', 'offset': i}) for i in (1, 2)]]
    f.server.cases['stop search'] = [[('grep', {'path': 'scan', 'regex': True, 'pattern': '^never$'}),
                                      ('write', {'path': 'not-run', 'content': 'not run'})]]
    t = f.chat('--no-session', '--no-auto-compact', '--context-window', '8000')
    try:
        t.send('budget')
        t.expect(APPROVE)
        t.command('t')
        assert all('truncated' in v and 'overflow' not in v for v in results(f.server, 2))
        before = len(f.server.requests)
        t.send('stop search')
        t.expect(APPROVE)
        t.send('t')
        t.expect(b'[running] grep')
        os.kill(t.child.pid, signal.SIGINT)
        assert b'Search interrupted' in t.expect(t.prompt)
        assert not (f.work / 'not-run').exists() and len(f.server.requests) == before + 1
        assert b'searches: ask' in t.command('/permissions')
        f.server.cases['shrink'] = [[('grep', {'path': 'u0', 'pattern': 'aaa', 'limit': 300})] * 4]
        t.send('shrink')
        t.expect(APPROVE)
        out = t.command('t')
        assert b'shortened tool results' in out and b'Finished.' in out, out[-500:]
        assert all('Context limit' in row for row in results(f.server, 4))
    finally:
        t.close()


def main():
    with tempfile.TemporaryDirectory() as tmp:
        os.environ['HOME'] = tmp
        f = Fixture(str(Path(sys.argv[1]).resolve()), Path(tmp), Gateway)
        try:
            budgets(f)
            scopes(f)
            indexes(f)
            uncached(f)
            scans(f)
        finally:
            f.close()
    print('Reliability tests passed')


if __name__ == '__main__':
    main()
