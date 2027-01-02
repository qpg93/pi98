"""Offline project-context, Git and reference tests on a PTY (Python 2/3)."""

from __future__ import print_function

import glob
import os
import shutil
import sys
import tempfile
import threading

from test_model import saved_json
from test_stream import Endpoint, Server
from test_terminal import Chat, END


APPROVE = b'Approve this action? [y/N]: '


def check(binary, root, server):
    def put(path, content):
        with open(os.path.join(root, path), 'wb') as output:
            output.write(content)

    def last():
        return server.requests[-1]['messages'][-1]['content']

    for folder in ('.git/objects', '.git/refs/heads', '.pi', 'src'):
        os.makedirs(os.path.join(root, folder))
    put('.git/HEAD', b'ref: refs/heads/sample\n')
    put('AGENTS.md', b'PROJECT_CONTENT @not-an-attachment')
    put('src/some file', b'ATTACHMENT_CONTENT')
    put('src/first', b'FIRST')
    put('src/SignalManager.cpp', b'FUZZY')
    put('src/TimingReportParser.cpp', b'SECOND_FUZZY')
    put('src/TimingReportParser.log', b'IGNORED')
    put('SignalManager.log', b'IGNORED')
    put('.pi98ignore', b'*.log\n')
    put('src/.hidden', b'SECRET')
    put('bad', b'\0')
    put('huge', b'x' * 65537)
    put('src/LargeTraceFile.txt', b'padding\n' * 10000 + b'TAIL_MARKER\n')
    os.symlink('src', os.path.join(root, 'link'))
    os.link(os.path.join(root, 'bad'), os.path.join(root, 'alias'))
    os.mkfifo(os.path.join(root, 'fifo'))
    put('binary', b'\xff')
    settings = os.path.join(root, '.pi', 'pi98.json')
    saved_json(settings, {'maxToolCalls': 4})
    chat = Chat(binary, root, flags=('--max-tool-calls', '2'))
    try:
        assert b'git:sample' in chat.ready()
        assert b'per turn: 2' in chat.enter(b'/tools')
        assert b'No matching sessions' in chat.enter(b'/ses\t')
        assert b'No recorded' in chat.enter(b'/cha\t')
        assert b'No recent Bash log' in chat.enter(b'/lo\t')
        assert b'No file change' in chat.enter(b'/un\t')
        assert b'No completed' in chat.enter(b'/fo\t')
        assert b'No completed' in chat.enter(b'/rena\t Test')
        assert b'No completed' in chat.enter(b'/ex\t notes.md')
        chat.resize(24, 46)
        help_text = chat.enter(b'/help')
        assert b'/git\r\n      Review' in help_text
        for line in help_text.splitlines():
            if line.startswith(b'      '):
                assert len(line) < 46, line
        chat.resize(24, 90)
        assert not server.requests
        if os.access('/usr/bin/git', os.X_OK):
            chat.write(b'/gi\t\r')
            chat.expect(END)
            assert b'--porcelain' in chat.expect(APPROVE)
            chat.write(b'n\r')
            assert b'not checked' in chat.ready()
            chat.write(b'/git\r')
            chat.expect(APPROVE)
            chat.write(b'y\r')
            assert b'git:sample changes' in chat.ready()
        else:
            assert b'unavailable' in chat.enter(b'/git')
        assert not server.requests
        chat.write(b'review @sr\tsom\t\r')
        chat.expect(END)
        assert b'src/some file' in chat.expect(APPROVE)
        chat.write(b'n\r')
        assert b'prompt not sent' in chat.ready() and not server.requests
        chat.write(b'review @src/som\t\r')
        assert b'src/some file' in chat.expect(APPROVE)
        chat.write(b'a\r')
        assert b'Include AGENTS.md' in chat.expect(APPROVE)
        chat.write(b'y\r')
        chat.ready()
        assert last().startswith('review @"src/some file"')
        assert 'ATTACHMENT_CONTENT' in last() and 'PROJECT_CONTENT' in last()
        assert server.requests[-1]['messages'][0]['role'] == 'user'
        chat.enter(b'check @sgnmgr\t')
        assert last().startswith('check @src/SignalManager.cpp') and 'FUZZY' in last() and 'IGNORED' not in last()
        chat.enter(b'check @tmrppsr\t')
        assert last().startswith('check @src/TimingReportParser.cpp') and 'SECOND_FUZZY' in last()
        for prefix in (b'src/LargeTr', b'lrgtrcfl'):
            chat.enter(b'check @' + prefix + b'\t#L10001')
            assert last().startswith('check @src/LargeTraceFile.txt#L10001')
            assert 'TAIL_MARKER' in last() and 'padding' not in last()
        put('src/Select 01.sv', b'FIRST_CHOICE')
        put('src/Select 02.sv', b'SECOND_CHOICE')
        chat.enter(b'pick @src/Sele\t\t')
        assert last().startswith('pick @"src/Select 01.sv"') and 'FIRST_CHOICE' in last()
        chat.enter(b'pick @src/Sele\t\x1b[Z')
        assert last().startswith('pick @"src/Select 02.sv"') and 'SECOND_CHOICE' in last()
        chat.enter(b'fuzzy @slctsv\t\t\t')
        assert last().startswith('fuzzy @"src/Select 02.sv"') and 'SECOND_CHOICE' in last()
        chat.enter(b'mail person@example.com')
        assert last() == 'mail person@example.com'
        name = u'\u4e2d\u6587'.encode('utf-8')
        assert name in chat.enter(b'/rename ' + name)
        assert name in chat.enter(b'/sessions')
        assert b'auto-read' in chat.enter(b'check @src/first @src/first')
        assert last().count('FIRST') == 1
        before = len(server.requests)
        for ref in (b'../other', b'/etc/passwd', b'src/.hidden', b'link/first', b'alias', b'fifo',
                    b'huge', b'binary', b'"src/some file', b'.pi/pi98.json'):
            chat.enter(b'check @' + ref)
            assert len(server.requests) == before
        chat.enter(b'/new')
        chat.write(b'plain\r')
        assert b'Include AGENTS.md' in chat.expect(APPROVE)
        chat.write(b'n\r')
        chat.ready()
        assert last() == 'plain'
    finally:
        chat.close()
    paths = glob.glob(os.path.join(root, '.pi98-sessions', '*', '*.json'))
    assert len(paths) == 2
    for path in paths:
        with open(path, 'rb') as saved:
            data = saved.read()
            assert b'PROJECT_CONTENT' not in data and b'ATTACHMENT_CONTENT' not in data
    saved_json(settings, {'agents': False, 'git': False, 'mentions': False, 'maxToolCalls': 3})
    chat = Chat(binary, root)
    try:
        assert b'git:sample' not in chat.ready()
        assert b'per turn: 3' in chat.enter(b'/tools')
        assert b'disabled' in chat.enter(b'/git')
        chat.enter(b'text @missing')
        assert last() == 'text @missing'
    finally:
        chat.close()
    os.unlink(os.path.join(root, '.pi98ignore'))
    os.symlink('src/first', os.path.join(root, '.pi98ignore'))
    chat = Chat(binary, root)
    try:
        chat.expect(b'Invalid or unsafe .pi98ignore')
        chat.exited(1)
    finally:
        chat.close()
    os.unlink(os.path.join(root, '.pi98ignore'))
    saved_json(settings, {'baseUrl': 'http://invalid.invalid'})
    for flags in (('--no-project',), ('--no-tools',)):
        chat = Chat(binary, root, flags=flags)
        try:
            assert b'git:sample' not in chat.ready()
            chat.enter(b'text @missing')
            assert last() == 'text @missing'
        finally:
            chat.close()
    for mode in ('unknown', 'link'):
        if mode == 'link':
            os.unlink(settings)
            os.symlink('../models.json', settings)
        chat = Chat(binary, root)
        try:
            chat.expect(b'Invalid or unsafe .pi/pi98.json')
            chat.exited(1)
        finally:
            chat.close()


def main():
    root = tempfile.mkdtemp(prefix='pi98-project-')
    server = Server(('127.0.0.1', 0), Endpoint)
    server.requests = []
    worker = threading.Thread(target=server.serve_forever)
    worker.daemon = True
    worker.start()
    try:
        saved_json(os.path.join(root, 'models.json'), {'providers': {'fixture': {
            'api': 'openai-completions', 'models': [{'id': 'demo'}],
            'baseUrl': 'http://127.0.0.1:%d/v1' % server.server_port}}})
        check(os.path.abspath(sys.argv[1]), root, server)
    finally:
        server.shutdown()
        server.server_close()
        worker.join()
        shutil.rmtree(root)
    print('Project settings, Git status, scoped file references and PTY completion tests passed')


if __name__ == '__main__':
    main()
