"""Live control, usage and safe in-turn compaction fixtures (Python 2/3)."""
from __future__ import print_function
import errno
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
from test_model import saved_json
from test_stream import Server, Endpoint, event
from test_terminal import Chat, END


class Gateway(Endpoint):
    def __init__(self, *args):
        # Python 2 flushes again after do_POST and on close even when /pause
        # intentionally disconnected curl during send_bytes().
        try:
            Endpoint.__init__(self, *args)
        except (IOError, OSError) as error:
            if not getattr(self, 'pausing', False) or error.errno not in (errno.EPIPE, errno.ECONNRESET):
                raise

    def do_POST(self):
        size = int(self.headers['Content-Length'])
        data = self.rfile.read(size)
        if len(data) != size:
            return  # Intentional pause can close curl while it uploads.
        req = json.loads(data)
        self.server.requests.append(req)
        messages = req['messages']
        prompt = messages[-1]['content']
        self.pausing = prompt == 'pause'
        summary = messages[0]['role'] == 'system'
        self.send_response(200)
        self.send_header('Content-Type', 'text/event-stream')
        self.end_headers()
        if prompt in ('slow', 'pause', 'wait') and not self.server.gate.is_set():
            self.server.gate.wait(7)
        count = 20
        reason = 'stop'
        body = {'content': 'Finished.'}
        if summary:
            assert 'tools' not in req
            body = {'content': 'Keep going.'}
            if self.server.fail:
                reason = 'length'
        elif prompt in ('read', 'slow', 'loop') and (prompt == 'loop' or len(messages) == 1) or (
                self.server.loop and messages[-1]['role'] == 'tool'):
            count = 3200 if prompt == 'read' else 20
            call = {'id': str(len(messages)), 'index': 0, 'type': 'function',
                    'function': {'name': 'read', 'arguments': '{"path":"data.txt"}'}}
            body = {'tool_calls': [call]}
            reason = 'tool_calls'
        elif prompt in ('missing', 'below'):
            body = {'content': 'a' * 3500}
            count = 799 if prompt == 'below' else 0
        self.send_bytes(event({'choices': [{'delta': body, 'finish_reason': reason}]}))
        if count:
            self.send_bytes(event({'choices': [], 'usage': {'total_tokens': count}}))
        self.send_bytes(b'data: [DONE]\n\n')


def run(binary, root, server):
    for flags, field, limit in [(('--model', 'capped'), 'max_tokens', 128), (('--max-tokens', '75'), 'max_tokens', 75),
                                (('--model', 'override'), 'max_completion_tokens', 1000)]:
        proc = subprocess.Popen([binary, '--agent-dir', root] + list(flags) + ['--usage', 'one'],
                                stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        out, err = proc.communicate(b'')
        assert proc.returncode == 0 and b'Output cap (maxTokens)' in err, err
        req = server.requests[-1]
        if field == 'max_tokens':
            assert req[field] == limit
        else:
            assert 0 < req[field] < limit and 'max_tokens' not in req
    app = Chat(binary, root, flags=('--context-window', '1000', '--no-tools'))
    try:
        app.ready()
        usage = app.enter(b'/usage')
        assert b'threshold: 800' in usage and b'maxTokens): provider default' in usage
        assert b'Auto-compacting' not in app.enter(b'below')
        app.enter(b'/clear')
        assert b'Auto-compacting' in app.enter(b'missing')
    finally:
        app.close()
    # The tool schema alone exceeds the 1000-token text-only window.
    app = Chat(binary, root, flags=('--context-window', '4000'))
    try:
        app.ready()
        server.gate.clear()
        app.write(b'slow\r')
        app.expect(END)
        app.expect(b'ctx ~')
        app.write(b'do not read\r')
        app.expect(b'| steering')
        server.gate.set()
        assert b'skipped the pending' in app.ready()
        assert 'do not read' in server.requests[-1]['messages'][0]['content']
        app.enter(b'/clear')
        server.gate.clear()
        app.write(b'wait\r')
        app.expect(b' Waiting')
        app.write(b'/queue follow up\r')
        app.expect(b'| queued')
        server.gate.set()
        assert b'Queued: follow up' in app.ready()
        assert server.requests[-1]['messages'][-1]['content'] == 'follow up'
        app.enter(b'/clear')
        server.gate.clear()
        app.write(b'pause\r')
        app.expect(b' Waiting')
        app.write(b'/pause\r')
        assert b'Task paused' in app.ready()
        server.gate.set()
        assert b'Finished.' in app.enter(b'/continue')
        app.enter(b'/clear')
        for fail in (False, True):
            server.fail = fail
            app.write(b'read\r')
            app.expect(b'Approve this action? [y/N]: ')
            app.write(b'y\r')
            out = app.ready()
            assert b'Auto-compacting' in out
            if fail:
                assert b'Task paused' in out
                assert b'Finished.' in app.enter(b'/continue')
                assert server.requests[-1]['messages'][-1]['role'] == 'tool'
            else:
                messages = server.requests[-1]['messages']
                assert messages[1]['content'] == 'Keep going.' and messages[-1]['content'] == 'read'
                assert not any(m['role'] == 'tool' for m in messages)
                assert 'tool_call_id' in server.requests[-2]['messages'][1]['content']
            app.enter(b'/clear')
        # An unfinished draft is not a queue entry or an approval, even
        # across multiple requests. Bracketed CR must not submit a correction.
        server.gate.clear()
        before = len(server.requests)
        app.write(b'wait\r')
        app.expect(b' Waiting')
        app.write(b'/queue follow up\r\x1b[200~unsent\r\ndraft\x1b[201~')
        app.expect(b'unsent\\x0adraft')
        server.gate.set()
        app.expect(b'Queued: follow up')
        app.expect(b'Unsent draft')
        assert len(server.requests) == before + 2
        app.enter(b'!')
        assert server.requests[-1]['messages'][-1]['content'] == 'unsent\ndraft!'
        app.enter(b'/clear')
        server.loop = True
        app.write(b'loop\r')
        app.expect(b'Approve this action? [y/N]: ')
        app.write(b'a\r')
        assert b'third identical' in app.ready()
    finally:
        server.gate.set()
        app.close()


def main():
    root = tempfile.mkdtemp(prefix='pi98-live-')
    server = Server(('127.0.0.1', 0), Gateway)
    server.requests, server.fail, server.loop = [], False, False
    server.gate = threading.Event()
    worker = threading.Thread(target=server.serve_forever)
    worker.daemon = True
    worker.start()
    try:
        saved_json(os.path.join(root, 'models.json'), {'providers': {'fixture': {
            'api': 'openai-completions', 'models': [{'id': 'demo'}, {'id': 'capped', 'maxTokens': 128},
            {'id': 'override', 'contextWindow': 1000, 'maxTokens': 1000,
             'compat': {'maxTokensField': 'max_completion_tokens'}}],
            'baseUrl': 'http://127.0.0.1:%d/v1' % server.server_port}}})
        with open(os.path.join(root, 'data.txt'), 'w') as output:
            output.write('sample text' * 50)
        saved_json(os.path.join(root, 'settings.json'), {'defaultModel': 'demo'})
        run(os.path.abspath(sys.argv[1]), root, server)
    finally:
        server.shutdown()
        server.server_close()
        worker.join()
        shutil.rmtree(root)
    print('Live usage, steering, queue, pause and in-turn compaction tests passed')


if __name__ == '__main__':
    main()
