"""Synthetic long tasks and engineering workflow regression cases."""

import json
import os
from pathlib import Path
import sys
import tempfile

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
            data = {'content': 'Summary.'}
        elif prompt in ('length', 'content_filter'):
            reason = prompt
            data = {'content': 'incomplete'}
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


def main():
    with tempfile.TemporaryDirectory() as tmp:
        os.environ['HOME'] = tmp
        f = Fixture(str(Path(sys.argv[1]).resolve()), Path(tmp), Gateway)
        try:
            limits(f)
            context(f)
            journal(f)
        finally:
            f.close()
    print('Engineering workflow tests passed')


if __name__ == '__main__':
    main()
