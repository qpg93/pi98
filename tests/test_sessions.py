"""Session scope, privacy, recovery and multi-batch tool loops (Python 2/3)."""

from __future__ import print_function

import hashlib
import json
import os
import shutil
import stat
import sys
import tempfile
import threading

from test_model import Terminal, saved_json
from test_stream import Server, Endpoint, event


class Gateway(Endpoint):
    def do_POST(self):
        request = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        self.server.requests.append(request)
        messages = request['messages']
        start = max(i for i, m in enumerate(messages) if m['role'] == 'user')
        prompt = messages[start]['content']
        count = sum(m['role'] == 'tool' for m in messages[start:])
        self.send_response(200)
        self.send_header('Content-Type', 'text/event-stream' if request['stream'] else 'application/json')
        self.end_headers()
        message = {'content': 'Final answer', 'reasoning_content': 'PRIVATE_THINKING'}
        reason = 'stop'
        if messages[0]['role'] == 'system':
            message['content'] = 'Compact notes'
        elif prompt == 'broken':
            self.send_bytes(b'bad data')
            return
        elif prompt in ('many', 'cut') and count < 10:
            calls = [{'type': 'function', 'id': 'read-%d' % (i + count), 'index': i,
                      'function': {'name': 'read', 'arguments': '{"path":"sample"}'}} for i in range(5)]
            message = {'tool_calls': calls}
            reason = 'length' if prompt == 'cut' else 'tool_calls'
        if request['stream']:
            self.send_bytes(event({'choices': [{'delta': message, 'finish_reason': reason}]}) + b'data: [DONE]\n\n')
        else:
            self.send_bytes(json.dumps({'choices': [{'message': message, 'finish_reason': reason}]}).encode('ascii'))


def main():
    root = tempfile.mkdtemp(prefix='pi98-session-')
    work, config = os.path.join(root, 'work'), os.path.join(root, 'agent')
    os.mkdir(work)
    os.makedirs(os.path.join(config, 'skills', 'test'))
    binary = os.path.abspath(sys.argv[1])
    with open(os.path.join(work, 'sample'), 'wb') as sample:
        sample.write(b'PRIVATE_TOOL_RESULT')
    with open(os.path.join(config, 'skills', 'test', 'SKILL.md'), 'wb') as skill:
        skill.write(b'---\nname: test\ndescription: sample\n---\nPRIVATE_SKILL_INSTRUCTIONS\n')
    server = Server(('127.0.0.1', 0), Gateway)
    server.requests = []
    worker = threading.Thread(target=server.serve_forever)
    worker.daemon = True
    worker.start()
    term = None
    try:
        url = 'http://127.0.0.1:%d/v1' % server.server_port
        saved_json(os.path.join(config, 'models.json'), {'providers': {'fixture': {'api': 'openai-completions',
                   'apiKey': 'fixture-credential', 'baseUrl': url, 'models': [{'id': 'one'},
                   {'id': 'other', 'headers': {'X-Route': 'other'}}]}}})
        saved_json(os.path.join(config, 'settings.json'), {'defaultModel': 'one'})
        store = os.path.join(config, '.pi98-sessions')
        info = os.stat(work)
        key = '%d:%d\0%s\0fixture\0%s/chat/completions\0authorization\0Bearer fixture-credential' % (
            info.st_dev, info.st_ino, os.path.realpath(work), url)
        scope = os.path.join(store, hashlib.sha256(key.encode('utf-8')).hexdigest())

        def launch(*flags):
            app = Terminal(binary, work, config, flags=('--plain',) + flags)
            greeting = app.expect(Terminal.prompt)
            if '-c' in flags:
                assert b'Resumed ' in greeting
            return app

        term = launch('--no-session', '--no-stream')
        assert b'disabled' in term.command('/resume')
        assert b'truncated tool batch' in term.command('cut')
        term.command('private')
        assert not os.path.exists(store)
        term.close()
        term = launch()
        assert b'No compatible' in term.command('/resume')
        assert b'per turn: none' in term.command('/tools')
        term.send('many')
        term.expect(b'Approve this action? [y/N]: ')
        term.send('a')
        out = term.expect(Terminal.prompt)
        assert out.count(b'[ok] read') == 10 and b'Final answer' in out
        term.command('/skill:test task')
        assert stat.S_IMODE(os.stat(scope).st_mode) == 0o700
        names = os.listdir(scope)
        assert len(names) == 1
        path = os.path.join(scope, names[0])
        session = names[0][:-5]
        assert session.encode('ascii') in term.command('/resume')
        assert stat.S_IMODE(os.stat(path).st_mode) == 0o600
        with open(path, 'rb') as saved:
            data = saved.read()
        assert b'PRIVATE_' not in data and b'fixture-credential' not in data and b'tool_calls' not in data
        assert [turn['user'] for turn in json.loads(data)['turns']] == ['many', '/skill:test task']
        term.command('broken')
        with open(path, 'rb') as saved:
            assert saved.read() == data
        term.close()
        before = len(server.requests)
        term = launch('-c')
        assert b'searches: ask' in term.command('/tools') and len(server.requests) == before
        term.command('latest')
        req = server.requests[-1]
        assert len(req['messages']) == 5 and req['messages'][0]['content'] == 'many'
        assert 'PRIVATE_' not in json.dumps(req) and len(os.listdir(scope)) == 2
        term.command('/new')
        term.command('fresh')
        assert server.requests[-1]['messages'] == [{'role': 'user', 'content': 'fresh'}]
        assert b'Resumed' in term.command('/resume ' + session)
        assert b'Unknown session' in term.command('/resume ../escape')
        os.chmod(path, 0o644)
        assert b'unsafe session' in term.command('/resume ' + session)
        os.unlink(path)
        os.symlink(os.path.join(work, 'sample'), path)
        assert b'unsafe session' in term.command('/resume ' + session)
        os.unlink(path)
        with open(path, 'wb') as bad:
            bad.write(b'{')
        os.chmod(path, 0o600)
        assert b'Invalid JSON' in term.command('/resume ' + session)
        term.command('preserved')
        assert server.requests[-1]['messages'][0]['content'] == 'many'
        term.command('/model other')
        assert b'No compatible' in term.command('/resume')
        term.close()
        term = Terminal(binary, root, config, flags=('--plain',))
        term.expect(Terminal.prompt)
        assert b'No compatible' in term.command('/resume')
        term.close()
        term = launch('--no-stream')
        term.command('p' * 400)
        assert b'Compacted' in term.command('/compact')
        term.close()
        term = launch('-c')
        term.command('after-summary')
        assert server.requests[-1]['messages'][1]['content'] == 'Compact notes'
        assert b'searches: ask' in term.command('/tools')
    finally:
        if term is not None and term.child.poll() is None:
            term.close()
        server.shutdown()
        server.server_close()
        worker.join()
        shutil.rmtree(root)
    print('Session scope, private snapshots, resume and tool continuation tests passed')


if __name__ == '__main__':
    main()
