"""Exercise approvals and tool calls through an actual pseudo-terminal."""

import errno
import json
import os
from pathlib import Path
import select
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, HTTPServer


def call(tool, **kwargs):
    return tool, json.dumps(kwargs)


def terminal(binary, args, workspace, env, approvals, status=0):
    master, slave = os.openpty()
    try:
        child = subprocess.Popen([str(binary), *args], cwd=workspace, env=env,
                                 stdin=slave, stdout=slave, stderr=slave, start_new_session=True)
    finally:
        os.close(slave)
    output = b''
    marker = b'Approve this action? [y/N]: '
    consumed = 0
    sent = 0
    try:
        deadline = time.monotonic() + 18
        while time.monotonic() < deadline:
            if not select.select([master], [], [], 0.1)[0]:
                continue
            try:
                chunk = os.read(master, 4096)
            except OSError as err:
                if err.errno == errno.EIO:
                    break
                raise
            if not chunk:
                break
            output += chunk
            while (at := output.find(marker, consumed)) >= 0:
                consumed = at + len(marker)
                assert sent < len(approvals), output
                decision = approvals[sent]
                sent += 1
                if callable(decision):
                    decision = decision(child, output)
                os.write(master, decision.encode() + b'\n')
        assert child.wait(timeout=1) == status, output
        assert sent == len(approvals), output
        return output.decode(errors='replace')
    finally:
        os.close(master)
        if child.poll() is None:
            child.kill()
            child.wait()


def main():
    binary = Path(sys.argv[1]).resolve()
    recorded = {}
    batches = {
        'files': [call('read', path='sample.txt'), call('read', path='./sample.txt'),
                  call('edit', path='sample.txt', oldText='old', newText='new'),
                  call('write', path='created.txt', content='created\n'), call('read', path='escape'),
                  call('read', path='../outside'), call('edit', path='ambiguous.txt', oldText='aa', newText='x'),
                  ('read', '{not json')],
        'shell': [call('bash', command='printf "%s\\n" "${FIXTURE_SECRET-unset}"; printf stderr >&2; exit 4'),
                  call('bash', command='touch refused-command'), call('bash', command='sleep 8', timeout=1)],
        'stale': [call('edit', path='sample.txt', oldText='new', newText='will not apply')],
        'preview': [call('edit', path='long.txt', oldText='previous', newText='changed'),
                    call('write', path='large.txt', content='z' * 17000)],
        'skills': [call('load_skill', name='manual'), call('load_skill', name='test-skill'),
                   call('read_skill', path='../outside'), call('read_skill', path='escape'),
                   call('read_skill', path='references/reference.txt')],
        'unavailable': [call('write', path='unauthorized.txt', content='unexpected')],
        'limit': [call('read', path='sample.txt')] * 9,
    }

    class Endpoint(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def do_POST(self):
            request = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
            assert request['stream'] is False
            messages = request['messages']
            scenario = messages[0]['content']
            recorded.setdefault(scenario, []).append(request)
            if messages[-1]['role'] == 'tool':
                message = {'content': 'fixture finished'}
            else:
                message = {'content': None, 'tool_calls': [
                    {'type': 'function', 'id': f'call-{i}', 'function': {'name': name, 'arguments': args}}
                    for i, (name, args) in enumerate(batches[scenario])
                ]}
            self.send_response(200)
            self.end_headers()
            self.wfile.write(json.dumps({'choices': [{'message': message}]}).encode())

    with tempfile.TemporaryDirectory() as temp, HTTPServer(('127.0.0.1', 0), Endpoint) as server:
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            home = Path(temp)
            work = home / 'workspace'
            work.mkdir()
            config = home / 'agent'
            config.mkdir()
            (config / 'models.json').write_text(json.dumps({'providers': {'local': {
                'baseUrl': f'http://127.0.0.1:{server.server_port}/v1', 'api': 'openai-completions',
                'apiKey': '$FIXTURE_SECRET', 'models': [{'id': 'fixture'}],
            }}}))
            sample = work / 'sample.txt'
            sample.write_text('old\n')
            (work / 'ambiguous.txt').write_text('aaa\n')
            outside = home / 'outside'
            outside.write_text('outside the workspace\n')
            (work / 'escape').symlink_to(outside)
            eligible = config / 'skills' / 'test-skill'
            (eligible / 'references').mkdir(parents=True)
            (eligible / 'SKILL.md').write_text('---\nname: test-skill\ndescription: Public description.\n---\nPrivate skill instructions.\n')
            (eligible / 'references' / 'reference.txt').write_text('Approved supporting text.\n')
            (eligible / 'escape').symlink_to(outside)
            manual = config / 'skills' / 'manual'
            manual.mkdir()
            (manual / 'SKILL.md').write_text('---\nname: manual\ndescription: Manual secret metadata.\n'
                                            'disable-model-invocation: true\n---\nPrivate manual instructions.\n')
            env = dict(os.environ, HOME=str(home), PI_CODING_AGENT_DIR=str(config), FIXTURE_SECRET='secret-sentinel')

            def run(scenario, approvals, *flags, status=0):
                return terminal(binary, ['--tools', '--no-stream', *flags, scenario], work, env, approvals, status)

            def results(scenario, length):
                messages = recorded[scenario][-1]['messages']
                responses = [message for message in messages if message['role'] == 'tool']
                assert [message['tool_call_id'] for message in responses] == [f'call-{i}' for i in range(length)]
                assert messages[1]['role'] == 'assistant' and messages[1]['content'] is None
                return [message['content'] for message in responses]

            output = run('files', ['no', 'yes', 'yes', 'yes'])
            assert 'fixture finished' in output and '- old\r\n+ new' in output and 'workspace tools enabled' in output
            assert '[denied] read' in output and '[ok] edit sample.txt | updated' in output and '[failed] read' in output
            values = results('files', 8)
            assert values[0].startswith('Denied') and values[1] == 'old\n'
            assert values[2].startswith('File saved') and sample.read_text() == 'new\n'
            assert values[3].startswith('File saved') and (work / 'created.txt').read_text() == 'created\n'
            assert 'symlinks' in values[4] and 'blocked component' in values[5]
            assert 'exactly once' in values[6] and 'Invalid JSON' in values[7]
            assert not list(work.glob('.pi98-write-*'))

            shell = run('shell', ['yes', 'no', 'yes'])
            assert '[failed] bash | Exit status: 4' in shell and '[denied] bash' in shell and 'timed out' in shell
            values = results('shell', 3)
            assert values[0].startswith('Exit status: 4\nunset\n') and 'stderr' in values[0]
            assert 'secret-sentinel' not in values[0] and 'Denied' in values[1]
            assert 'timed out after 1 seconds' in values[2] and not (work / 'refused-command').exists()

            def change_file(_, output):
                assert b'will not apply' in output
                sample.write_text('external change\n')
                return 'yes'

            run('stale', [change_file])
            assert 'File changed after preview' in results('stale', 1)[0]
            assert sample.read_text() == 'external change\n'

            (work / 'long.txt').write_text('x' * 20000 + 'previous')
            preview = run('preview', ['y'])
            assert 'byte offset 20000' in preview and 'previous' in preview and 'changed' in preview
            assert (work / 'long.txt').read_text() == 'x' * 20000 + 'changed'
            assert 'too large to show' in results('preview', 2)[1] and not (work / 'large.txt').exists()

            run('skills', ['yes', 'yes'], '--auto-skills')
            offered = json.dumps(recorded['skills'][0]['tools'])
            assert 'Public description' in offered and 'Manual secret metadata' not in offered
            assert 'Private skill instructions' not in offered and str(home) not in offered
            values = results('skills', 5)
            assert 'not offered' in values[0] and 'Private skill instructions' in values[1]
            assert 'blocked component' in values[2] and 'without symlinks' in values[3]
            assert values[4] == 'Approved supporting text.\n'

            assert 'Tool call limit exceeded' in run('limit', [], '--max-tool-calls', '8', status=1)
            assert len(recorded['limit']) == 1
            assert 'fixture finished' in run('limit', ['a'])
            assert len(results('limit', 9)) == 9
            for invalid in ('', '-1', '1.0', '0', '65', '1x', '99999999999999999999'):
                bad = subprocess.run([str(binary), '--max-tool-calls', invalid, 'never'], env=env,
                                     input=b'', capture_output=True, timeout=5)
                assert bad.returncode == 2 and 'never' not in recorded
            denied = subprocess.run([str(binary), '--no-stream', 'unavailable'], cwd=work, env=env, capture_output=True,
                                    text=True, input='', timeout=5)
            assert denied.returncode == 1 and 'tools are disabled' in denied.stderr
            assert 'tools' not in recorded['unavailable'][0] and not (work / 'unauthorized.txt').exists()
            no_tty = subprocess.run([str(binary), '--tools', 'no-tty'], cwd=work, env=env, capture_output=True,
                                    text=True, input='', timeout=5)
            assert no_tty.returncode == 1 and 'requires terminal' in no_tty.stderr and 'no-tty' not in recorded
            assert outside.read_text() == 'outside the workspace\n'
        finally:
            server.shutdown()
            thread.join()
    print('Workspace and skill tool tests passed')


if __name__ == '__main__':
    main()
