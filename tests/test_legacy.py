"""Old curl uploads, plain input boundaries and literal examples (Python 2/3)."""
from __future__ import print_function
import json
import os
import shutil
import subprocess
import sys
import tempfile
import termios
import threading
import time
from test_model import Terminal, saved_json
from test_stream import Server, Endpoint, event, delta
from test_terminal import Chat, END, editor_keys


class Upload(Endpoint):
    def do_POST(self):
        start = time.time()
        data = self.rfile.read(int(self.headers['Content-Length']))
        self.server.uploads.append((self.headers.get('Expect'), time.time() - start, len(data)))
        req = json.loads(data)
        self.server.requests.append(req)
        self.send_response(200)
        self.send_header('Content-Type', 'text/event-stream' if req['stream'] else 'application/json')
        self.end_headers()
        if req['stream']:
            self.send_bytes(event(delta('Done.')) + b'data: [DONE]\n\n')
        else:
            self.send_bytes(b'{"choices":[{"message":{"content":"Done."}}]}')


def exercise(binary, root, server):
    with open(os.path.join(root, 'sample'), 'wb') as f:
        f.write(b'ATTACHED')
    for mode in ('--stream', '--no-stream'):
        app = Terminal(binary, root, root, flags=('--plain', mode, '--no-session'))
        try:
            app.expect(app.prompt)
            attrs = termios.tcgetattr(app.master)
            attrs[3] &= ~termios.ECHO
            termios.tcsetattr(app.master, termios.TCSANOW, attrs)
            before = len(server.requests)
            for n in (4095, 4096, 8192):
                assert b'prompt not sent' in app.command('x' * n)
            for line in ('/tools ', '/logg find PRIVATE', '/help extra', '/usage\t', '/bad @sample'):
                assert b'Done.' not in app.command(line)
            assert len(server.requests) == before
            exact = 'x' * 4090 + 'tail'
            assert b'Done.' in app.command(exact)
            assert server.requests[-1]['messages'][-1]['content'] == exact
            assert server.uploads[-1][0] is None and server.uploads[-1][2] > 4096
        finally:
            app.close()
        proc = subprocess.Popen([binary, '--agent-dir', root, '--plain', mode], cwd=root,
                                stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        out, err = proc.communicate(b'q' * 8192)
        assert proc.returncode == 0 and b'Done.' in out, err
        assert server.requests[-1]['messages'][-1]['content'] == 'q' * 8192
        chat = Chat(binary, root, flags=('--no-session', mode))
        try:
            chat.ready()
            before = len(server.requests)
            assert b'single-line' in chat.enter(b'/help\nprivate') and len(server.requests) == before
            code = (b'always @(posedge clk) q <= d;\nalways @* y = x;\n```python\n@staticmethod\n'
                    b'@sample\n```\n~~~~\n~~~\n@sample\n~~~~\nmail u@host @@sample @@staticmethod\n')
            assert b'Done.' in chat.enter(b'\x1b[200~' + code + b'\x1b[201~')
            assert server.requests[-1]['messages'][-1]['content'] == code.replace(b'@@', b'@').decode('ascii')
            chat.write(b'```\n@unknown\n```\nreview @sample\r')
            chat.expect(END)
            assert b'sample' in chat.expect(b'Approve this action? [y/N]: ')
            chat.write(b'y\r')
            chat.ready()
            assert server.requests[-1]['messages'][-1]['content'].count('ATTACHED') == 1
        finally:
            chat.close()
    assert not any(item[0] for item in server.uploads)
    print('Legacy transport and input tests passed (%d uploads, max header-to-body wait %.3fs)' %
          (len(server.uploads), max(item[1] for item in server.uploads)))


def diagnostics(binary, root, server):
    approve = b'Approve this action? [y/N]: '
    for mode in ('--stream', '--no-stream'):
        app = Terminal(binary, root, root, flags=('--plain', mode, '--no-session'))
        try:
            app.expect(app.prompt)
            before = len(server.requests)
            cmd = (r"printf ' UVM_ERROR : 0\r\nUVM_FATAL :    0\n'; "
                   r"for n in {1..60}; do echo 'UVM_ERROR duplicate'; done; "
                   r"printf 'xmelab: *E,CUVMUR instance\nERROR: [Synth 8-439] module\nUVM_FATAL @sample\033[2J\n'; "
                   r"for n in {1..55}; do echo Error: warning-$n; done")
            app.send('/build start ' + cmd)
            app.expect(approve)
            app.command('y')
            for _ in range(100):
                if b'Build log #' in app.command('/build'):
                    break
                time.sleep(0.05)
            lines = app.command('/errors')
            assert b' : 0' not in lines and b' :    0' not in lines
            assert lines.index(b'#1:65 | UVM_FATAL') < lines.index(b'#1:3 | UVM_ERROR duplicate [x60]')
            assert b'*E,CUVMUR' in lines and b'ERROR: [Synth' in lines and b'More diagnostics' in lines
            assert b'No matching' in app.command('/errors send 2')
            assert b'Usage:' in app.command('/errors send bad')
            app.send('/errors send')
            preview = app.expect(approve)
            assert b'[x60]' in preview and b'UVM_FATAL' in preview and b'\x1b[2J' not in preview
            app.command('n')
            assert len(server.requests) == before
            app.send('/errors #1 send 65')
            preview = app.expect(approve)
            assert b'@sample\\x1b[2J' in preview and b'duplicate' not in preview
            assert b'Done.' in app.command('y')
            req = server.requests[-1]
            text = req['messages'][-1]['content']
            assert 'tools' not in req and '#1:65 | UVM_FATAL @sample' in text and 'ATTACHED' not in text
            assert 'duplicate' not in text and text.encode().replace(b'\n', b'\r\n') in preview
            app.send('/log #1 send around 64 1')
            preview = app.expect(approve)
            assert b'#1:63 |' in preview and b'#1:65 |' in preview and b'#1:66 |' not in preview
            assert b'Done.' in app.command('y')
            assert 'tools' not in server.requests[-1] and len(server.requests) == before + 2
        finally:
            app.close()


def main():
    root = tempfile.mkdtemp(prefix='pi98-legacy-input-')
    server = Server(('127.0.0.1', 0), Upload)
    server.requests, server.uploads = [], []
    worker = threading.Thread(target=server.serve_forever)
    worker.daemon = True
    worker.start()
    try:
        saved_json(os.path.join(root, 'models.json'), {'providers': {'fixture': {
            'api': 'openai-completions', 'models': [{'id': 'demo'}],
            'baseUrl': 'http://127.0.0.1:%d/v1' % server.server_port}}})
        exercise(os.path.abspath(sys.argv[1]), root, server)
        editor_keys(os.path.abspath(sys.argv[1]), root, server)
        diagnostics(os.path.abspath(sys.argv[1]), root, server)
    finally:
        server.shutdown()
        server.server_close()
        worker.join()
        shutil.rmtree(root)


if __name__ == '__main__':
    main()
