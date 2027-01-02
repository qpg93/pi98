"""Color and plain text output through a PTY and synthetic provider (Python 2/3)."""
from __future__ import print_function
import json
import os
import shutil
import sys
import tempfile
import threading
from test_model import saved_json
from test_stream import Server, Endpoint, event
from test_terminal import Chat


class RenderEndpoint(Endpoint):
    def do_POST(self):
        req = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        self.server.requests.append(req)
        prompt = req['messages'][-1]['content']
        self.send_response(200)
        self.send_header('Content-Type', 'text/event-stream' if req['stream'] else 'application/json')
        self.end_headers()
        chunks = ['# Title\n| Col |\n`', '``sv\nmodule demo;\n', '```\n+added\n-removed\n\x1b[2Jalive']
        if prompt == 'many':
            chunks = ['line\n' * 12, 'END_MARKER\x1b[2J']
        if prompt == 'wide':
            chunks = ['z' * 2047, u'\u754cEND_MARKER']
        usage = {'prompt_tokens': 30, 'completion_tokens': 10}
        if req['stream']:
            if prompt == 'sample':
                self.tool_batch('agent-read')
                return
            for text in chunks:
                self.send_bytes(event({'choices': [{'delta': {'content': text}}]}))
            self.send_bytes(event({'choices': [], 'usage': usage}))
            self.send_bytes(b'data: [DONE]\n\n')
        else:
            self.send_bytes(json.dumps({'choices': [{'message': {'content': ''.join(chunks)}}],
                                        'usage': usage}).encode('ascii'))


def check(binary, root, server, flags, color):
    chat = Chat(binary, root, flags=flags, color=color)
    try:
        chat.ready()
        answer = chat.enter(b'format')
        assert b'\x1b[2J' not in answer and b'alive' in answer
        assert b'~$0.000100' in answer
        if color and '--no-render' not in flags:
            assert b'\x1b[1;36m# Title' in answer and b'\x1b[1;35mmodule' in answer
            assert b'\x1b[32m+added' in answer and b'\x1b[31m-removed' in answer
        else:
            assert b'\x1b[1;35mmodule' not in answer
        assert b'Estimated cost: ~$0.000100' in chat.enter(b'/usage')
        chat.enter(b'/render off')
        assert b'\x1b[1;35mmodule' not in chat.enter(b'format')
        assert b'display: compact' in chat.enter(b'/render compact')
        for prompt in (b'many', b'wide'):
            out = chat.enter(prompt)
            assert b'folded' in out and b'END_MARKER' not in out
            count = len(server.requests)
            full = chat.enter(b'/render la\t')
            assert b'END_MARKER' in full and b'\x1b[2J' not in full and len(server.requests) == count
            if prompt == b'wide':
                assert u'\u754c'.encode('utf-8') in full
                assert 'END_MARKER' in server.requests[-1]['messages'][-2]['content']
        chat.enter(b'/render full')
        assert b'No folded' in chat.enter(b'/render last')
        assert b'END_MARKER' in chat.enter(b'many')
        chat.enter(b'/clear')
        if not flags and color:
            chat.write(b'sample\r')
            chat.expect(b'Approve this action? [y/N]: ')
            chat.write(b'y\r')
            assert b'LOCAL_DATA' not in chat.ready()
            count = len(server.requests)
            assert b'LOCAL_DATA' in chat.enter(b'/det\t')
            assert b'No recent' in chat.enter(b'/details clear')
            assert len(server.requests) == count
    finally:
        chat.close()


def main():
    root = tempfile.mkdtemp(prefix='pi98-render-')
    server = Server(('127.0.0.1', 0), RenderEndpoint)
    server.requests = []
    worker = threading.Thread(target=server.serve_forever)
    worker.daemon = True
    worker.start()
    try:
        saved_json(os.path.join(root, 'models.json'), {'providers': {'fixture': {
            'api': 'openai-completions', 'models': [{'id': 'demo', 'cost': {'input': 2, 'output': 4}}],
            'baseUrl': 'http://127.0.0.1:%d/v1' % server.server_port}}})
        with open(os.path.join(root, 'first.txt'), 'w') as sample:
            sample.write('LOCAL_DATA')
        for flags, color in [((), True), (('--no-stream',), True), (('--no-render',), True), ((), False)]:
            check(os.path.abspath(sys.argv[1]), root, server, flags, color)
    finally:
        server.shutdown()
        server.server_close()
        worker.join()
        shutil.rmtree(root)
    print('Markdown, code, sanitized text, prices and tool preview tests passed')


if __name__ == '__main__':
    main()
