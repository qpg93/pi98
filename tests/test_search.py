"""Exercise native exploration and review with real curl and a terminal (Python 2/3)."""

from __future__ import print_function

import json
import os
import shutil
import sys
import tempfile
import threading

from test_model import Terminal, saved_json
from test_stream import Server, Endpoint, event, delta
from test_terminal import Chat, END


APPROVE = b'Approve this action? [y/N]: '


class SearchEndpoint(Endpoint):
    def do_POST(self):
        request = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        self.server.requests.append(request)
        messages = request['messages']
        start = max(i for i, m in enumerate(messages) if m['role'] == 'user')
        prompt = messages[start]['content']
        index = sum(m['role'] == 'assistant' for m in messages[start:])
        batches = self.server.cases[prompt]
        calls = []
        if index < len(batches):
            for n, (name, args) in enumerate(batches[index]):
                calls.append({'id': 'id-%d-%d' % (index, n), 'type': 'function',
                              'function': {'name': name, 'arguments': json.dumps(args)}})
        self.send_response(200)
        if not request['stream']:
            self.send_header('Content-Type', 'application/json')
            self.end_headers()
            message = {'tool_calls': calls} if calls else {'content': 'Finished.'}
            self.send_bytes(json.dumps({'choices': [{'message': message}]}).encode('utf-8'))
            return
        self.send_header('Content-Type', 'text/event-stream')
        self.end_headers()
        if calls:
            for n, call in enumerate(calls):
                call['index'] = n
            self.send_bytes(event({'choices': [{'delta': {'tool_calls': calls}, 'finish_reason': 'tool_calls'}]}))
        else:
            self.send_bytes(event(delta('Finished.')))
        self.send_bytes(b'data: [DONE]\n\n')


def results(server, count):
    messages = server.requests[-1]['messages']
    start = max(i for i, m in enumerate(messages) if m['role'] == 'user')
    items = [m['content'] for m in messages[start:] if m['role'] == 'tool']
    assert len(items) == count
    return items


def check_search(binary, root, config, server, flags):
    terminal = Terminal(binary, root, config, flags=flags + ('--plain', '--max-tool-calls', '9'))
    try:
        terminal.expect(Terminal.prompt)
        previous = len(server.requests)
        listing = terminal.command('/tools')
        assert b'ls find grep' in listing and b'per turn: 9' in listing and b'searches: ask' in listing
        assert len(server.requests) == previous
        terminal.send('deny')
        assert b'send up to 200 paths' in terminal.expect(APPROVE)
        terminal.send('n')
        assert b'[denied] ls' in terminal.expect(Terminal.prompt)
        assert results(server, 1)[0].startswith('Denied')
        terminal.send('explore')
        assert b'[a]' in terminal.expect(APPROVE)
        terminal.send('a')
        output = terminal.expect(Terminal.prompt)
        assert b'[auto-read] find' in output and b'[auto-read] grep' in output and b'[ok] grep' in output
        assert b'PRIVATE_MATCH' not in output and b'\x1b' not in output
        assert b'searches: auto' in terminal.command('/tools')
        listing, found, lines, single, missing, page = results(server, 6)
        assert listing.splitlines()[:-1] == ['src/a.cpp', 'src/b.cpp', 'src/lib/'], listing
        assert found.splitlines()[:-1] == ['src/a.cpp', 'src/b.cpp', 'src/lib/c.cpp'], found
        assert lines.splitlines()[:-1] == ['src/a.cpp:2:PRIVATE_MATCH a.*b', 'src/lib/c.cpp:3:a.*b a.*b'], lines
        assert single.startswith('src/lib/c.cpp:3:a.*b a.*b\n') and missing == '[0 matches]'
        assert page.startswith('header\nPRIVATE_MATCH')
        assert b'Finished.' in terminal.command('unsafe')
        unsafe = results(server, 9)
        assert all(item.startswith('Error:') for item in unsafe), unsafe
        assert b'Finished.' in terminal.command('limits')
        limited, huge, binary_data, long_line, no_shell, root_listing = results(server, 6)
        assert limited.startswith('src/a.cpp\n') and 'truncated' in limited and 'b.cpp' not in limited
        assert 'huge:1:[long line truncated]' in huge and 'skipped' in binary_data and 'truncated' in long_line
        assert b'Finished.' in terminal.command('large')
        large, recursive, regex = results(server, 3)
        assert 'large.log:3:UVM_ERROR' in large and '  2- before' in large and '  4- after' in large
        assert 'UVM_ERROR' not in recursive and 'skipped' in recursive and 'skipped' in regex
        assert no_shell == '[0 matches]' and not os.path.exists(os.path.join(root, 'unwanted'))
        assert 'src/' in root_listing and 'escape' not in root_listing
        assert 'OUTSIDE' not in json.dumps(server.requests) and 'HIDDEN' not in json.dumps(server.requests)
        assert b'Finished.' in terminal.command('nine')
        assert len(results(server, 9)) == 9
        before = len(server.requests)
        output = terminal.command('over-budget')
        assert b'Tool call limit exceeded' in output and len(server.requests) == before + 2
        assert output.count(b'[ok] ls') == 8 and b'Task paused' in output
        assert b'Pending task cleared' in terminal.command('/discard')
        assert b'Finished.' in terminal.command('deny')
        terminal.command('/clear')
        assert b'searches: ask' in terminal.command('/tools')
    finally:
        terminal.close()


def check_review(binary, config, server, color):
    chat = Chat(binary, config, color=color)
    try:
        chat.ready()
        before = len(server.requests)
        assert b'ls find grep' in chat.enter(b'/to\t') and len(server.requests) == before
        chat.write(b'review\r')
        chat.expect(END)
        assert b'[a]' in chat.expect(APPROVE)
        chat.write(b'a\r')
        preview = chat.expect(APPROVE)
        assert b'@@ -1,3 +1,3 @@' in preview and b'- before' in preview and b'+ after\\x1b[2J' in preview
        assert b'\x1b[2J' not in preview and preview.count(b'  unchanged') == 2
        assert (b'\x1b[31m- before' in preview) == color and (b'\x1b[32m+ after' in preview) == color
        chat.write(b'n\r')
        assert b'not sandboxed' in chat.expect(APPROVE)
        chat.write(b'n\r')
        assert b'[denied]' in chat.ready()
        assert not os.path.exists(os.path.join(config, 'unapproved'))
        with open(os.path.join(config, 'review.txt'), 'rb') as original:
            assert b'before' in original.read()
        chat.write(b'\x04')
        chat.exited(0)
    finally:
        chat.close()


def main():
    binary = os.path.abspath(sys.argv[1])
    tmp = tempfile.mkdtemp(prefix='pi98-search-')
    root, config = os.path.join(tmp, 'project'), os.path.join(tmp, 'config')
    os.makedirs(os.path.join(root, 'src', 'lib'))
    os.makedirs(os.path.join(root, 'src', '.hidden'))
    os.mkdir(config)
    server = Server(('127.0.0.1', 0), SearchEndpoint)
    server.requests = []
    ls = ('ls', {'path': './src/'})
    grep = ('grep', {'pattern': 'a.*b', 'path': 'src'})
    server.cases = {
        'deny': [[ls]],
        'explore': [[ls, ('find', {'pattern': '?.cpp'}), grep],
                    [('grep', {'pattern': 'a.*b', 'path': 'src/lib/c.cpp'}),
                     ('grep', {'pattern': 'A.*B', 'path': 'src'}), ('read', {'path': 'src/a.cpp'})]],
        'unsafe': [[('ls', {'path': 'src/.hidden'}), ('ls', {'path': '../'}), ('ls', {'path': '/'}),
                    ('ls', {'path': 'escape'}), ('grep', {'path': 'src/link', 'pattern': 'OUT'}),
                    ('find', {'pattern': 'src/*'}), ('grep', {'pattern': ''}), ('ls', {'limit': 0}), ('ls', {'directory': 'src'})]],
        'limits': [[('find', {'pattern': '*.cpp', 'limit': 1}), ('grep', {'path': 'huge', 'pattern': 'x'}),
                    ('grep', {'path': 'binary', 'pattern': 'x'}), ('grep', {'path': 'long', 'pattern': 'x'}),
                    ('grep', {'path': 'src', 'pattern': '$(touch unwanted)'}), ('ls', {})]],
        'large': [[('grep', {'path': 'large.log', 'pattern': 'uvm_error', 'ignoreCase': True, 'context': 1}),
                   ('grep', {'path': '.', 'include': '*.log', 'pattern': 'UVM_ERROR'}),
                   ('grep', {'path': 'large.log', 'regex': True, 'pattern': 'UVM_ERROR'})]],
        'nine': [[ls] * 9], 'over-budget': [[ls] * 8, [ls] * 2],
        'review': [[('ls', {}), ('edit', {'path': 'review.txt', 'oldText': 'before', 'newText': 'after\x1b[2J'}),
                    ('bash', {'command': 'touch unapproved'})]],
    }
    worker = threading.Thread(target=server.serve_forever)
    worker.daemon = True
    worker.start()
    try:
        saved_json(os.path.join(config, 'models.json'), {'providers': {'fixture': {
            'api': 'openai-completions', 'models': [{'id': 'demo'}],
            'baseUrl': 'http://127.0.0.1:%d/v1' % server.server_port}}})
        with open(os.path.join(config, 'review.txt'), 'wb') as output:
            output.write(b'unchanged\nbefore\nunchanged\n')
        for name, text in [('src/a.cpp', b'header\nPRIVATE_MATCH a.*b\n'), ('src/b.cpp', b'axxb\n'),
                           ('src/lib/c.cpp', b'header\n\na.*b a.*b'), ('src/.hidden/h.cpp', b'HIDDEN a.*b'),
                           ('../outside', b'OUTSIDE a.*b'), ('long', b'x' * 40000),
                           ('large.log', b'x' * 1100000 + b'\nbefore\nUVM_ERROR\nafter'),
                           ('huge', b'x' * 1048577), ('binary', b'x\x00')]:
            with open(os.path.join(root, name), 'wb') as output:
                output.write(text)
        os.symlink(tmp, os.path.join(root, 'escape'))
        os.symlink('../../outside', os.path.join(root, 'src', 'link'))
        os.link(os.path.join(tmp, 'outside'), os.path.join(root, 'src', 'hard'))
        os.mkfifo(os.path.join(root, 'src', 'pipe'))
        for flags in ((), ('--no-stream',)):
            check_search(binary, root, config, server, flags)
        for color in (True, False):
            check_review(binary, config, server, color)
    finally:
        server.shutdown()
        server.server_close()
        worker.join()
        shutil.rmtree(tmp)
    print('Native search, permissions, tool budgets and diff review tests passed')


if __name__ == '__main__':
    main()
