"""End-to-end coding workflow checks on a synthetic workspace and loopback API."""

import json
import os
from pathlib import Path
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


def main():
    with tempfile.TemporaryDirectory() as tmp:
        fixture = Fixture(str(Path(sys.argv[1]).resolve()), Path(tmp))
        try:
            check_edits(fixture)
        finally:
            fixture.close()
    print('Coding workflow tests passed')


if __name__ == '__main__':
    main()
