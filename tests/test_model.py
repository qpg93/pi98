"""Exercise /model over a terminal with two local gateways (Python 2 or 3)."""

from __future__ import print_function

import json
import os
import pty
import select
import shutil
import subprocess
import sys
import tempfile
import threading
import time

try:
    from http.server import BaseHTTPRequestHandler, HTTPServer
except ImportError:
    from BaseHTTPServer import BaseHTTPRequestHandler, HTTPServer


class Gateway(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_POST(self):
        payload = json.loads(self.rfile.read(int(self.headers.get('Content-Length'))))
        self.server.recorded.append((payload, self.headers.get('Authorization')))
        last = payload['messages'][-1]
        if last['role'] == 'user' and 'seed-turn' in last['content']:
            message = {'content': None, 'tool_calls': [{
                'type': 'function', 'id': 'read-fixture',
                'function': {'name': 'read', 'arguments': '{"path":"sample.txt"}'}
            }]}
        else:
            message = {'content': 'Reply from ' + self.server.label}
        body = json.dumps({'choices': [{'message': message}]}).encode('utf-8')
        self.send_response(200)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)


class Terminal:
    prompt = b'\r\n> '

    def __init__(self, binary, workspace, config, flags=('--no-stream',)):
        self.master, slave = pty.openpty()
        try:
            env = dict(os.environ)
            env.pop('PI98_TEST_MISSING_MODEL_KEY', None)
            self.child = subprocess.Popen([binary, '--agent-dir', config] + list(flags), cwd=workspace,
                                          env=env, stdin=slave, stdout=slave, stderr=slave, close_fds=True)
        except Exception:
            os.close(self.master)
            raise
        finally:
            os.close(slave)
        self.buffer = b''

    def send(self, command):
        os.write(self.master, command.encode('ascii') + b'\n')

    def expect(self, marker):
        clock = getattr(time, 'monotonic', time.time)
        deadline = clock() + 10
        while marker not in self.buffer and clock() < deadline:
            if select.select([self.master], [], [], 0.1)[0]:
                chunk = os.read(self.master, 4096)
                if not chunk:
                    break
                self.buffer += chunk
        if marker not in self.buffer:
            raise AssertionError('Missing terminal prompt: %r' % self.buffer)
        output, self.buffer = self.buffer.split(marker, 1)
        return output

    def command(self, command):
        self.send(command)
        return self.expect(self.prompt)

    def close(self):
        if self.child.poll() is None:
            try:
                self.send('/quit')
            except OSError:
                pass
            for _ in range(20):
                if self.child.poll() is not None:
                    break
                time.sleep(0.05)
            else:
                self.child.kill()
        self.child.wait()
        os.close(self.master)


def saved_json(path, value):
    data = (json.dumps(value, sort_keys=True, indent=2) + '\n').encode('utf-8')
    with open(path, 'wb') as output:
        output.write(data)
    return data


def gateway_url(server):
    return 'http://127.0.0.1:%d/v1' % server.server_port


def check_new_conversation(server, prompt, model, authorization):
    payload, auth = server.recorded[-1]
    assert payload['model'] == model and auth == authorization
    assert payload['messages'] == [{'role': 'user', 'content': prompt}], payload['messages']
    assert all(tool['function']['name'] != 'read_skill' for tool in payload['tools'])


def main():
    binary = os.path.abspath(sys.argv[1])
    temporary = tempfile.mkdtemp(prefix='pi98-model-test-')
    workspace = os.path.join(temporary, 'workspace')
    config = os.path.join(temporary, 'agent')
    os.mkdir(workspace)
    os.makedirs(os.path.join(config, 'skills', 'carry-skill'))
    with open(os.path.join(workspace, 'sample.txt'), 'wb') as sample:
        sample.write(b'PRIVATE_TOOL_RESULT\n')
    with open(os.path.join(config, 'skills', 'carry-skill', 'SKILL.md'), 'wb') as skill:
        skill.write(b'---\nname: carry-skill\ndescription: A test skill.\n---\nPRIVATE_SKILL_CONTEXT\n')

    servers = []
    terminal = None
    try:
        for label in ('gateway A', 'gateway B'):
            server = HTTPServer(('127.0.0.1', 0), Gateway)
            server.label = label
            server.recorded = []
            worker = threading.Thread(target=server.serve_forever)
            worker.daemon = True
            worker.start()
            servers.append((server, worker))
        a, b = [server for server, _ in servers]
        models_path = os.path.join(config, 'models.json')
        settings_path = os.path.join(config, 'settings.json')
        models = saved_json(models_path, {'providers': {
            'local': {'api': 'openai-completions', 'baseUrl': gateway_url(a), 'apiKey': 'fixture-default',
                      'models': [{'id': 'first'}, {'id': 'org/second'}, {'id': 'route-b', 'baseUrl': gateway_url(b)},
                                 {'id': 'tenant-b', 'baseUrl': gateway_url(b),
                                  'headers': {'Authorization': 'Bearer fixture-second'}},
                                 {'id': 'unavailable', 'headers': {'Authorization': '$PI98_TEST_MISSING_MODEL_KEY'}}]},
            'other': {'api': 'openai-completions', 'baseUrl': gateway_url(b), 'apiKey': 'fixture-second',
                      'models': [{'id': 'final'}]},
        }})
        settings = saved_json(settings_path, {'defaultProvider': 'local', 'defaultModel': 'first'})
        terminal = Terminal(binary, workspace, config)
        terminal.expect(Terminal.prompt)
        listing = terminal.command('/model')
        assert b'* local first' in listing and b'local org/second' in listing and b'other final' in listing
        assert b'local unavailable' in listing
        assert b'fixture-default' not in listing and b'127.0.0.1' not in listing
        assert not a.recorded and not b.recorded

        terminal.send('/skill:carry-skill seed-turn')
        preview = terminal.expect(b'Approve this action? [y/N]: ')
        assert b'Read and send up to 2000 lines from sample.txt starting at line 1 (50 KiB maximum)' in preview
        terminal.send('yes')
        assert b'Reply from gateway A' in terminal.expect(Terminal.prompt)
        assert b'Conversation kept' in terminal.command('/model org/second')
        assert len(a.recorded) == 2 and not b.recorded
        assert b'Reply from gateway A' in terminal.command('same-route')
        same = a.recorded[-1][0]
        assert same['model'] == 'org/second'
        assert any(msg['role'] == 'tool' and msg['content'] == 'PRIVATE_TOOL_RESULT\n' for msg in same['messages'])
        assert any(tool['function']['name'] == 'read_skill' for tool in same['tools'])

        assert b'model unchanged' in terminal.command('/model no-such-model')
        assert b'credential environment variable' in terminal.command('/model local unavailable')
        assert b'Usage: /model' in terminal.command('/model local first extra')
        assert b'* local org/second' in terminal.command('/model')
        assert len(a.recorded) == 3 and not b.recorded
        terminal.command('after-invalid')
        assert a.recorded[-1][0]['model'] == 'org/second'
        assert a.recorded[-1][0]['messages'][0]['content'].find('PRIVATE_SKILL_CONTEXT') >= 0

        assert b'Conversation and active skill cleared' in terminal.command('/model route-b')
        assert not b.recorded
        assert b'Reply from gateway B' in terminal.command('new-endpoint')
        check_new_conversation(b, 'new-endpoint', 'route-b', 'Bearer fixture-default')
        assert b'Conversation and active skill cleared' in terminal.command('/model tenant-b')
        terminal.command('new-account')
        check_new_conversation(b, 'new-account', 'tenant-b', 'Bearer fixture-second')
        assert b'Conversation and active skill cleared' in terminal.command('/model other final')
        terminal.command('new-provider')
        check_new_conversation(b, 'new-provider', 'final', 'Bearer fixture-second')
        assert b'* other final' in terminal.command('/model ')
        assert len(a.recorded) == 4 and len(b.recorded) == 3
        with open(models_path, 'rb') as handle:
            assert handle.read() == models
        with open(settings_path, 'rb') as handle:
            assert handle.read() == settings
    finally:
        if terminal is not None:
            terminal.close()
        for server, worker in servers:
            server.shutdown()
            server.server_close()
            worker.join()
        shutil.rmtree(temporary)
    print('Model switching, failed selection, and history isolation tests passed')


if __name__ == '__main__':
    main()
