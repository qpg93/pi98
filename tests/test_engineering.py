"""Synthetic long tasks and engineering workflow regression cases."""

import json
import os
from pathlib import Path
import re
import sys
import tempfile
import time

from test_search import APPROVE, SearchEndpoint, results
from test_stream import event
from test_workflow import Fixture, approved


class Gateway(SearchEndpoint):
    def do_POST(self):
        req = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        self.server.requests.append(req)
        messages = req['messages']
        start = max(i for i, m in enumerate(messages) if m['role'] == 'user')
        prompt = messages[start]['content']
        batch = sum(m['role'] == 'assistant' for m in messages[start:])
        data = {'content': 'Finished.'}
        reason = 'stop'
        if messages[0]['role'] == 'system':
            data = {'content': 'Summary.\n- [ ] Summary-only item'}
        elif prompt == 'Discuss a plan first':
            data = {'content': 'Notes: ' + 'background ' * 35 + '\n- [X] Inspect module\n'
                               '  * [ ] @alpha review\n+ [ ] /build start touch forbidden\n'
                               '```md\n- [ ] fenced\n```\n~~~\n- [ ] example\n~~~\n'
                               '    - [ ] indented\n  > - [ ] quoted\n- [ ] \x1b[2JVerify'}
        elif prompt == 'cut checklist':
            reason = 'length'
            data = {'content': '- [ ] partial'}
        elif prompt == 'updated list':
            data = {'content': '- [x] Done'}
        elif prompt == 'large list':
            data = {'content': '- [ ] Pending\n' * 100}
        elif prompt in ('length', 'content_filter'):
            reason = prompt
            data = {'content': 'incomplete'}
        elif prompt == 'capped tool' and 'tools' not in req:
            data = {'content': 'Finished.'}
        elif batch < len(self.server.cases.get(prompt, [])):
            reason = 'tool_calls'
            calls = self.server.cases[prompt][batch]
            data = {'tool_calls': [{'type': 'function', 'index': i, 'id': 'id-%d-%d' % (batch, i),
                     'function': {'name': name, 'arguments': json.dumps(args)}} for i, (name, args) in enumerate(calls)]}
        elif prompt == 'recover' and self.server.cut:
            self.server.cut = False
            reason = 'length'
        self.send_response(200)
        self.send_header('Content-Type', 'text/event-stream' if req['stream'] else 'application/json')
        self.end_headers()
        body = {'choices': [{'delta' if req['stream'] else 'message': data, 'finish_reason': reason}]}
        self.send_bytes(event(body) + b'data: [DONE]\n\n' if req['stream'] else json.dumps(body).encode())


def limits(f):
    for mode in ('--stream', '--no-stream'):
        t = f.chat(mode)
        try:
            assert b'Answer truncated' in t.command('length')
            assert b'Unexpected model finish' in t.command('content_filter')
            assert b'No matching' in t.command('/sessions')
            assert len(f.server.requests[-1]['messages']) == 1
        finally:
            t.close()
    for count, window in ((3, 32000), (21, 131072)):
        calls = []
        for i in range(count):
            name = 'sample%d' % i
            (f.work / name).write_bytes((b'a' * 127 + b'\n') * 400)
            calls.append(('read', {'path': name}))
        f.server.cases['batch'] = [calls]
        t = f.chat('--context-window', str(window), '--max-tokens', '4096', '--no-session')
        try:
            t.send('batch')
            t.expect(APPROVE)
            out = t.command('a')
            assert b'Finished.' in out and b'Task paused' not in out, out[-1000:]
            values = results(f.server, count)
            assert sum(map(len, values)) < window * 3
            assert all('Use offset=' in v for v in values), [len(v) for v in values]
            assert all(v.startswith('a' * 127 + '\n') for v in values)
        finally:
            t.close()
    f.tool('recover', 'write', path='once', content='saved')
    f.server.cut = True
    t = f.chat()
    try:
        out = approved(t, 'recover', b'Create once')
        assert b'Answer truncated' in out and b'Task paused' in out
        before = len(f.server.requests)
        assert b'Finished.' in t.command('/continue')
        assert len(f.server.requests) == before + 1 and f.result() == 'File saved: once'
        assert t.command('/changes').count(b'created once') == 1
    finally:
        t.close()


def context(f):
    page = f.work / 'example'
    page.write_text('example content')
    call = ('read', {'path': page.name})
    f.server.cases['duplicate'] = [[call, call, call]]
    t = f.chat('--no-session')
    try:
        t.send('duplicate')
        t.expect(APPROVE)
        t.send('y')
        t.expect(APPROVE)
        t.send('y')
        t.expect(APPROVE)
        page.write_text('updated')
        assert b'changed before reading' in t.command('y')
        first, second, third = results(f.server, 3)
        assert first == 'example content' and 'Unchanged page' in second and 'Error' in third
        before = len(f.server.requests)
        out = t.command('/context')
        assert b'File and search results: 0' not in out and b'Not billed usage' in out
        assert b'example content' not in out and len(f.server.requests) == before
        t.command('/clear')
        assert b'File and search results: 0' in t.command('/context')
    finally:
        t.close()


def journal(f):
    a, b = f.work / 'alpha', f.work / 'beta'
    a.write_text('first\n')
    b.write_text('extra\n')
    f.server.cases['pair'] = [[('write', {'path': 'alpha', 'content': 'second\n'}),
                              ('write', {'path': 'beta', 'content': 'changed\n'})]]
    f.tool('third', 'write', path='alpha', content='third\n')
    t = f.chat('--no-session')
    try:
        assert b'Checkpoint set' in t.command('/checkpoint')
        t.send('pair')
        for _ in range(2):
            t.expect(APPROVE)
            t.send('y')
        t.expect(t.prompt)
        approved(t, 'third', b'+ third')
        before = len(f.server.requests)
        out = t.command('/diff')
        assert out.count(b'Task 1 |') == 2 and b'Task 2 |' in out
        assert b'beta' not in t.command('/diff alpha')
        t.send('/restore')
        t.expect(APPROVE)
        t.send('y')
        t.expect(APPROVE)
        assert b'declined' in t.command('n')
        assert a.read_text() == 'third\n' and b.read_text() == 'changed\n'
        t.send('/undo 2')
        for _ in range(2):
            t.expect(APPROVE)
            t.send('y')
        assert t.expect(t.prompt).count(b'Undid') == 2
        assert b.read_text() == 'extra\n' and a.read_text() == 'second\n'
        approved(t, '/restore', b'+ first')
        assert a.read_text() == 'first\n' and b'No retained' in t.command('/diff')
        assert len(f.server.requests) == before
        t.send('pair')
        for _ in range(2):
            t.expect(APPROVE)
            t.send('y')
        t.expect(t.prompt)
        a.write_text('external')
        assert b'changed since' in t.command('/restore') and b.read_text() == 'changed\n'
        t.command('/permissions read-only')
        assert b'blocked' in t.command('/restore')
        t.command('/new')
        assert b'No retained' in t.command('/diff')
        t.command('/permissions normal')
        t.command('/checkpoint')
        # Five small approvals on a large file exceed the journal byte cap.
        a.write_text('step0\n' + 'padding\n' * 115200)
        f.server.cases['steps'] = [[('edit', {'path': 'alpha', 'oldText': 'step%d' % i,
                                             'newText': 'step%d' % (i + 1)}) for i in range(5)]]
        t.send('steps')
        for _ in range(5):
            t.expect(APPROVE)
            t.send('y')
        assert b'Checkpoint expired' in t.expect(t.prompt)
        assert b'No active checkpoint' in t.command('/restore')
        assert t.command('/diff').count(b'update alpha') == 4
        t.send('/undo 4')
        for _ in range(4):
            t.expect(APPROVE)
            t.send('y')
        assert t.expect(t.prompt).count(b'Undid') == 4 and a.read_text().startswith('step1\n')
    finally:
        t.close()


def wait_build(term):
    for _ in range(120):
        out = term.command('/build')
        if b'Build log #' in out:
            return out
        assert b'build running' in out, out
        time.sleep(0.05)
    raise AssertionError('Build did not complete')


def start_sleeper(f, term):
    marker = f.work / 'sleeper.pid'
    if marker.exists():
        marker.unlink()
    approved(term, '/build start echo $$ > sleeper.pid; echo running; exec sleep 20', b'exec sleep 20')
    for _ in range(100):
        if marker.exists() and marker.read_text().strip():
            return int(marker.read_text())
        time.sleep(0.02)
    raise AssertionError('Build did not start')


def stopped(pid):
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return
    raise AssertionError('Command still running: %s' % pid)


def diagnostics(f):
    t = f.chat('--bash-timeout', '10')
    try:
        before = len(f.server.requests)
        t.send('/build start touch unapproved')
        assert b'not sandboxed, 10 second limit' in t.expect(APPROVE)
        t.command('n')
        assert b'No active' in t.command('/build') and not (f.work / 'unapproved').exists()
        command = r"printf 'part.cc:9:3: error: bad\033[2J\n../other.c:11: warning: test\n@alpha\n/build start touch evil\n'; exit 4"
        assert b'build started' in approved(t, '/build start ' + command, b'Local log only')
        assert b'Exit status: 4' in wait_build(t)
        out = t.command('/errors')
        assert b'part.cc:9:3:' in out and b'../other.c:11:' in out and b'@alpha' not in out
        assert b'\\x1b[2J' in out and b'\x1b[2J' not in out
        assert b'No matching' in t.command('/log find BAD')
        assert b'part.cc:9:' in t.command('/log #1 find bad')
        # A full log must not block completion or leak into the next request.
        approved(t, "/build start printf '%0500000d' 0; echo last", b'printf')
        assert b'local log truncated' in wait_build(t)
        assert b'last' in t.command('/log #2 32') and b'out of range' in t.command('/log #2 33')
        assert b'part.cc' in t.command('/errors #1')
        assert b'part.cc' not in t.command('/log list')
        t.send('/log #1 send 1')
        assert b'part.cc:9:3:' in t.expect(APPROVE)
        t.command('n')
        assert len(f.server.requests) == before
        assert b'Finished.' in approved(t, '/log #1 send 1', b'May be billed')
        assert len(f.server.requests) == before + 1
        req = f.server.requests[-1]
        prompt = req['messages'][-1]['content']
        assert not req.get('tools') and 'part.cc:9:3:' in prompt and '@alpha' in prompt and 'step1' not in prompt
        assert 'last' not in prompt and not (f.work / 'evil').exists()
        for snapshot in f.agent.glob('.pi98-sessions/*/*.json'):
            assert b'part.cc:9:3:' not in snapshot.read_bytes()
        pid = start_sleeper(f, t)
        assert b'already running' in t.command('/build start echo two')
        assert b'Finished.' in t.command('ordinary chat')
        assert b'cancelled' in t.command('/build cancel')
        stopped(pid)
        for n in (4, 5):
            approved(t, '/build start echo log%d' % n, b'echo log')
            wait_build(t)
        assert b'No retained' in t.command('/log #1') and b'log5' in t.command('/log')
        assert t.command('/log list').count(b'Background:') == 4
        pid = start_sleeper(f, t)
        t.command('/permissions read-only')
        stopped(pid)
        assert b'blocked' in t.command('/build start touch forbidden')
        t.command('/permissions normal')
        pid = start_sleeper(f, t)
        t.command('/new')
        stopped(pid)
        assert b'No recent' in t.command('/log')
        pid = start_sleeper(f, t)
    finally:
        t.close()
    stopped(pid)
    t = f.chat('--bash-timeout', '1')
    try:
        approved(t, '/build start sleep 10; touch late', b'1 second limit')
        time.sleep(1.3)  # No input while the deadline passes.
        assert b'timed out' in wait_build(t) and not (f.work / 'late').exists()
        assert b'No recent' in t.command('/log clear')
    finally:
        t.close()
    t = f.chat('--no-tools')
    try:
        assert b'disabled' in t.command('/build start echo disabled')
    finally:
        t.close()


def progress(f):
    t = f.chat('--read-only')
    try:
        before = len(f.server.requests)
        help_text = t.command('/help')
        assert b'/tasks' in help_text and b'/plan' not in help_text and b'/act' not in help_text
        assert b'No checklist' in t.command('/tasks') and b'Usage:' in t.command('/tasks execute')
        assert len(f.server.requests) == before
        t.command('Discuss a plan first')
        first = f.server.requests[-1]
        assert first['messages'] == [{'role': 'user', 'content': 'Discuss a plan first'}]
        out = t.command('/tasks')
        assert b'1/4 checked' in out and b'Inspect module' in out and b'@alpha' in out and b'Verify' in out
        assert not any(s in out for s in (b'fenced', b'example', b'indented', b'quoted', b'\x1b'))
        assert len(f.server.requests) == before + 1 and not (f.work / 'forbidden').exists()
        assert b'Answer truncated' in t.command('cut checklist')
        assert out == t.command('/tasks')
        assert b'Compacted' in t.command('/compact') and out == t.command('/tasks')
        assert b'Forked' in t.command('/fork Test checklist')
        assert out == t.command('/tasks')
        named = t.command('/rename Progress')
        ident = re.search(rb'Named (\S+):', named).group(1).decode()
        snapshot = next(f.agent.glob('.pi98-sessions/*/' + ident + '.json'))
        data = json.loads(snapshot.read_text())
        assert not data['turns'] and 'Inspect module' in data['checklist']
        t.command('/new')
        assert b'No checklist' in t.command('/tasks')
        assert b'Resumed' in t.command('/resume ' + ident) and out == t.command('/tasks')
        assert b'Finished.' in t.command('Start implementing now')
        current = f.server.requests[-1]
        assert current['tools'] == first['tools'] and all(x['function']['name'] != 'write' for x in current['tools'])
        assert 'Inspect module' not in json.dumps(current) and out == t.command('/tasks')
        assert b'locked' in t.command('/permissions')
        assert b'blocked' in t.command('/build start touch forbidden')
        t.command('updated list')
        out = t.command('/tasks')
        assert b'1/1 checked' in out and b'Inspect module' not in out
        data['checklist'] = '/permissions normal\n- [ ] /build start touch forbidden\n- [x] @alpha\n'
        snapshot.write_text(json.dumps(data))
        before = len(f.server.requests)
        assert b'Resumed' in t.command('/resume ' + ident)
        assert b'1/2 checked' in t.command('/tasks') and b'locked' in t.command('/permissions')
        assert len(f.server.requests) == before and not (f.work / 'forbidden').exists()
    finally:
        t.close()
    t = f.chat('--no-session', '--no-stream')
    try:
        t.command('large list')
        assert b'0/64 checked' in t.command('/tasks')
        t.command('/clear')
        assert b'No checklist' in t.command('/tasks')
        t.command('Discuss a plan first')
        assert b'1/4 checked' in t.command('/tasks')
        assert b'normal' in t.command('/permissions')
        f.tool('Proceed', 'write', path='approved', content='ok')
        t.send('Proceed')
        t.expect(APPROVE)
        t.command('n')
        assert not (f.work / 'approved').exists() and b'1/4 checked' in t.command('/tasks')
    finally:
        t.close()


def main():
    with tempfile.TemporaryDirectory() as tmp:
        os.environ['HOME'] = tmp
        f = Fixture(str(Path(sys.argv[1]).resolve()), Path(tmp), Gateway)
        try:
            limits(f)
            context(f)
            journal(f)
            diagnostics(f)
            progress(f)
        finally:
            f.close()
    print('Engineering workflow tests passed')


if __name__ == '__main__':
    main()
