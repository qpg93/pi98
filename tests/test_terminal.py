"""Check the inline editor through a real PTY and loopback curl (Python 2 or 3)."""

from __future__ import print_function

import errno
import fcntl
import locale
import os
import select
import signal
import struct
import subprocess
import sys
import tempfile
import termios
import threading
import time
import shutil

from test_model import Terminal, saved_json
from test_stream import Server, Endpoint


BEGIN = b'\x1b[?2004h'
END = b'\x1b[?2004l'
READY = b'\x1b[1A\x1b[2C'


def utf8_locale():
    for name in ('C.UTF-8', 'en_US.UTF-8', ''):
        try:
            selected = locale.setlocale(locale.LC_CTYPE, name)
            if locale.nl_langinfo(locale.CODESET) == 'UTF-8':
                return selected
        except locale.Error:
            pass
    raise AssertionError('A UTF-8 locale is required for the inline editor test')


class DelayedEndpoint(Endpoint):
    def do_POST(self):
        if not self.server.start_reply.wait(6):
            return
        Endpoint.do_POST(self)


class Chat(Terminal):
    def __init__(self, binary, root, flags=(), term='xterm-256color', color=True, cols=90):
        self.master, self.slave = os.openpty()
        self.resize(24, cols)
        self.saved = termios.tcgetattr(self.slave)
        self.buffer = b''
        env = dict(os.environ, TERM=term, LC_ALL=utf8_locale())
        if color:
            env.pop('NO_COLOR', None)
        else:
            env['NO_COLOR'] = '1'
        self.child = subprocess.Popen([binary, '--agent-dir', root] + list(flags), cwd=root, env=env,
                                      stdin=self.slave, stdout=self.slave, stderr=self.slave, close_fds=True)

    def resize(self, rows, cols):
        fcntl.ioctl(self.slave, termios.TIOCSWINSZ, struct.pack('HHHH', rows, cols, 0, 0))

    def write(self, data):
        os.write(self.master, data)

    def ready(self):
        prefix = self.expect(BEGIN)
        frame = self.expect(READY)
        assert b'\x1b[?1049h' not in prefix + frame and b'\x1b[2J' not in prefix + frame
        assert not termios.tcgetattr(self.slave)[3] & (termios.ICANON | termios.ECHO)
        return prefix + frame

    def enter(self, keys):
        self.write(keys + b'\r')
        self.expect(END)
        return self.ready()

    def exited(self, expected):
        for _ in range(80):
            if self.child.poll() is not None:
                break
            time.sleep(0.05)
        assert self.child.poll() == expected
        assert termios.tcgetattr(self.slave) == self.saved

    def close(self):
        if self.child.poll() is None:
            self.child.kill()
        self.child.wait()
        os.close(self.slave)
        os.close(self.master)


def check_help(binary):
    for width in (40, 60, 80, 120):
        master, slave = os.openpty()
        try:
            fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', 24, width, 0, 0))
            child = subprocess.Popen([binary, '--help'], stdout=slave, close_fds=True)
            os.close(slave)
            slave = None
            output = b''
            while select.select([master], [], [], 3)[0]:
                try:
                    chunk = os.read(master, 4096)
                except OSError as error:
                    if error.errno == errno.EIO:
                        break
                    raise
                if not chunk:
                    break
                output += chunk
            assert child.wait() == 0
            lines = output.splitlines()
            labels = [i for i, line in enumerate(lines) if line.startswith(b'  -')]
            assert len(labels) >= 20 and all(lines[i + 1].startswith(b'      ') for i in labels)
            assert max(map(len, lines)) <= min(78, width - 1)
        finally:
            os.close(master)
            if slave is not None:
                os.close(slave)


def exercise(binary, root, server):
    check_help(binary)
    chat = Chat(binary, root)
    try:
        frame = chat.ready()
        assert b'fixture / demo' in frame and b'stream | tools: on | reads: ask' in frame
        assert b'\x1b[1;36m' in frame and b'/help' in frame
        assert b'Ctrl-J' in chat.enter(b'/he\t') and not server.requests
        scalar = u'\u754c'.encode('utf-8')
        chat.write(scalar[:1])
        chat.expect(READY)
        chat.write(scalar[1:])
        assert scalar in chat.expect(b'\x1b[1A\x1b[4C')
        chat.write(b'X\x1b[D\x7f' + scalar + b'\x1b[3~!\r')
        chat.expect(END)
        chat.expect(b' Waiting')
        server.start_reply.set()
        reply = chat.ready()
        assert b'\r\x1b[K' in reply and b'Assistant' in reply and reply.count(b'Default streamed reply') == 1
        assert server.requests[-1]['messages'][-1]['content'] == u'\u754c!'
        chat.enter(b'\x1b[A\x1b[H\x1b[C\x1b[3~\x1b[F?')
        assert server.requests[-1]['messages'][-1]['content'] == u'\u754c?'
        chat.enter(b'draft\x1b[A\x1b[B\nnext')
        assert server.requests[-1]['messages'][-1]['content'] == 'draft\nnext'
        before = len(server.requests)
        chat.write(b'\x1b[200~first\r\nyes\r/quit\x1b[20')
        chat.expect(b'Pasting...')
        chat.write(b'1~')
        chat.expect(b'Pasted - Enter to send')
        assert len(server.requests) == before
        chat.resize(6, 18)
        chat.expect(b'-- fixture / demo\x1b[0m')
        chat.resize(24, 90)
        chat.expect(b'Pasted - Enter to send')
        chat.enter(b'')
        assert server.requests[-1]['messages'][-1]['content'] == 'first\nyes\n/quit'
        chat.write(b'\x1b[200~unsafe\x1b[2J\x1b[201~')
        assert b'\x1b[2J' not in chat.expect(b'Paste rejected')
        chat.enter(b'unused\x03clean')
        assert server.requests[-1]['messages'][-1]['content'] == 'clean'
        chat.enter(b'/clear')
        chat.enter(b'\x1b[Anew')
        assert server.requests[-1]['messages'] == [{'role': 'user', 'content': 'new'}]
        chat.write(b'agent-read\ryes\r')
        chat.expect(END)
        chat.expect(b'Approve this action? [y/N]: ')
        assert termios.tcgetattr(chat.slave) == chat.saved
        chat.write(b'a\r')
        assert b'reads: auto' in chat.ready()
        assert server.requests[-1]['messages'][-1]['content'] == 'fixture data'
        assert b'reads: ask' in chat.enter(b'/model demo')
        chat.enter(b'\x1b[Aafter-selection')
        assert server.requests[-1]['messages'][-1]['content'] == 'after-selection'
        chat.write(b'cancel\r')
        chat.expect(b'Cancellable partial.')
        os.kill(chat.child.pid, signal.SIGINT)
        assert b'Request cancelled' in chat.ready()
        server.allow_cancel_finish['cancel'].set()
        chat.write(b'\x1a')
        chat.expect(END)
        assert termios.tcgetattr(chat.slave) == chat.saved
        for _ in range(60):
            pid, status = os.waitpid(chat.child.pid, os.WNOHANG | os.WUNTRACED)
            if pid:
                break
            time.sleep(0.05)
        assert pid and os.WIFSTOPPED(status)
        os.kill(chat.child.pid, signal.SIGCONT)
        chat.ready()
        chat.write(b'\x04')
        chat.expect(END)
        chat.exited(0)
    finally:
        chat.close()

    chat = Chat(binary, root, flags=('--no-tools', '--no-stream'), color=False)
    try:
        frame = chat.ready()
        assert b'buffered | tools: off' in frame and b'\x1b[1;36m' not in frame
        assert b'Buffered answer' in chat.enter(b'buffered')
        os.kill(chat.child.pid, signal.SIGTERM)
        chat.expect(END)
        chat.exited(-signal.SIGTERM)
    finally:
        chat.close()

    for flags, term in [(('--plain',), 'xterm'), ((), 'dumb')]:
        chat = Chat(binary, root, flags=flags, term=term)
        try:
            assert b'\x1b' not in chat.expect(Terminal.prompt)
            assert termios.tcgetattr(chat.slave) == chat.saved
            chat.send('/quit')
            chat.exited(0)
        finally:
            chat.close()


def editor_keys(binary, root, server):
    def last():
        return server.requests[-1]['messages'][-1]['content'].encode('utf-8')

    scalar = u'\u754c'.encode('utf-8')
    for mode in ('--stream', '--no-stream'):
        chat = Chat(binary, root, flags=(mode, '--no-session', '--no-tools'), color=False, cols=40)
        try:
            chat.ready()
            assert b'Done.' in chat.enter(b'earlier ' + scalar)
            assert b'Done.' in chat.enter(b'latest ' + scalar)
            before = len(server.requests)
            chat.write(b'\x12' + scalar + b'\x12\r')
            chat.expect(b'earlier ' + scalar)
            assert len(server.requests) == before
            chat.enter(b'!')
            assert last() == b'earlier ' + scalar + b'!'
            chat.enter(b'AB\x1b[D\x12missing\x07X')
            assert last() == b'AXB'
            chat.enter(b'\x12' + scalar + b'\x7flatest\r?')
            assert last() == b'latest ' + scalar + b'?'
            chat.enter(b'1234\n' + scalar + b'\n123\x1b[A\x1b[AX')
            assert last() == b'123X4\n' + scalar + b'\n123'
            chat.enter(b'line\nsecond\x1b[H\x1b[C\x1b[B!')
            assert last() == b'line\ns!econd'
            chat.enter(b'one ' + scalar + b' two\x1b[1;5D\x1b[1;5D-\x1b[1;5C+')
            assert last() == b'one -' + scalar + b' +two'
            before = len(server.requests)
            chat.enter(b'/us\t')
            chat.enter(b'/u\t\t')
            chat.enter(b'/u\t\x1b[Z')
            assert len(server.requests) == before
            for paste in (b'row\n' * 8 + b'end', scalar * 400):
                chat.write(b'prefix \x1b[200~' + paste + b'\x1b[201~')
                chat.expect(b'[Pasted ')
                chat.write(b'\x10')
                chat.expect(b'end' if paste.endswith(b'end') else scalar * 4)
                chat.write(b'\x10')
                chat.expect(b'[Pasted ')
                assert len(server.requests) == before
                chat.enter(b'')
                assert last() == b'prefix ' + paste
                before += 1
            chat.enter(b'/clear')
            chat.enter(b'\x12fresh')
            assert last() == b'fresh'
        finally:
            chat.close()


def main():
    root = tempfile.mkdtemp(prefix='pi98-ui-')
    server = Server(('127.0.0.1', 0), DelayedEndpoint)
    server.start_reply = threading.Event()
    server.requests = []
    server.allow_cancel_finish = {'cancel': threading.Event()}
    worker = threading.Thread(target=server.serve_forever)
    worker.daemon = True
    worker.start()
    try:
        saved_json(os.path.join(root, 'models.json'), {'providers': {'fixture': {
            'api': 'openai-completions', 'models': [{'id': 'demo'}],
            'baseUrl': 'http://127.0.0.1:%d/v1' % server.server_port}}})
        with open(os.path.join(root, 'first.txt'), 'w') as sample:
            sample.write('fixture data')
        exercise(os.path.abspath(sys.argv[1]), root, server)
    finally:
        server.allow_cancel_finish['cancel'].set()
        server.shutdown()
        server.server_close()
        worker.join()
        shutil.rmtree(root)
    print('Inline editing, paste, tool approvals, resize and terminal restoration tests passed')


if __name__ == '__main__':
    main()
