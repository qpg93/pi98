"""Exercise byte and line limits through the approved read tool."""

from http.server import BaseHTTPRequestHandler, HTTPServer
import json
import os
from pathlib import Path
import sys
import tempfile
import threading

from test_tools import terminal


def read_call(path, **ranges):
    return dict(path=path, **ranges)


def main():
    binary = Path(sys.argv[1]).resolve()
    batches = {
        'lines': [read_call('lines.txt'), read_call('lines.txt', offset=2001, limit=2),
                  read_call('lines.txt', offset=2003)],
        'bytes': [read_call('bytes.txt', limit=3000), read_call('bytes.txt', offset=3, limit=1)],
        'large': [read_call('sparse.txt', limit=1), read_call('sparse.txt', offset=2, limit=1)],
        'edge': [read_call('wide.txt'), read_call('wide.txt', offset=2), read_call('empty.txt'),
                 read_call('empty.txt', offset=2), read_call('not-utf8.txt'), read_call('lines.txt', offset=10, limit=2)],
        'invalid': [read_call('lines.txt', offset=0), read_call('lines.txt', offset=2.5),
                    read_call('lines.txt', offset=None), read_call('lines.txt', limit=-1),
                    read_call('lines.txt', limit=2147483648), read_call('escape', offset=2)],
    }
    recorded = {}

    class Endpoint(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def do_POST(self):
            request = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
            messages = request['messages']
            scenario = messages[0]['content']
            recorded.setdefault(scenario, []).append(request)
            if messages[-1]['role'] == 'tool':
                message = {'content': 'Read fixture finished.'}
            else:
                message = {'content': None, 'tool_calls': [
                    {'type': 'function', 'id': f'page-{i}',
                     'function': {'name': 'read', 'arguments': json.dumps(args)}}
                    for i, args in enumerate(batches[scenario])
                ]}
            body = json.dumps({'choices': [{'message': message}]}).encode()
            self.send_response(200)
            self.end_headers()
            self.wfile.write(body)

    with tempfile.TemporaryDirectory() as temp, HTTPServer(('127.0.0.1', 0), Endpoint) as server:
        worker = threading.Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            home = Path(temp)
            workspace = home / 'workspace'
            workspace.mkdir()
            config = home / 'agent'
            config.mkdir()
            (config / 'models.json').write_text(json.dumps({'providers': {'fixture': {
                'baseUrl': f'http://127.0.0.1:{server.server_port}/v1', 'api': 'openai-completions',
                'models': [{'id': 'fixture'}],
            }}}))
            env = dict(os.environ, HOME=str(home), PI_CODING_AGENT_DIR=str(config))
            lines = ''.join(f'line-{n}\n' for n in range(1, 2003)) + 'last-line'
            (workspace / 'lines.txt').write_text(lines)

            # A UTF-8 character crosses the read buffer boundary. The first two
            # CRLF lines fill the entire byte allowance exactly.
            first = b'a' * 8191 + '\u00e9'.encode() + b'\r\n'
            byte_page = first + b'b' * (50 * 1024 - len(first) - 2) + b'\r\n'
            (workspace / 'bytes.txt').write_bytes(byte_page + b'tail\n')
            with (workspace / 'sparse.txt').open('wb') as handle:
                handle.write(b'short prefix\n')
                handle.truncate(5 * 1024 ** 3)
            (workspace / 'wide.txt').write_text('x' * (50 * 1024 + 1) + '\nnext line\n')
            (workspace / 'empty.txt').touch()
            (workspace / 'not-utf8.txt').write_bytes(b'\xff\n')
            outside = home / 'outside.txt'
            outside.write_text('do not disclose\n')
            (workspace / 'escape').symlink_to(outside)

            def run(scenario, approvals):
                output = terminal(binary, ['--no-stream', scenario], workspace, env, approvals)
                assert 'Read fixture finished.' in output
                messages = recorded[scenario][-1]['messages']
                replies = [msg for msg in messages if msg['role'] == 'tool']
                assert [msg['tool_call_id'] for msg in replies] == [f'page-{i}' for i in range(len(batches[scenario]))]
                return [msg['content'] for msg in replies], output

            values, display = run('lines', ['yes'] * 3)
            definition = next(t['function'] for t in recorded['lines'][0]['tools'] if t['function']['name'] == 'read')
            assert definition['parameters']['required'] == ['path']
            assert definition['parameters']['properties']['offset']['minimum'] == 1
            assert definition['parameters']['properties']['limit']['type'] == 'integer'
            assert 'up to 2 lines from lines.txt starting at line 2001 (50 KiB maximum)' in display
            assert values[0] == ''.join(f'line-{n}\n' for n in range(1, 2001)) + '\n\n[Showing lines 1-2000. Use offset=2001 to continue.]'
            assert values[1] == 'line-2001\nline-2002\n\n\n[Showing lines 2001-2002. Use offset=2003 to continue.]'
            assert values[2] == 'last-line\n\n[Showing lines 2003-2003 at end of file.]'

            values, _ = run('bytes', ['yes', 'yes'])
            assert values[0] == byte_page.decode() + '\n\n[Showing lines 1-2. Use offset=3 to continue.]'
            assert values[1] == 'tail\n\n\n[Showing lines 3-3 at end of file.]'

            values, _ = run('large', ['yes', 'yes'])
            assert values[0] == 'short prefix\n\n\n[Showing lines 1-1. Use offset=2 to continue.]'
            assert values[1].startswith('[Line 2 exceeds') and 'offset=3' in values[1]

            values, _ = run('edge', ['yes', 'yes', 'yes', 'yes', 'yes', 'no'])
            assert values[0].startswith('[Line 1 exceeds') and '\nx' not in values[0]
            assert values[1].startswith('next line\n') and values[2] == ''
            assert 'beyond the end' in values[3] and 'UTF-8' in values[4]
            assert values[5].startswith('Denied') and 'line-10' not in values[5]

            values, _ = run('invalid', [])
            assert all('offset must be a positive integer' in text for text in values[:3])
            assert all('limit must be a positive integer' in text for text in values[3:5])
            assert 'symlinks' in values[5] and 'do not disclose' not in values[5]
        finally:
            server.shutdown()
            worker.join()
    print('Paginated read tests passed')


if __name__ == '__main__':
    main()
