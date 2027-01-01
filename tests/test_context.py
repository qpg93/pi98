"""Provider metadata, accounting and whole-turn compaction (Python 2/3)."""

from __future__ import print_function

import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import threading

from test_model import Terminal, saved_json
from test_stream import Server, Endpoint, event
from test_terminal import Chat


class ContextEndpoint(Endpoint):
    def do_POST(self):
        req = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        self.server.requests.append(req)
        messages = req['messages']
        summary = messages[0]['role'] == 'system'
        prompt = messages[-1]['content']
        self.send_response(200)
        self.send_header('Content-Type', 'text/event-stream' if req['stream'] else 'application/json')
        self.end_headers()
        usage = {'prompt_tokens': 12, 'completion_tokens': 8, 'completion_tokens_details': {'reasoning_tokens': 3}}
        reason = 'stop'
        text = 'Answer.'
        if summary:
            text = 'Summary marker.'
            if self.server.mode == 'cancel':
                self.server.started.set()
                self.server.gate.wait(6)
                return
            if self.server.mode == 'incomplete':
                reason = 'length'
        elif prompt == 'large':
            text = 'x' * 400
            usage['prompt_tokens'] = 3192
        elif prompt == 'missing':
            usage = {'total_tokens': -1, 'prompt_tokens': 'invalid'}
        elif prompt == 'seed':
            text = 'old data ' * 50
        thought = {'reasoning_content': 'Visible trace\u001b\u009b'}
        body = {'content': text}
        if prompt == 'tool' or (summary and self.server.mode == 'call'):
            call = {'id': 'fixture', 'type': 'function', 'function': {'name': 'ls', 'arguments': '{}'}}
            if req['stream']:
                call['index'] = 0
            body = {'tool_calls': [call]}
            reason = 'tool_calls'
        if req['stream']:
            self.send_bytes(event({'choices': [{'delta': thought}], 'usage': {'total_tokens': 2}}))
            self.send_bytes(event({'choices': [{'delta': body, 'finish_reason': reason}]}))
            self.send_bytes(event({'choices': [], 'usage': usage}))
            self.send_bytes(b'data: [DONE]\n\n')
        else:
            body['reasoning'] = thought['reasoning_content']
            self.send_bytes(json.dumps({'choices': [{'message': body, 'finish_reason': reason}],
                                        'usage': usage}).encode('ascii'))


def exercise(binary, root, server, flags):
    command = [binary, '--agent-dir', root] + list(flags)
    proc = subprocess.Popen(command + ['--show-thinking', '--usage', 'one'], stdin=subprocess.PIPE,
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    out, err = proc.communicate(b'')
    assert proc.returncode == 0 and out == b'Answer.\n' and b'Visible trace' in err and b'\x1b' not in err
    assert b'input 12, output 8, total 20, reasoning 3' in err
    assert ('stream_options' in server.requests[-1]) == ('--no-stream' not in flags)
    terminal = Terminal(binary, root, root, flags=('--plain',) + flags)
    try:
        terminal.expect(Terminal.prompt)
        before = len(server.requests)
        assert b'No completed turns' in terminal.command('/compact')
        assert b'Requests: 0' in terminal.command('/usage')
        assert b'display: off' in terminal.command('/thinking')
        assert len(server.requests) == before
        assert b'Visible trace' not in terminal.command('seed')
        assert b'display: on' in terminal.command('/thinking on')
        terminal.send('tool')
        assert b'Visible trace' in terminal.expect(b'Approve this action? [y/N]: ')
        terminal.send('n')
        terminal.expect(Terminal.prompt)
        usage = terminal.command('/usage')
        assert b'Requests: 3' in usage and b'Reported tokens: input 36, output 24, total 60' in usage
        assert b'20/4000' in usage
        assert b'Task tokens: 40/unlimited (reported)' in usage and b'Task attempts: 2/unlimited' in usage
        assert b'Visible trace' in terminal.command('recent')
        report = terminal.command('/compact')
        assert b'kept 2 recent turns' in report and b'Visible trace' not in report
        req = server.requests[-1]
        assert 'tools' not in req and 'seed' in req['messages'][1]['content'] and 'recent' not in req['messages'][1]['content']
        assert b'Context snapshot: ?/4000' in terminal.command('/usage')
        terminal.command('after')
        history = server.requests[-1]['messages']
        assert history[1] == {'role': 'assistant', 'content': 'Summary marker.'}
        assert [m['role'] for m in history[2:]] == ['user', 'assistant', 'tool', 'assistant', 'user', 'assistant', 'user']
        assert history[2]['content'] == 'tool' and history[-1]['content'] == 'after'
        assert b'Compacted' in terminal.command('/compact')
        assert 'Summary marker.' in server.requests[-1]['messages'][1]['content']
        terminal.command('/clear')
        terminal.command('seed')
        for mode in ('incomplete', 'call', 'cancel'):
            server.mode = mode
            server.started.clear()
            server.gate.clear()
            terminal.send('/compact')
            if mode == 'cancel':
                assert server.started.wait(4)
                os.kill(terminal.child.pid, signal.SIGINT)
            assert b'history unchanged' in terminal.expect(Terminal.prompt)
            server.gate.set()
        server.mode = 'ok'
        terminal.command('check')
        assert server.requests[-1]['messages'][0]['content'] == 'seed'
        terminal.command('/clear')
        assert b'Auto-compacting' in terminal.command('large')
        terminal.command('continue')
        assert server.requests[-1]['messages'][1]['content'] == 'Summary marker.'
        assert b'Requests: 3' in terminal.command('/usage')
        terminal.command('/compact off')
        terminal.command('missing')
        info = terminal.command('/usage')
        assert b'Last request tokens: input ?, output ?, total ?' in info and b'partial usage: 1' in info
        terminal.command('/clear')
        terminal.command('large')
        terminal.command('/compact on')
        server.mode = 'incomplete'
        before = len(server.requests)
        assert b'prompt not sent' in terminal.command('never-sent')
        assert len(server.requests) == before + 1 and 'never-sent' not in json.dumps(server.requests)
        server.mode = 'ok'
        terminal.command('/model legacy')
        assert b'Requests: 0' in terminal.command('/usage')
        terminal.command('compat')
        assert 'stream_options' not in server.requests[-1]
        assert 'Visible trace' not in json.dumps(server.requests)
    finally:
        server.gate.set()
        terminal.close()


def main():
    root = tempfile.mkdtemp(prefix='pi98-context-')
    server = Server(('127.0.0.1', 0), ContextEndpoint)
    server.requests = []
    server.mode = 'ok'
    server.started = threading.Event()
    server.gate = threading.Event()
    worker = threading.Thread(target=server.serve_forever)
    worker.daemon = True
    worker.start()
    try:
        saved_json(os.path.join(root, 'models.json'), {'providers': {'fixture': {
            'api': 'openai-completions', 'baseUrl': 'http://127.0.0.1:%d/v1' % server.server_port,
            'compat': {'supportsUsageInStreaming': False}, 'models': [
                {'id': 'demo', 'contextWindow': 4000, 'compat': {'supportsUsageInStreaming': True}},
                {'id': 'legacy'}]}}})
        saved_json(os.path.join(root, 'settings.json'), {'defaultModel': 'demo'})
        binary = os.path.abspath(sys.argv[1])
        for flags in ((), ('--no-stream',)):
            exercise(binary, root, server, flags)
        chat = Chat(binary, root, flags=('--no-auto-compact',))
        try:
            chat.ready()
            assert b'ctx 3200 (80%)' in chat.enter(b'large')
            assert b'Auto-compacting' not in chat.enter(b'next')
            assert b'Requests: 2' in chat.enter(b'/us\t')
            chat.enter(b'/compact on')
            chat.enter(b'/clear')
            for _ in range(32):
                chat.enter(b'short')
            assert b'Auto-compacting' in chat.enter(b'next')
            chat.write(b'\x04')
            chat.exited(0)
        finally:
            chat.close()
    finally:
        server.shutdown()
        server.server_close()
        worker.join()
        shutil.rmtree(root)
    print('Thinking display, usage, automatic compaction and rollback tests passed')


if __name__ == '__main__':
    main()
