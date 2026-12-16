"""EL6-style locale, CJK and non-UTF-8 terminal boundaries (Python 2/3)."""
from __future__ import print_function
import glob
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
from test_model import Terminal, saved_json
from test_stream import Server, Endpoint, event
from test_terminal import Chat, utf8_locale


SAMPLE = u'\u4e2d\u6587'
EXTRA = u'\u2603'


class Echo(Endpoint):
    def do_POST(self):
        req = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        self.server.requests.append(req)
        self.send_response(200)
        self.send_header('Content-Type', 'text/event-stream' if req['stream'] else 'application/json')
        self.end_headers()
        if req['stream']:
            for char in SAMPLE + EXTRA:
                data = event({'choices': [{'delta': {'content': char}}]})
                pos = data.find(char.encode('utf-8')) + 1
                self.send_bytes(data[:pos])
                self.send_bytes(data[pos:])
            self.send_bytes(b'data: [DONE]\n\n')
        else:
            answer = {'content': SAMPLE + EXTRA}
            self.send_bytes(json.dumps({'choices': [{'message': answer}]}).encode('ascii'))


def exercise(binary, root, server):
    env = dict(os.environ, LC_ALL='C', HOME=root)
    diagnostic = subprocess.check_output([binary, '--check-terminal'], env=env)
    assert b'ASCII escapes' in diagnostic and not server.requests
    utf8 = utf8_locale()
    cases = [('C', (), 'ascii'), (utf8, ('--ascii',), 'ascii'), (utf8, (), 'utf-8')]
    for coding in ('GBK', 'GB2312', 'GB18030'):
        cases.append(('C', ('--terminal-encoding', coding), coding))
    locales = subprocess.check_output(['locale', '-a']).decode('ascii', 'ignore').splitlines()
    for name in locales:
        if name.lower() in ('zh_cn.gbk', 'zh_cn.gb2312', 'zh_cn.gb18030', 'zh_cn.utf8'):
            cases.append((name, (), name.split('.')[1]))
    old = os.environ.get('LC_ALL')
    try:
        for index, (loc, flags, coding) in enumerate(cases):
            os.environ['LC_ALL'] = loc
            args = ('--plain', '--no-tools') + flags + (('--no-stream',) if index % 2 else ())
            app = Terminal(binary, root, root, flags=args)
            try:
                app.expect(Terminal.prompt)
                before = len(server.requests)
                os.write(app.master, b'broken\xff\n')
                assert b'prompt not sent' in app.expect(Terminal.prompt)
                assert len(server.requests) == before
                raw = SAMPLE.encode(coding if coding != 'ascii' else 'utf-8')
                os.write(app.master, raw + b'\n')
                reply = app.expect(Terminal.prompt)
                expected = b''
                for char in SAMPLE + EXTRA:
                    try:
                        expected += char.encode(coding)
                    except UnicodeEncodeError:
                        expected += ('\\u%04X' % ord(char)).encode('ascii')
                assert expected in reply, (loc, coding, expected, reply)
                assert server.requests[-1]['messages'][-1]['content'] == SAMPLE
                assert b'Editor:' not in reply
            finally:
                app.close()
    finally:
        if old is None:
            os.environ.pop('LC_ALL', None)
        else:
            os.environ['LC_ALL'] = old
    files = glob.glob(os.path.join(root, '.pi98-sessions', '*', '*.json'))
    assert len(files) == len(cases)
    for path in files:
        with open(path, 'rb') as saved:
            data = json.loads(saved.read().decode('utf-8'))
            assert data['turns'][0] == {'user': SAMPLE, 'assistant': SAMPLE + EXTRA}
    chat = Chat(binary, root)
    try:
        chat.ready()
        before = len(server.requests)
        chat.write(b'incomplete\xe4\r')
        chat.expect(b'Invalid UTF-8')
        assert len(server.requests) == before
        assert SAMPLE.encode('utf-8') in chat.enter(b'\x03' + SAMPLE.encode('utf-8'))
    finally:
        chat.close()
    proc = subprocess.Popen([binary, '--agent-dir', root, '--terminal-encoding', 'GBK', '--ascii'],
                            env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    out, err = proc.communicate(SAMPLE.encode('utf-8'))
    assert proc.returncode == 0 and out == (SAMPLE + EXTRA + '\n').encode('utf-8'), err
    print('Terminal encoding, invalid input, UTF-8 pipe and session tests passed (%d cases)' % len(cases))


def main():
    root = tempfile.mkdtemp(prefix='pi98-encoding-')
    server = Server(('127.0.0.1', 0), Echo)
    server.requests = []
    worker = threading.Thread(target=server.serve_forever)
    worker.daemon = True
    worker.start()
    try:
        saved_json(os.path.join(root, 'models.json'), {'providers': {'fixture': {
            'api': 'openai-completions', 'models': [{'id': 'demo'}],
            'baseUrl': 'http://127.0.0.1:%d/v1' % server.server_port}}})
        exercise(os.path.abspath(sys.argv[1]), root, server)
    finally:
        server.shutdown()
        server.server_close()
        worker.join()
        shutil.rmtree(root)


if __name__ == '__main__':
    main()
