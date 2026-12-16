"""Exercise a real curl process against a loopback-only model fixture."""

import copy
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, HTTPServer


def main():
    binary = Path(sys.argv[1]).resolve()
    requests = []
    release_stall = threading.Event()

    class Endpoint(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def do_POST(self):
            payload = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
            requests.append((self.path, self.headers, payload))
            prompt = payload['messages'][-1]['content']
            if prompt == 'fail':
                self.send_response(401)
                body = b'private upstream details'
            elif prompt == 'redirect':
                self.send_response(307)
                self.send_header('Location', '/must-not-follow')
                body = b''
            elif prompt == 'invalid':
                self.send_response(200)
                body = b'{}'
            elif prompt == 'stall':
                self.send_response(200)
                self.end_headers()
                self.wfile.write(b'private partial body')
                self.wfile.flush()
                release_stall.wait(5)
                return
            else:
                self.send_response(200)
                body = json.dumps({'choices': [{'message': {'content': 'fixture answer'}}]}).encode()
            self.end_headers()
            self.wfile.write(body)

    with tempfile.TemporaryDirectory() as temp, HTTPServer(('127.0.0.1', 0), Endpoint) as server:
        server_thread = threading.Thread(target=server.serve_forever, daemon=True)
        server_thread.start()
        try:
            home = Path(temp)
            workspace = home / 'workspace'
            workspace.mkdir()
            directory = home / '.pi' / 'agent'
            directory.mkdir(parents=True)
            base = f'http://127.0.0.1:{server.server_port}'
            models = {
                'providers': {
                    'unused': {'api': 'not-used'},
                    'local': {
                        'api': 'openai-completions', 'baseUrl': base + '/v1/', 'apiKey': '${TEST_KEY}',
                        'headers': {'X-Test': 'provider', 'X-Extra': '$TEST_EXTRA'},
                        'models': [{'id': 'first'}, {'id': 'org/second', 'baseUrl': base + '/override',
                                                     'headers': {'x-test': 'model'}}],
                    },
                },
            }
            settings = {'defaultProvider': 'local', 'defaultModel': 'org/second', 'theme': 'unused'}
            settings_file = directory / 'settings.json'
            settings_file.write_text(json.dumps(settings))
            models_file = directory / 'models.json'
            models_file.write_text(json.dumps(models))
            env = os.environ.copy()
            env.pop('PI_CODING_AGENT_DIR', None)
            env.update(HOME=str(home), TEST_KEY='fixture-key', TEST_EXTRA='a "quoted" \\ value')

            def run(*args, input_text='', status=0):
                execution = subprocess.run(
                    [str(binary), '--no-stream', *args], env=env, input=input_text,
                    text=True, capture_output=True, timeout=10, cwd=workspace,
                )
                assert execution.returncode == status, execution
                return execution

            def make_skill(root, folder, text):
                location = root / folder / 'SKILL.md'
                location.parent.mkdir(parents=True)
                location.write_text(text)
                return location

            selected_skill = make_skill(directory / 'skills', 'nested/manual',
                                        '---\nname: manual-skill\ndescription: >-\n  A folded\n  description.\n'
                                        'disable-model-invocation: true\n---\nSelected instructions.\n')
            make_skill(home / '.agents' / 'skills', 'extra',
                       '---\nname: extra-skill\ndescription: "A separate skill."\n---\nDo not send this text.\n')
            make_skill(workspace / '.pi' / 'skills', 'local',
                       '---\nname: local-skill\ndescription: |\n  A local skill.\n---\nProject instructions.\n')
            alt = home / 'alternative-agent'
            make_skill(alt, 'custom',
                       '---\nname: custom-skill\ndescription: One explicit directory.\n---\nAlternative instructions.\n')
            (directory / 'skills' / 'symbolic').symlink_to(alt / 'custom', target_is_directory=True)
            make_skill(home / '.agents' / 'skills', 'duplicate',
                       '---\nname: manual-skill\ndescription: Duplicate must not shadow.\n---\nIgnored.\n')
            make_skill(directory / 'skills', 'bad',
                       '---\nname: broken\n---\nDescription is missing.\n')
            (alt / 'settings.json').write_text(json.dumps({'skills': ['custom']}))
            selected = run('--list-skills')
            assert 'manual-skill (manual only) - A folded description.' in selected.stdout
            assert 'extra-skill' in selected.stdout and 'local-skill' not in selected.stdout
            assert 'custom-skill' not in selected.stdout and 'broken' not in selected.stdout
            assert 'duplicate name' in selected.stderr and 'valid name' in selected.stderr
            assert 'local-skill' in run('--project-skills', '--list-skills').stdout
            env['PI_CODING_AGENT_DIR'] = str(alt)
            assert 'custom-skill' in run('--list-skills').stdout
            del env['PI_CODING_AGENT_DIR']
            assert 'Configuration OK' in run('--check-config').stdout
            assert not requests
            assert run('--skill', str(selected_skill.parent), 'Apply the skill').stdout == 'fixture answer\n'
            selected_prompt = requests[-1][2]['messages'][0]['content']
            assert 'Selected instructions.' in selected_prompt and 'Apply the skill' in selected_prompt
            assert 'Do not send this text' not in selected_prompt
            prompt = 'a "quoted" prompt\nwith a second line'
            assert run(input_text=prompt).stdout == 'fixture answer\n'
            path, headers, payload = requests[-1]
            assert path == '/override/chat/completions'
            assert headers['Authorization'] == 'Bearer fixture-key'
            assert headers['X-Test'] == 'model'
            assert headers['X-Extra'] == env['TEST_EXTRA']
            assert payload == {'model': 'org/second', 'stream': False,
                               'messages': [{'role': 'user', 'content': prompt}]}
            run('--agent-dir', str(directory), '--provider', 'local', '--model', 'first', 'override')
            assert requests[-1][0] == '/v1/chat/completions'
            assert requests[-1][2]['model'] == 'first'
            assert requests[-1][1]['X-Test'] == 'provider'
            for flag in ('-v', '--verbose'):
                logged = run(flag, 'private prompt')
                assert logged.stdout == 'fixture answer\n'
                assert '[request] buffered' in logged.stderr and '[response] HTTP 200' in logged.stderr
                assert 'captured bytes:' in logged.stderr and 'first byte' in logged.stderr
                for secret in ('private prompt', 'fixture answer', 'fixture-key', 'Authorization', base, 'quoted'):
                    assert secret not in logged.stderr
            failure = run('-v', 'fail', status=1)
            assert 'HTTP 401' in failure.stderr and 'private upstream' not in failure.stderr
            previous_count = len(requests)
            assert 'HTTP 307' in run('redirect', status=1).stderr
            assert len(requests) == previous_count + 1
            assert 'Expected text' in run('invalid', status=1).stderr
            previous_count = len(requests)
            stall = copy.deepcopy(models)
            stall['providers']['local'].update(connectTimeoutSeconds=1, requestTimeoutSeconds=1)
            models_file.write_text(json.dumps(stall))
            try:
                failure = run('stall', status=1)
            finally:
                release_stall.set()
            assert 'after the HTTP response started' in failure.stderr and 'curl exit 28' in failure.stderr
            assert 'connect limit 1s, request limit 1s' in failure.stderr
            assert 'private partial body' not in failure.stderr + failure.stdout
            assert len(requests) == previous_count + 1
            previous_count = len(requests)

            changed = copy.deepcopy(models)
            provider = changed['providers']['local']
            provider['apiKey'] = '!touch ' + str(home / 'unexpected')
            models_file.write_text(json.dumps(changed))
            assert 'Credential commands' in run('--check-config', status=1).stderr
            assert not (home / 'unexpected').exists()
            provider['apiKey'] = '$UNSET_PI98_FIXTURE_KEY'
            env.pop('UNSET_PI98_FIXTURE_KEY', None)
            models_file.write_text(json.dumps(changed))
            assert 'empty or unset' in run('--check-config', status=1).stderr
            provider['apiKey'] = 'test\r\nInjected: value'
            models_file.write_text(json.dumps(changed))
            assert 'control character' in run('--check-config', status=1).stderr
            provider['apiKey'] = '$TEST_KEY'
            provider['api'] = 'openai-responses'
            models_file.write_text(json.dumps(changed))
            assert 'Unsupported API' in run('--check-config', status=1).stderr
            provider['api'] = 'openai-completions'
            provider['models'][1]['baseUrl'] = 'http://example.invalid:8000/v1/'
            models_file.write_text(json.dumps(changed))
            assert 'allowInsecureHttp: true' in run('--check-config', status=1).stderr
            provider['allowInsecureHttp'] = False
            models_file.write_text(json.dumps(changed))
            assert 'Use HTTPS' in run('--check-config', status=1).stderr
            provider['allowInsecureHttp'] = 'true'
            models_file.write_text(json.dumps(changed))
            assert 'must be a boolean' in run('--check-config', status=1).stderr

            # Observe curl arguments without attempting a remote connection.
            fake_bin = home / 'fake-bin'
            fake_bin.mkdir()
            fake_curl = fake_bin / 'curl'
            fake_curl.write_text(
                '#!/bin/sh\n'
                'printf \'%s\\n\' "$@" > "$TEST_CURL_ARGS"\n'
                'printf \'run\\n\' >> "$TEST_CURL_RUNS"\n'
                'case ${TEST_CURL_EXIT:-0} in\n'
                '0) printf \'%s\\nPI98_CURL_REPORT 200 0.01 0.02 0.03\' '
                '\'{"choices":[{"message":{"content":"fake answer"}}]}\';;\n'
                '*) printf \'mock private response\'; '
                'if [ -n "$TEST_CURL_REPORT" ]; then printf \'\\nPI98_CURL_REPORT %s\' "$TEST_CURL_REPORT"; fi;;\n'
                'esac\n'
                'exit "${TEST_CURL_EXIT:-0}"\n'
            )
            fake_curl.chmod(0o700)
            args_file = home / 'curl-arguments'
            runs_file = home / 'curl-runs'
            original_path = env['PATH']
            env.update(PATH=str(fake_bin) + os.pathsep + original_path, TEST_CURL_ARGS=str(args_file),
                       TEST_CURL_RUNS=str(runs_file), TEST_CURL_EXIT='0', TEST_CURL_REPORT='')
            provider['allowInsecureHttp'] = True
            models_file.write_text(json.dumps(changed))
            assert 'plain HTTP' in run('--check-config').stderr and not args_file.exists()
            reply = run('test the HTTP transport')
            assert reply.stdout == 'fake answer\n' and 'plain HTTP' in reply.stderr
            args = args_file.read_text().splitlines()
            assert args[args.index('--url') + 1] == 'http://example.invalid:8000/v1/chat/completions'
            assert args[args.index('--noproxy') + 1] == '*'
            assert args[args.index('--connect-timeout') + 1] == '30'
            assert args[args.index('--max-time') + 1] == '120'
            assert 'fixture-key' not in '\n'.join(args)

            provider['models'][1]['baseUrl'] = 'https://example.invalid/v1'
            for bad in (0, 121, 2.5, '30', None):
                provider['connectTimeoutSeconds'] = bad
                models_file.write_text(json.dumps(changed))
                assert 'connectTimeoutSeconds must be an integer from 1 to 120' in run('--check-config', status=1).stderr
            provider['connectTimeoutSeconds'] = 45
            for bad in (0, 601, 2.5, '120'):
                provider['requestTimeoutSeconds'] = bad
                models_file.write_text(json.dumps(changed))
                assert 'requestTimeoutSeconds must be an integer from 1 to 600' in run('--check-config', status=1).stderr
            provider['requestTimeoutSeconds'] = 44
            models_file.write_text(json.dumps(changed))
            assert 'must not be shorter than connectTimeoutSeconds' in run('--check-config', status=1).stderr
            provider['requestTimeoutSeconds'] = 150
            models_file.write_text(json.dumps(changed))
            reply = run('test the HTTPS transport')
            assert reply.stdout == 'fake answer\n' and not reply.stderr
            args = args_file.read_text().splitlines()
            assert args[args.index('--url') + 1] == 'https://example.invalid/v1/chat/completions'
            assert not {'-k', '--insecure', '--noproxy', '-L', '--location', '--retry'}.intersection(args)
            assert args[args.index('--connect-timeout') + 1] == '45'
            assert args[args.index('--max-time') + 1] == '150'
            env['TEST_CURL_EXIT'] = '28'
            reports = {
                '000 0 0 0': 'during DNS or TCP connection setup',
                '000 0.1 0 0': 'before HTTPS setup completed',
                '000 0.1 0.2 0': 'after connecting, before an HTTP response arrived',
                '200 0.1 0.2 0.3': 'after the HTTP response started',
                '000 invalid': 'phase unknown',
                '': 'phase unknown',
            }
            for report, phase in reports.items():
                env['TEST_CURL_REPORT'] = report
                runs = runs_file.read_text().count('run\n')
                failed = run('test timeout', status=1)
                assert phase in failed.stderr and 'curl exit 28' in failed.stderr
                assert 'connect limit 45s, request limit 150s' in failed.stderr
                assert 'mock private response' not in failed.stdout + failed.stderr and 'example.invalid' not in failed.stderr
                assert runs_file.read_text().count('run\n') == runs + 1
            env['PATH'] = original_path
            models_file.write_text(json.dumps(models) + 'unexpected fixture text')
            assert 'Invalid JSON' in run('--check-config', status=1).stderr
            assert len(requests) == previous_count
        finally:
            server.shutdown()
            server_thread.join()
    print('Loopback integration tests passed')


if __name__ == '__main__':
    main()
