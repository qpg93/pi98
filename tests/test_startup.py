"""Check the chat-only guide and draft-preserving Ctrl-O (Python 2/3)."""
from __future__ import print_function
import os
import shutil
import subprocess
import sys
import tempfile
import threading
from test_model import Terminal, saved_json
from test_stream import Server, Endpoint
from test_terminal import Chat


def exercise(binary, root, server):
    skills = os.path.join(root, 'skills')
    for name in ('beta', 'alpha'):
        os.makedirs(os.path.join(skills, name))
        with open(os.path.join(skills, name, 'SKILL.md'), 'w') as skill:
            skill.write('---\nname: %s\ndescription: PRIVATE_DESCRIPTION\n---\nPRIVATE_SKILL\n' % name)
    with open(os.path.join(root, 'AGENTS.md'), 'w') as context:
        context.write('PRIVATE_PROJECT')
    chat = Chat(binary, root, flags=('--read-only', '--no-session'))
    try:
        out = chat.ready()
        for label in (b'Pi98 v', b'fixture / demo', b'Ctrl-O', b'[Skills]', b'alpha, beta', b'read-only', b'sessions off'):
            assert label in out, (label, out)
        assert b'PRIVATE_' not in out and not server.requests
        assert b'\x1b[1;36m######   ##' in out and b'\x1b[1;33m #####    ##### ' in out
        chat.write(b'draft\x0f')
        out = chat.expect(b'\x1b[1A\x1b[7C')
        assert b'[Resources]' in out and b'2 discovered' in out and b'draft' in out
        assert b'PRIVATE_' not in out and not server.requests
        chat.resize(6, 34)
        chat.expect(b'/startup full')
        chat.resize(24, 90)
        chat.expect(b'[Shortcuts]')
        chat.expect(b'\x1b[1A\x1b[7C')
        chat.write(b'\x0f')
        out = chat.expect(b'\x1b[1A\x1b[7C')
        assert b'draft' in out and b'[Resources]' not in out
        chat.write(b' intact\r')
        chat.expect(b'Approve this action? [y/N]: ')
        chat.write(b'n\r')
        chat.ready()
        assert server.requests[-1]['messages'] == [{'role': 'user', 'content': 'draft intact'}]
        out = chat.enter(b'/sta\t')
        assert b'/skill:alpha' in out and b'PRIVATE_' not in out and len(server.requests) == 1
    finally:
        chat.close()
    for cols in (40, 80):
        chat = Chat(binary, root, color=False, cols=cols)
        try:
            banner = chat.ready().split(b'\x1b')[0]
            assert all(byte < 128 for byte in bytearray(banner))
            if cols == 40:
                assert b'[ Pi98 ] v' in banner and b'######' not in banner
            else:
                assert b'######   ##   #####    ##### ' in banner and b'Ctrl-O more' in banner
        finally:
            chat.close()
    for flags in (('--plain',), ('--no-banner', '--plain')):
        app = Terminal(binary, root, root, flags=flags)
        try:
            out = app.expect(Terminal.prompt)
            assert b'\x1b' not in out and b'Ctrl-O' not in out and b'sessions on' in out
            assert (b'[Skills]' in out) == ('--no-banner' not in flags)
            assert b'/skill:beta' in app.command('/startup')
        finally:
            app.close()
    proc = subprocess.Popen([binary, '--agent-dir', root, 'hello'], stdin=subprocess.PIPE,
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, cwd=root)
    stdout, stderr = proc.communicate(b'')
    assert proc.returncode == 0 and stdout == b'Default streamed reply\n'
    assert b'Pi98 v' not in stderr and b'[Skills]' not in stderr
    saved_json(os.path.join(root, 'settings.json'), {'skills': 1})
    app = Terminal(binary, root, root, flags=('--plain',))
    try:
        assert b'Not scanned' in app.expect(Terminal.prompt)
        assert b'skills must be' in app.command('/skills')
    finally:
        app.close()


def main():
    root = tempfile.mkdtemp(prefix='pi98-banner-')
    server = Server(('127.0.0.1', 0), Endpoint)
    server.requests = []
    worker = threading.Thread(target=server.serve_forever)
    worker.daemon = True
    worker.start()
    old = os.environ.get('HOME')
    try:
        os.environ['HOME'] = root
        saved_json(os.path.join(root, 'models.json'), {'providers': {'fixture': {
            'api': 'openai-completions', 'models': [{'id': 'demo'}],
            'baseUrl': 'http://127.0.0.1:%d/v1' % server.server_port}}})
        exercise(os.path.abspath(sys.argv[1]), root, server)
    finally:
        if old is None:
            os.environ.pop('HOME', None)
        else:
            os.environ['HOME'] = old
        server.shutdown()
        server.server_close()
        worker.join()
        shutil.rmtree(root)
    print('Startup guide, resource privacy, Ctrl-O draft and plain fallback tests passed')


if __name__ == '__main__':
    main()
