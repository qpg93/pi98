"""End-to-end coding workflow checks on a synthetic workspace and loopback API."""

import json
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import threading

from test_model import Terminal, saved_json
from test_search import APPROVE, SearchEndpoint, Server, results


class Fixture:
    def __init__(self, binary, root):
        self.binary = binary
        self.work = root / 'work'
        self.agent = root / 'agent'
        self.work.mkdir()
        self.agent.mkdir()
        self.server = Server(('127.0.0.1', 0), SearchEndpoint)
        self.server.requests = []
        self.server.cases = {}
        self.worker = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.worker.start()
        saved_json(self.agent / 'models.json', {'providers': {'test': {
            'api': 'openai-completions', 'models': [{'id': 'offline'}],
            'baseUrl': 'http://127.0.0.1:%d/v1' % self.server.server_port}}})

    def chat(self, *flags):
        term = Terminal(self.binary, self.work, self.agent, flags=('--plain',) + flags)
        term.expect(Terminal.prompt)
        return term

    def tool(self, prompt, name, **arguments):
        self.server.cases[prompt] = [[(name, arguments)]]

    def result(self):
        return results(self.server, 1)[0]

    def close(self):
        self.server.shutdown()
        self.server.server_close()
        self.worker.join()


def check_edits(f):
    source = f.work / 'large.cpp'
    gap = 'padding line\n' * 3000
    original = 'first\n' + gap + 'middle\n' + gap + 'last'
    source.write_text(original)
    source.chmod(0o750)
    edits = [{'oldText': 'last', 'newText': 'end'},
             {'oldText': 'first', 'newText': 'middle\nextra'},
             {'oldText': 'middle\n', 'newText': ''}]
    f.tool('apply', 'edit', path=source.name, edits=edits)
    term = f.chat()
    try:
        for invalid, error in [([], '1 to 64'), (edits * 22, '1 to 64'),
                               (edits + [{'oldText': 'missing', 'newText': 'x'}], 'exactly once'),
                               (edits + [{'oldText': 'irst', 'newText': 'x'}], 'overlap'),
                               ([{'oldText': 'padding', 'newText': 'x'}], 'exactly once'),
                               ([None], 'Each edit'), ([{'oldText': '', 'newText': 'x'}], 'nonempty')]:
            f.tool('bad', 'edit', path=source.name, edits=invalid)
            term.command('bad')
            assert error in f.result() and source.read_text() == original
        f.tool('mixed', 'edit', path=source.name, edits=edits, oldText='first', newText='mixed')
        term.command('mixed')
        assert 'not both' in f.result()
        term.send('apply')
        preview = term.expect(APPROVE)
        assert preview.count(b'@@ -') == 3 and len(preview) < 1024, preview
        assert b'+ extra' in preview and b'- middle' in preview and b'+ end' in preview
        assert b'No newline at end of file' in preview and b'  padding line' in preview
        term.send('n')
        term.expect(Terminal.prompt)
        assert source.read_text() == original and b'No recorded' in term.command('/changes')
        term.send('apply')
        term.expect(APPROVE)
        source.write_text('external change')
        term.send('y')
        assert b'changed after preview' in term.expect(Terminal.prompt)
        assert source.read_text() == 'external change'
        source.write_text(original)
        term.send('apply')
        term.expect(APPROVE)
        term.send('yes')
        assert b'Finished.' in term.expect(Terminal.prompt)
        assert source.read_text() == 'middle\nextra\n' + gap * 2 + 'end'
        assert source.stat().st_mode & 0o777 == 0o750
        assert not list(f.work.glob('.pi98-write-*'))
        before = len(f.server.requests)
        assert term.command('/changes').count(b'updated large.cpp') == 1
        term.command('/clear')
        assert b'No recorded' in term.command('/changes') and len(f.server.requests) == before
        schema = next(t['function'] for t in f.server.requests[-1]['tools'] if t['function']['name'] == 'edit')
        assert schema['parameters']['properties']['edits']['items']['required'] == ['oldText', 'newText']
    finally:
        term.close()


def check_commands(f):
    for bad in ('0', '3601', '30.5', '-1', '2s'):
        assert subprocess.run([f.binary, '--bash-timeout', bad], capture_output=True).returncode == 2
    f.tool('build', 'bash', command=r"printf 'BEGIN\033[2J\n'; printf '%040000d' 1; printf 'END' >&2; exit 7")
    f.tool('oversize', 'bash', command="printf 'top'; printf '%0500000d' 0; printf 'bottom'")
    f.tool('too slow', 'bash', command='touch never', timeout=121)
    f.server.cases['interrupt'] = [[('bash', {'command': 'echo PARTIAL; sleep 15; touch late'}),
                                    ('bash', {'command': 'touch next'})]]
    term = f.chat('--bash-timeout', '120', '--no-auto-compact')
    try:
        assert b'120s' in term.command('/tools')
        term.command('too slow')
        assert 'from 1 to 120' in f.result() and not (f.work / 'never').exists()
        term.send('build')
        notice = term.expect(APPROVE)
        assert b'120 second limit' in notice and b'32 KiB' in notice
        out = term.command('y')
        assert b'[bash +' in out and b'BEGIN\\x1b[2J' in out and b'\x1b[2J' not in out and b'Exit status: 7' in out
        text = f.result()
        assert 'BEGIN' in text and 'middle omitted' in text and text.endswith('END') and len(text) < 33000
        before = len(f.server.requests)
        assert b'page 1/5' in term.command('/log') and b'END' in term.command('/log 5')
        assert b'Usage:' in term.command('/log 6') and len(f.server.requests) == before
        assert b'No recent' in term.command('/log clear')
        term.send('interrupt')
        term.expect(APPROVE)
        term.send('y')
        term.expect(b'PARTIAL')
        term.expect(b'Running; Ctrl-C')
        os.kill(term.child.pid, signal.SIGINT)
        assert b'task cancelled' in term.expect(Terminal.prompt)
        assert b'PARTIAL' in term.command('/log') and len(f.server.requests) == before + 1
        assert not (f.work / 'next').exists() and not (f.work / 'late').exists()
        term.command('/new')
        assert b'No recent' in term.command('/log')
    finally:
        term.close()
    term = f.chat('--no-stream', '--no-live-output')
    try:
        term.send('oversize')
        assert b'Live preview: off' in term.expect(APPROVE)
        assert b'[bash +' not in term.command('y')
        assert 'top' in f.result() and f.result().endswith('bottom')
        log = term.command('/log')
        assert b'local log truncated' in log and b'top' in log
        last = int(log.split(b'page 1/')[1].split()[0])
        assert b'bottom' in term.command('/log %d' % last)
        for snapshot in f.agent.glob('.pi98-sessions/*/*.json'):
            assert b'middle omitted' not in snapshot.read_bytes()
    finally:
        term.close()


def main():
    with tempfile.TemporaryDirectory() as tmp:
        fixture = Fixture(str(Path(sys.argv[1]).resolve()), Path(tmp))
        try:
            check_edits(fixture)
            check_commands(fixture)
        finally:
            fixture.close()
    print('Coding workflow tests passed')


if __name__ == '__main__':
    main()
