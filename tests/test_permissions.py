"""Permission modes, hidden tools and fixed native lookups (Python 2/3)."""
from __future__ import print_function
import json
import os
import shutil
import sys
import tempfile
import threading
from test_model import Terminal, saved_json
from test_stream import Server, Endpoint, event


class Gate(Endpoint):
    def do_POST(self):
        req = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        self.server.requests.append(req)
        messages = req['messages']
        prompt = messages[-1]['content']
        self.send_response(200)
        self.send_header('Content-Type', 'text/event-stream')
        self.end_headers()
        if messages[-1]['role'] == 'tool':
            body = {'content': 'Done.'}
            reason = 'stop'
        else:
            calls = [('bash', {'command': prompt})]
            if prompt == 'forged':
                calls += [('write', {'path': 'new', 'content': 'danger'}),
                          ('edit', {'path': 'sample', 'oldText': 'data', 'newText': 'changed'})]
            elif prompt == 'read':
                calls = [('read', {'path': 'sample'})]
            body = {'tool_calls': [{'id': 'id%d' % i, 'index': i, 'type': 'function',
                    'function': {'name': name, 'arguments': json.dumps(args)}}
                    for i, (name, args) in enumerate(calls)]}
            reason = 'tool_calls'
        self.send_bytes(event({'choices': [{'delta': body, 'finish_reason': reason}]}) + b'data: [DONE]\n\n')


def exercise(binary, root, server, locked):
    flags = ('--plain', '--no-session') + (('--read-only',) if locked else ())
    app = Terminal(binary, root, root, flags=flags)

    def answer(prompt, response):
        app.send(prompt)
        app.expect(b'Approve this action? [y/N]: ')
        return app.command(response)

    try:
        app.expect(Terminal.prompt)
        if locked:
            assert b'Cannot relax' in app.command('/permissions normal')
        else:
            assert b'read-only' in app.command('/permissions read-only')
        assert b'blocked' in app.command('/git')
        assert b'blocked' in app.command('/permissions trust pwd')
        assert b'Done.' in app.command('forged')
        names = [t['function']['name'] for t in server.requests[-2]['tools']]
        assert set(names) == set(('ls', 'find', 'grep', 'read'))
        for item in server.requests[-1]['messages'][-3:]:
            assert item['role'] == 'tool' and 'blocked by read-only' in item['content']
        assert not os.path.exists(os.path.join(root, 'new'))
        assert b'searches: auto' in answer('/permissions allow-reads', 'y')
        assert b'auto-read' in app.command('read')
        assert b'searches: ask' in app.command('/permissions reset')
        assert b'read-only' in app.command('/permissions')
        if locked:
            return
        assert b'normal' in app.command('/permissions normal')
        assert b'Only exact' in app.command('/permissions trust pwd; echo more')
        assert b'none' in answer('/permissions trust pwd', 'n')
        for name in ('pwd', 'uname -s', 'date -u'):
            assert name.encode('ascii') in answer('/permissions trust ' + name, 'y')
            assert b'trusted lookup' in app.command(name)
            result = server.requests[-1]['messages'][-1]['content']
            assert result and 'Exit status' not in result
        for command in ('pwd; echo extra', 'pwd ', 'pwd && date -u', 'uname -a'):
            assert b'Done.' in answer(command, 'n')
            assert 'Denied' in server.requests[-1]['messages'][-1]['content']
        app.command('/model demo')
        assert b'none' in app.command('/permissions')
        assert b'Done.' in answer('pwd', 'n')
        answer('/permissions trust pwd', 'y')
        app.command('/new')
        assert b'none' in app.command('/permissions')
    finally:
        app.close()


def main():
    root = tempfile.mkdtemp(prefix='pi98-permissions-')
    server = Server(('127.0.0.1', 0), Gate)
    server.requests = []
    worker = threading.Thread(target=server.serve_forever)
    worker.daemon = True
    worker.start()
    try:
        saved_json(os.path.join(root, 'models.json'), {'providers': {'fixture': {
            'api': 'openai-completions', 'models': [{'id': 'demo'}],
            'baseUrl': 'http://127.0.0.1:%d/v1' % server.server_port}}})
        with open(os.path.join(root, 'sample'), 'w') as output:
            output.write('data')
        for locked in (True, False):
            exercise(os.path.abspath(sys.argv[1]), root, server, locked)
    finally:
        server.shutdown()
        server.server_close()
        worker.join()
        shutil.rmtree(root)
    print('Permission locking, dispatch checks, trusted lookups and revocation tests passed')


if __name__ == '__main__':
    main()
