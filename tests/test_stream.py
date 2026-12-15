"""Exercise default SSE output, cancellation, and history with real curl (Python 2 or 3)."""

from __future__ import print_function

import json
import os
import select
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time

try:
    from http.server import BaseHTTPRequestHandler, HTTPServer
    from socketserver import ThreadingMixIn
except ImportError:
    from BaseHTTPServer import BaseHTTPRequestHandler, HTTPServer
    from SocketServer import ThreadingMixIn

from test_model import Terminal


class Server(ThreadingMixIn, HTTPServer):
    daemon_threads = True


def delta(text):
    return {'choices': [{'delta': {'content': text}}]}


def event(payload):
    return b'data: ' + json.dumps(payload, ensure_ascii=False).encode('utf-8') + b'\n\n'


class Endpoint(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def send_bytes(self, data):
        try:
            self.wfile.write(data)
            self.wfile.flush()
        except (IOError, OSError):
            pass  # A cancelled client closes its connection.

    def do_POST(self):
        payload = json.loads(self.rfile.read(int(self.headers.get('Content-Length'))))
        self.server.requests.append(payload)
        prompt = payload['messages'][-1]['content']
        if prompt in ('buffered', 'not-sse'):
            self.send_response(200)
            self.send_header('Content-Type', 'application/json')
            self.end_headers()
            text = 'Buffered answer' if prompt == 'buffered' else 'PRIVATE non-stream body'
            self.send_bytes(json.dumps({'choices': [{'message': {'content': text}}]}).encode('utf-8'))
            return
        if prompt == 'gated':
            self.send_bytes(b'HTTP/1.1 100 Continue\r\n\r\n')
        self.send_response(401 if prompt == 'denied-http' else 200)
        self.send_header('Content-Type', 'Text/Event-Stream; charset=UTF-8')
        self.end_headers()
        if prompt == 'gated':
            self.send_bytes(b': keepalive\r\n\r\n')
            self.send_bytes(event({'choices': [{'delta': {'reasoning_content': 'HIDDEN reasoning'}}]}))
            # Split an actual UTF-8 scalar and a CRLF separator across writes,
            # and use a JSON document split over two SSE data fields.
            prefix = b'data: {"choices": [\r\ndata: {"delta": {"content": "First caf\xc3'
            self.send_bytes(prefix)
            self.send_bytes(b'\xa9"}}]}\r')
            self.send_bytes(b'\n\r\n')
            if not self.server.allow_finish.wait(8):
                return
            self.send_bytes(event(delta(u' then final.\u001b\u009b')))
            self.send_bytes(event({'choices': []}))
        elif prompt == 'denied-http':
            self.send_bytes(event(delta('PRIVATE HTTP failure body')))
        elif prompt == 'truncated':
            self.send_bytes(event(delta('Partial but not saved.')))
            return
        elif prompt == 'malformed':
            self.send_bytes(b'data: PRIVATE invalid JSON\n\n')
        elif prompt == 'tool-frame':
            self.send_bytes(event({'choices': [{'delta': {'tool_calls': [{'index': 0}]}}]}))
        elif prompt in ('cancel', 'cancel-once'):
            self.send_bytes(event(delta('Cancellable partial.')))
            self.server.allow_cancel_finish[prompt].wait(8)
            return
        else:
            text = 'Stable reply' if prompt == 'previous' else 'Default streamed reply'
            self.send_bytes(event(delta(text)))
        self.send_bytes(b'data: [DONE]\n\n')


def read_until(pipe, marker):
    chunks = b''
    clock = getattr(time, 'monotonic', time.time)
    deadline = clock() + 5
    while marker not in chunks and clock() < deadline:
        if select.select([pipe], [], [], 0.1)[0]:
            chunk = os.read(pipe.fileno(), 4096)
            if not chunk:
                break
            chunks += chunk
    assert marker in chunks, 'Did not receive %r before the rest of the stream: %r' % (marker, chunks)
    return chunks


def main():
    binary = os.path.abspath(sys.argv[1])
    config = tempfile.mkdtemp(prefix='pi98-stream-test-')
    server = Server(('127.0.0.1', 0), Endpoint)
    server.requests = []
    server.allow_finish = threading.Event()
    server.allow_cancel_finish = dict((name, threading.Event()) for name in ('cancel', 'cancel-once'))
    worker = threading.Thread(target=server.serve_forever)
    worker.daemon = True
    worker.start()
    app = None
    terminal = None
    try:
        path = os.path.join(config, 'models.json')
        with open(path, 'w') as output:
            json.dump({'providers': {'fixture': {'api': 'openai-completions',
                       'baseUrl': 'http://127.0.0.1:%s/v1' % server.server_port,
                       'connectTimeoutSeconds': 2, 'requestTimeoutSeconds': 12,
                       'models': [{'id': 'fixture'}]}}}, output)
        command = [binary, '--agent-dir', config]

        def run(*args):
            process = subprocess.Popen(command + list(args), stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                       stderr=subprocess.PIPE)
            output, error = process.communicate(b'')
            return process.returncode, output, error

        app = subprocess.Popen(command + ['gated'], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        first = read_until(app.stdout, b'First caf\xc3\xa9')
        assert first == b'First caf\xc3\xa9' and app.poll() is None
        assert server.requests[-1]['stream'] is True
        server.allow_finish.set()
        rest, error = app.communicate()
        assert app.returncode == 0 and rest == b' then final.\n' and not error, (rest, error)
        app = None

        cases = [
            ('not-sse', b'use --no-stream', b'PRIVATE non-stream body'),
            ('denied-http', b'HTTP 401', b'PRIVATE HTTP failure body'),
            ('malformed', b'Invalid JSON in model stream', b'PRIVATE invalid JSON'),
            ('tool-frame', b'Streamed tool calls are not supported', b'function'),
        ]
        for prompt, expected, private in cases:
            before = len(server.requests)
            code, out, err = run(prompt)
            assert code == 1 and not out and expected in err and private not in err, (prompt, out, err)
            assert len(server.requests) == before + 1, 'The request was retried'
        assert run('--no-stream', 'buffered') == (0, b'Buffered answer\n', b'')
        assert server.requests[-1]['stream'] is False
        before = len(server.requests)
        assert run('--stream', '--tools', 'never sent')[0] == 2
        assert run('--stream', '--no-stream', 'never sent')[0] == 2
        assert len(server.requests) == before

        terminal = Terminal(binary, config, config, flags=())
        terminal.expect(Terminal.prompt)
        assert b'Stable reply' in terminal.command('previous')
        broken = terminal.command('truncated')
        assert b'Partial but not saved.' in broken and b'ended before [DONE]' in broken
        terminal.send('cancel')
        terminal.expect(b'Cancellable partial.')
        os.kill(terminal.child.pid, signal.SIGINT)
        assert b'Request cancelled' in terminal.expect(Terminal.prompt)
        server.allow_cancel_finish['cancel'].set()
        assert b'Default streamed reply' in terminal.command('next')
        assert server.requests[-1]['messages'] == [
            {'role': 'user', 'content': 'previous'}, {'role': 'assistant', 'content': 'Stable reply'},
            {'role': 'user', 'content': 'next'},
        ]

        app = subprocess.Popen(command + ['--stream', 'cancel-once'], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        read_until(app.stdout, b'Cancellable partial.')
        os.kill(app.pid, signal.SIGINT)
        rest, error = app.communicate()
        assert app.returncode == 130 and b'Request cancelled' in error
        server.allow_cancel_finish['cancel-once'].set()
    finally:
        if app is not None and app.poll() is None:
            app.kill()
            app.wait()
        server.allow_finish.set()
        for gate in server.allow_cancel_finish.values():
            gate.set()
        if terminal is not None:
            terminal.close()
        server.shutdown()
        server.server_close()
        worker.join()
        shutil.rmtree(config)
    print('Default streaming, early output, cancellation, and history tests passed')


if __name__ == '__main__':
    main()
