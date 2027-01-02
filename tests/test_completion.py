"""Task completion regressions with a local gateway and isolated terminal."""

import os
import signal
from pathlib import Path
import subprocess
import sys
import tempfile

from test_engineering import Gateway, wait_build
from test_search import APPROVE, results
from test_workflow import Fixture, approved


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


def limits(f):
    for opt in ('--max-requests', '--task-token-budget'):
        for invalid in ('0', '-1', '1.5', '2147483648', 'x'):
            assert subprocess.run([f.binary, opt, invalid], capture_output=True).returncode == 2
    for mode in ('--stream', '--no-stream'):
        before = len(f.server.requests)
        proc = subprocess.run([f.binary, '--agent-dir', f.agent, mode, '--task-token-budget', '2'],
                              input=b'too large', capture_output=True, cwd=f.work)
        assert proc.returncode == 1 and b'Task token budget' in proc.stderr and len(f.server.requests) == before
        proc = subprocess.run([f.binary, '--agent-dir', f.agent, mode, '--task-token-budget', '100', '--max-tokens', '200'],
                              input=b'small', capture_output=True, cwd=f.work)
        assert proc.returncode == 0 and 0 < f.server.requests[-1]['max_tokens'] < 100
        before = len(f.server.requests)
        t = f.chat(mode, '--no-session', '--no-tools', '--task-token-budget', '100')
        try:
            assert b'Task paused' in t.command('p' * 480)
            assert len(f.server.requests) == before
            t.send('/continue')
            assert b'Add 100 tokens' in t.expect(APPROVE)
            assert b'Finished.' in t.command('y')
            usage = t.command('/usage')
            assert b'Task tokens: ~' in usage and b'/200' in usage and b'attempts: 1/' in usage
            # The extra allowance expires, not the history sent with a new prompt.
            assert b'Task paused' in t.command('short')
            assert b'Task tokens: 0/100' in t.command('/usage')
            t.command('/clear')
            assert b'Finished.' in t.command('short')
            assert b'/100 ' in t.command('/usage')
        finally:
            t.close()
        target = f.work / ('once' + mode)
        write = ('write', {'path': target.name, 'content': 'saved'})
        f.server.cases['budget'] = [[write]]
        t = f.chat(mode, '--no-session', '--max-requests', '1', '--context-window', '32000')
        try:
            t.send('budget')
            t.expect(APPROVE)
            before = len(f.server.requests)
            out = t.command('y')
            assert b'Task paused' in out and target.read_text() == 'saved'
            assert b'Task attempts: 1/1 (summaries: 0), tool calls: 1' in t.command('/usage')
            t.send('/continue')
            assert b'Add 1 request' in t.expect(APPROVE)
            assert b'still paused' in t.command('n') and len(f.server.requests) == before
            t.send('/continue')
            t.expect(APPROVE)
            assert b'Finished.' in t.command('y') and f.result().startswith('File saved:')
            assert b'Task attempts: 2/2' in t.command('/usage')
            assert t.command('/changes').count(b'created once') == 1
            t.command('/new')
            t.send('review @one @two')
            t.expect(APPROVE)
            before = len(f.server.requests)
            out = t.command('y')
            assert b'answer kept' in out and b'request limit reached' in out and len(f.server.requests) == before + 1
            assert b'Compacted' in t.command('/compact')
            assert b'Task attempts: 1/1 (summaries: 1)' in t.command('/usage')
        finally:
            t.close()
        t = f.chat(mode, '--no-session', '--task-token-budget', '2200')
        try:
            f.tool('spend', 'read', path=target.name)
            t.send('spend')
            t.expect(APPROVE)
            before = len(f.server.requests)
            assert b'Task token budget' in t.command('y')
            assert len(f.server.requests) == before
            t.send('/continue')
            assert b'Add 2200 tokens' in t.expect(APPROVE)
            assert b'Finished.' in t.command('y') and f.result() == 'saved'
            assert b'/4400 ' in t.command('/usage')
        finally:
            t.close()
        target.unlink()
        f.server.cases['capped tool'] = [[write], [('write', {'path': 'never', 'content': 'blocked'})]]
        t = f.chat(mode, '--no-session', '--max-tool-calls', '1')
        try:
            t.send('capped tool')
            t.expect(APPROVE)
            assert b'text-only answer' in t.command('y') and target.read_text() == 'saved'
            assert b'Finished.' in t.command('/continue')
            assert 'tools' not in f.server.requests[-1] and f.result().startswith('File saved:')
            assert not (f.work / 'never').exists() and t.command('/changes').count(b'created once') == 1
        finally:
            t.close()


def reversals(f):
    target = f.work / 'note @one'
    target.write_text('local-only-before')
    f.tool('update', 'write', path=target.name, content='after')
    f.tool('new', 'write', path='remove', content='temporary')
    t = f.chat('--no-session')
    try:
        assert b'No retained' in t.command('/changes send')
        t.command('/checkpoint')
        for prompt in ('update', 'new', '/undo', '/restore'):
            t.send(prompt)
            t.expect(APPROVE)
            t.command('y')
        assert target.read_text() == 'local-only-before' and not (f.work / 'remove').exists()
        before = len(f.server.requests)
        for choice in ('n', 'y'):
            t.send('/changes send')
            notice = t.expect(APPROVE)
            assert b'undid note @one' in notice and b'undid remove' in notice and b'local-only-before' not in notice
            assert len(f.server.requests) == before
            t.command(choice)
        req = f.server.requests[-1]
        assert len(f.server.requests) == before + 1 and 'tools' not in req
        sent = req['messages'][-1]['content']
        assert 'restored previous version' in sent and 'removed created file' in sent
        assert 'local-only-before' not in sent and 'Workspace file' not in sent
        t.command('/new')
        assert b'No retained' in t.command('/changes send')
    finally:
        t.close()


def file_ranges(f):
    trace = f.work / 'sim output.log'
    trace.write_bytes(b'not-selected\n' * 150000 + b'selected-a\r\nselected-b\nend-of-file')
    (f.work / 'alias').symlink_to(trace)
    (f.work / 'oversize').write_bytes(b'x' * 65536 + b'\ntail\n')
    (f.work / 'invalid').write_bytes(b'x\n' * 40000 + b'\xff\n')
    (f.work / 'linked').write_bytes(b'y\n' * 40000)
    os.link(f.work / 'linked', f.work / 'other-link')
    t = f.chat('--read-only', '--no-session')
    try:
        before = len(f.server.requests)
        for ref in ('"sim output.log"', '"sim output.log"#L150004', 'alias#L1', 'linked#L1',
                    'oversize#L1', 'invalid#L40001', '../outside#L1'):
            assert b'pi98:' in t.command('bad @' + ref)
        prompt = 'check @"sim output.log"#L150001-L150002'
        t.send(prompt)
        assert b'23 bytes' in t.expect(APPROVE)
        assert b'prompt not sent' in t.command('n') and len(f.server.requests) == before
        t.send(prompt)
        t.expect(APPROVE)
        assert b'Finished.' in t.command('f')
        text = f.server.requests[-1]['messages'][-1]['content']
        assert 'selected-a\r\nselected-b\n' in text and 'not-selected' not in text and 'end-of-file' not in text
        assert b'auto-read' in t.command('last @"sim output.log"#L150003')
        assert 'end-of-file' in f.server.requests[-1]['messages'][-1]['content']
        assert b'Finished.' in approved(t, 'tail @oversize#L2', b'5 bytes')
    finally:
        t.close()


def nearby(f):
    (f.work / 'trace.txt').write_text('private before\nfirst\nHit A\ncenter\nHit B\nlast\nprivate after')
    (f.work / 'wide').write_text('\u4e2d' * 20001 + 'needle' + '\u4e2d' * 1000 + '\n' + 'needle second')
    page = {'pattern': 'Hit', 'path': 'trace.txt', 'context': 1, 'limit': 1}
    f.server.cases['context'] = [[('grep', page), ('grep', dict(page, offset=2)),
                                  ('grep', dict(page, regex=True, pattern='Hit B'))]]
    f.tool('wide', 'grep', path='wide', pattern='needle', context=1)
    f.tool('too much', 'grep', **dict(page, context=11))
    f.tool('wrong tool', 'ls', context=1)
    t = f.chat('--no-session')
    try:
        t.send('context')
        assert b'1 surrounding line on each side' in t.expect(APPROVE)
        assert b'Finished.' in t.command('t')
        first, second, regex = results(f.server, 3)
        assert '2- first\ntrace.txt:3:Hit A\n  4- center' in first and 'next offset: 2' in first
        assert '4- center\ntrace.txt:5:Hit B\n  6- last' in second and regex == second
        assert 'private' not in first + second
        approved(t, 'wide', b'surrounding line')
        wide = f.result()
        assert '[long line truncated]' in wide and 'needle' in wide.splitlines()[0]
        assert '[long context line omitted]' in wide and 'wide:2:needle second' in wide and len(wide.encode()) < 2048
        for prompt in ('too much', 'wrong tool'):
            assert b'Finished.' in t.command(prompt) and f.result().startswith('Error:')
    finally:
        t.close()


def large_search(f):
    root = f.work / 'reports'
    root.mkdir()
    trace = root / 'trace'
    # The first literal, and a scalar in the next long line, cross 64 KiB blocks.
    data = b'A' * 65533 + b'Marker\nprior\nMARKER short\r\nnext\n'
    data += b'p' * (131071 - len(data)) + '\u754c'.encode() + b'p' * 1200000 + b'Marker\nend'
    trace.write_bytes(data)
    (root / 'binary').write_bytes(data + b'\0')
    (root / 'linked').symlink_to(trace)
    path = 'reports/trace'
    args = {'path': path, 'pattern': 'marker', 'ignoreCase': True, 'context': 1, 'limit': 1}
    f.server.cases['find events'] = [[('grep', dict(args, offset=i)) for i in (1, 2, 3)]]
    f.server.cases['invalid scans'] = [[('grep', dict(args, **extra)) for extra in (
        {'path': 'reports/binary'}, {'path': 'reports/linked'}, {'scanMiB': 0}, {'scanMiB': 4097},
        {'scanMiB': 1}, {'scanMiB': 5, 'path': 'reports'}, {'scanMiB': 5, 'regex': True})]]
    big = root / 'big.log'
    with big.open('wb') as out:
        for _ in range(17):
            out.write((b'p' * 127 + b'\n') * 8192)
        out.write(b'DEEP marker\n')
    large = {'path': 'reports/big.log', 'pattern': 'DEEP', 'scanMiB': 18}
    f.tool('scan deep', 'grep', **large)
    f.tool('default cap', 'grep', path='reports/big.log', pattern='DEEP')
    f.server.cases['cancel deep'] = [[('grep', large), ('write', {'path': 'never-deep', 'content': 'no'})]]
    for mode in ('--stream', '--no-stream'):
        t = f.chat(mode, '--no-session', '--no-auto-compact')
        try:
            t.send('find events')
            assert b'Scan up to 16 MiB' in t.expect(APPROVE)
            assert b'Finished.' in t.command('a')
            a, b, c = results(f.server, 3)
            assert 'trace:1:[long line truncated]' in a and 'Marker' in a and '  2- prior' in a and 'next offset: 2' in a
            assert '  2- prior\nreports/trace:3:MARKER short\r\n  4- next' in b and 'next offset: 3' in b
            assert 'trace:5:[long line truncated]' in c and 'Marker' in c and '  6- end' in c and 'next offset' not in c
            t.command('invalid scans')
            assert all(row.startswith('Error:') and 'Marker' not in row for row in results(f.server, 7))
            t.command('default cap')
            assert 'exceeds 16 MiB' in f.result()
            t.send('scan deep')
            assert b'18 MiB' in t.expect(APPROVE)
            t.command('n')
            assert f.result().startswith('Denied')
            approved(t, 'scan deep', b'separate approval')
            assert f.result().startswith('reports/big.log:139265:DEEP marker')
            before = len(f.server.requests)
            t.send('cancel deep')
            t.expect(APPROVE)
            t.send('y')
            t.expect(b'[running] grep')
            os.kill(t.child.pid, signal.SIGINT)
            assert b'Search interrupted' in t.expect(t.prompt)
            assert len(f.server.requests) == before + 1 and not (f.work / 'never-deep').exists()
        finally:
            t.close()


def long_logs(f):
    command = (r"printf 'start\n%0200000d\n' 1; printf 'part.cpp:42:3: error: middle-only\033[2J\n' ; "
               r"printf '%0200000d\nnear\nlast\n' 2; exit 2")
    f.tool('foreground', 'bash', command=command)
    t = f.chat('--no-session', '--no-live-output')
    try:
        before = len(f.server.requests)
        approved(t, '/build start ' + command, b'50 diagnostic previews')
        assert b'local log truncated' in wait_build(t)
        assert b'#1:3 | part.cpp:42:3: error: middle-only\\x1b[2J' in t.command('/errors')
        assert b'No matching' in t.command('/log find middle-only')
        tail = t.command('/log tail 2')
        assert b'#1:5 | near' in tail and b'#1:6 | last' in tail and b'start' not in tail
        assert b'#1:5 | near' in t.command('/log around 6 1')
        assert b'#1:6 | last' in t.command('/log find last')
        assert b'Middle omitted' in t.command('/log around 3 1')
        for args in ('tail', 'tail 0', 'tail 101', 'around', 'around 1 21', 'around 1', 'around 2 -1'):
            assert b'Usage:' in t.command('/log ' + args)
        assert b'out of range' in t.command('/log around 7 1')
        assert len(f.server.requests) == before
        assert b'Finished.' in approved(t, 'foreground', b'50 diagnostic previews')
        assert 'middle-only' not in f.result() and b'#2:3 | part.cpp' in t.command('/errors')
        assert b'#1:6 | last' in t.command('/log #1 tail 1')
        before = len(f.server.requests)
        noisy = r"for i in {1..65}; do echo a.cpp:3: warning: noise-$i; done; printf 'UVM_ERROR synthetic'"
        approved(t, '/build start ' + noisy, b'printf')
        wait_build(t)
        out = t.command('/errors')
        assert b'#3:66 | UVM_ERROR' in out and out.count(b'warning:') == 49 and b'More diagnostics' in out
        assert b'#3:65 | a.cpp:3:' in t.command('/log #3 around 66 1')
        approved(t, "/build start printf '%0400000dend' 0", b'printf')
        wait_build(t)
        tail = t.command('/log tail 1')
        assert tail.count(b'#4:1 |') == 1 and b'end' in tail
        assert b'No recent' in t.command('/log clear') and b'No recent' in t.command('/errors')
        assert len(f.server.requests) == before
    finally:
        t.close()


def main():
    with tempfile.TemporaryDirectory() as tmp:
        os.environ['HOME'] = tmp
        f = Fixture(str(Path(sys.argv[1]).resolve()), Path(tmp), Gateway)
        try:
            compaction(f)
            tool_quality(f)
            limits(f)
            reversals(f)
            file_ranges(f)
            nearby(f)
            large_search(f)
            long_logs(f)
        finally:
            f.close()
    print('Task completion tests passed')


if __name__ == '__main__':
    main()
