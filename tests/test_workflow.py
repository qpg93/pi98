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
    def __init__(self, binary, root, endpoint=SearchEndpoint):
        self.binary = binary
        self.work = root / 'work'
        self.agent = root / 'agent'
        self.work.mkdir()
        self.agent.mkdir()
        self.server = Server(('127.0.0.1', 0), endpoint)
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


def check_search(f):
    tree = f.work / 'repo'
    for directory in ('build', 'src', 'vendor'):
        (tree / directory).mkdir(parents=True)
    (f.work / '.pi98ignore').write_text('# no products\nbuild/\n*.log\n')
    (tree / 'build/b.cpp').write_text('ERROR99 ignored')
    (tree / 'vendor/lib.cpp').write_text('ERROR99 vendor')
    (tree / 'src/messages.log').write_text('ERROR99 ignored')
    (tree / 'src/main.cpp').write_text('Error1\nnone\nERROR2\nerror3\n')
    (tree / 'src/other.h').write_text('ERROR99 header')
    opts = {'path': 'repo', 'pattern': '^error[0-9]+$', 'include': '*.cpp', 'excludeDir': 'vend*',
            'regex': True, 'ignoreCase': True, 'limit': 2}
    f.tool('page one', 'grep', **opts)
    f.tool('page two', 'grep', offset=3, **opts)
    f.tool('direct', 'grep', path='repo/build/b.cpp', pattern='ERROR')
    f.tool('ignored', 'find', path='repo', pattern='*', excludeDir='vendor')
    f.tool('list', 'ls', path='repo/src', offset=2, limit=1)
    f.tool('case', 'grep', path='repo/src', pattern='error', ignoreCase=True, offset=2, limit=1)
    term = f.chat()
    try:
        assert b'.pi98ignore: 2 rules' in term.command('/tools')
        term.send('page one')
        approval = term.expect(APPROVE)
        for item in (b'extended regex', b'ignore case', b'*.cpp', b'vend*', b'.pi98ignore', b'result 1'):
            assert item in approval
        term.send('a')
        term.expect(Terminal.prompt)
        assert f.result().startswith('repo/src/main.cpp:1:Error1\nrepo/src/main.cpp:3:ERROR2\n')
        assert 'next offset: 3' in f.result()
        term.command('page two')
        assert f.result() == 'repo/src/main.cpp:4:error3\n[1 matches]'
        term.command('ignored')
        assert f.result().splitlines()[:-1] == ['repo/src/main.cpp', 'repo/src/other.h']
        term.command('direct')
        assert f.result() == '[0 matches]'
        term.command('list')
        assert f.result().startswith('repo/src/other.h\n')
        term.command('case')
        assert 'main.cpp:3:ERROR2' in f.result() and 'next offset: 3' in f.result()
        for invalid in ({'regex': 1}, {'regex': True, 'pattern': '['}, {'offset': 0},
                        {'include': '../foo'}, {'excludeDir': 'b/c'}, {'offset': 2.5}):
            f.tool('invalid', 'grep', **dict({'pattern': 'test'}, **invalid))
            term.command('invalid')
            assert f.result().startswith('Error:')
    finally:
        term.close()
    rules = f.work / '.pi98ignore'
    rules.unlink()
    rules.symlink_to(tree / 'src/other.h')
    term = f.chat('--no-project')
    try:
        term.send('direct')
        assert b'.pi98ignore' not in term.expect(APPROVE)
        term.command('y')
        assert 'ignored' in f.result()
    finally:
        term.close()
        rules.unlink()


def approved(term, prompt, marker):
    term.send(prompt)
    preview = term.expect(APPROVE)
    assert marker in preview, preview
    return term.command('y')


def check_undo(f):
    target = f.work / 'undo.cpp'
    target.write_text('original\n')
    target.chmod(0o740)
    f.tool('modify', 'edit', path='undo.cpp', oldText='original', newText='updated')
    f.tool('create', 'write', path='created.cpp', content='temporary source\n')
    term = f.chat('--no-session')
    try:
        assert b'No file change' in term.command('/undo')
        approved(term, 'modify', b'+ updated')
        before = len(f.server.requests)
        term.send('/undo')
        preview = term.expect(APPROVE)
        assert b'- updated' in preview and b'+ original' in preview
        assert b'declined' in term.command('n') and target.read_text() == 'updated\n'
        term.command('/permissions read-only')
        assert b'blocked' in term.command('/undo')
        term.command('/permissions normal')
        assert b'Undid undo.cpp' in approved(term, '/undo', b'+ original')
        assert target.read_text() == 'original\n' and target.stat().st_mode & 0o777 == 0o740
        assert b'undid undo.cpp' in term.command('/changes')
        assert b'No file change' in term.command('/undo') and len(f.server.requests) == before
        approved(term, 'modify', b'Update undo.cpp')
        term.send('/undo')
        term.expect(APPROVE)
        target.write_text('outside change')
        assert b'changed after preview' in term.command('y')
        assert b'file changed' in term.command('/undo') and target.read_text() == 'outside change'
        approved(term, 'create', b'Create created.cpp')
        created = f.work / 'created.cpp'
        assert b'Undid' in approved(term, '/undo', b'delete created.cpp')
        assert not created.exists() and b'No file change' in term.command('/undo')
        approved(term, 'create', b'Create created.cpp')
        term.send('/undo')
        term.expect(APPROVE)
        copy = f.work / 'replacement'
        copy.write_bytes(created.read_bytes())
        copy.replace(created)
        assert b'changed after preview' in term.command('y') and created.exists()
        created.unlink()
        created.symlink_to(target)
        assert b'symlinks' in term.command('/undo') and target.read_text() == 'outside change'
        term.command('/clear')
        assert b'No file change' in term.command('/undo')
    finally:
        term.close()


def check_sessions(f):
    (f.work / 'private.txt').write_text('PRIVATE_TOOL_BYTES')
    f.tool('seed transcript', 'read', path='private.txt')
    f.server.cases['follow up'] = []
    term = f.chat()
    try:
        term.send('seed transcript')
        term.expect(APPROVE)
        term.command('a')
        assert 'PRIVATE_TOOL_BYTES' in json.dumps(f.server.requests[-1])
        before = len(f.server.requests)
        assert b'nonempty' in term.command('/rename')
        assert b'limit' in term.command('/rename ' + 'x' * 121)
        named = term.command('/rename Original Project')
        ident = named.split(b'Named ')[1].split(b':')[0].decode()
        snapshot = next(f.agent.glob('.pi98-sessions/*/' + ident + '.json'))
        data = snapshot.read_bytes()
        assert json.loads(data)['title'] == 'Original Project' and b'PRIVATE_TOOL' not in data
        assert ident.encode() in term.command('/sessions Original')
        assert ident.encode() in term.command('/sessions transcript')
        assert b'No matching' in term.command('/sessions PRIVATE_TOOL')
        assert b'Forked' in term.command('/fork Side Branch')
        assert b'searches: ask' in term.command('/tools') and b'No recent' in term.command('/details')
        assert b'Side Branch' in term.command('/sessions Side') and len(f.server.requests) == before
        term.command('follow up')
        assert [m['role'] for m in f.server.requests[-1]['messages']] == ['user', 'assistant', 'user']
        assert 'PRIVATE_TOOL_BYTES' not in json.dumps(f.server.requests[-1])
        assert 'Side Branch' not in json.dumps(f.server.requests[-1])
        assert snapshot.read_bytes() == data
        before = len(f.server.requests)
        assert b'Resumed' in term.command('/resume ' + ident)
        assert b'Named' in term.command('/rename After Resume')
        assert snapshot.read_bytes() == data
        assert b'blocked' in term.command('/export .pi/escape.md')
        assert b'blocked' in term.command('/export ../escape.md')
        assert b'new-file.md' in term.command('/export notes.txt')
        term.send('/export notes.md')
        preview = term.expect(APPROVE)
        assert b'After Resume' in preview and b'seed transcript' in preview and b'PRIVATE_TOOL' not in preview
        assert b'declined' in term.command('n')
        notes = f.work / 'notes.md'
        assert not notes.exists()
        term.send('/export notes.md')
        term.expect(APPROVE)
        notes.write_text('do not replace')
        assert b'changed after preview' in term.command('y') and notes.read_text() == 'do not replace'
        assert b'refusing to overwrite' in term.command('/export notes.md')
        notes.unlink()
        assert b'Exported' in approved(term, '/export notes.md', b'## Assistant')
        assert notes.stat().st_mode & 0o777 == 0o600
        assert '    Finished.' in notes.read_text() and 'PRIVATE_TOOL' not in notes.read_text()
        approved(term, '/undo', b'delete notes.md')
        assert not notes.exists() and len(f.server.requests) == before
        # A restored prompt remains literal even when it looks like a file mention.
        fake = snapshot.with_name('20000101T000000Z-000000000001.json')
        large = json.loads(data)
        large['turns'] = [{'user': '@private.txt', 'assistant': 'z' * 20000 + '\n# not a heading'}]
        large['summary'] = 'Saved context'
        fake.write_text(json.dumps(large))
        fake.chmod(0o600)
        term.command('/resume ' + fake.stem)
        term.send('/export long.md')
        first = term.expect(APPROVE)
        assert b'More pages' in first and b'Saved context' in first and b'@private.txt' in first
        assert b'PRIVATE_TOOL' not in first
        term.send('y')
        assert b'    # not a heading' in term.expect(APPROVE)
        assert b'declined' in term.command('n') and not (f.work / 'long.md').exists()
        large['title'] = 'BAD\x1b[2J'
        fake.write_text(json.dumps(large))
        assert b'Control characters' in term.command('/resume ' + fake.stem)
        assert b'Skipped' in term.command('/sessions')
        assert len(f.server.requests) == before
    finally:
        term.close()
    for flag, marker in [('--read-only', b'blocked'), ('--no-tools', b'disabled'), ('--no-session', b'disabled')]:
        term = f.chat(flag)
        try:
            assert marker in term.command('/export never.md')
            if flag == '--no-session':
                for cmd in ('/rename name', '/fork name', '/sessions'):
                    assert marker in term.command(cmd)
            else:
                assert marker in term.command('/undo')
        finally:
            term.close()
    assert not (f.work / 'never.md').exists()


def main():
    with tempfile.TemporaryDirectory() as tmp:
        fixture = Fixture(str(Path(sys.argv[1]).resolve()), Path(tmp))
        try:
            check_edits(fixture)
            check_commands(fixture)
            check_search(fixture)
            check_undo(fixture)
            check_sessions(fixture)
        finally:
            fixture.close()
    print('Coding workflow tests passed')


if __name__ == '__main__':
    main()
