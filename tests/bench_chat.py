"""Optional offline growing-history benchmark, Python 3 on Linux."""
import hashlib
import json
import os
import statistics
import sys
import tempfile
import threading
import time
from test_model import Terminal, saved_json
from test_stream import Endpoint, Server


class Bench(Endpoint):
    def do_POST(self):
        data = self.rfile.read(int(self.headers['Content-Length']))
        self.server.digest.update(data)
        body = self.server.body
        self.send_response(200)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def measure(binary, directory, server):
    server.digest = hashlib.sha256()
    flags = ('--plain', '--no-stream', '--no-tools', '--no-session')
    app = Terminal(binary, directory, directory, flags=flags)
    try:
        app.expect(Terminal.prompt)
        start = time.monotonic()
        for turn in range(24):
            reply = app.command('turn %d' % turn)
            assert server.answer.encode() in reply, reply[:120]
        # Read the executable's own high water mark, not Python's pre-exec RSS.
        with open('/proc/%d/status' % app.child.pid) as status_file:
            peak = next(int(line.split()[1]) for line in status_file if line.startswith('VmHWM:'))
        app.send('/quit')
        _, status, resources = os.wait4(app.child.pid, 0)
        app.child.returncode = os.waitstatus_to_exitcode(status)
        assert not app.child.returncode
        return (time.monotonic() - start, resources.ru_utime + resources.ru_stime, peak,
                server.digest.hexdigest())
    finally:
        app.close()


def main():
    server = Server(('127.0.0.1', 0), Bench)
    server.answer = 'code = "sample"; ' * 1440
    server.body = json.dumps({'choices': [{'message': {'content': server.answer}}]}).encode()
    worker = threading.Thread(target=server.serve_forever, daemon=True)
    worker.start()
    try:
        with tempfile.TemporaryDirectory(prefix='pi98-bench-') as directory:
            saved_json(os.path.join(directory, 'models.json'), {'providers': {'fixture': {
                'api': 'openai-completions', 'models': [{'id': 'demo', 'contextWindow': 512000, 'maxTokens': 8192}],
                'baseUrl': 'http://127.0.0.1:%d/v1' % server.server_port}}})
            runs = {os.path.abspath(path): [] for path in sys.argv[1:]}
            for _ in range(5):
                for binary in runs:
                    runs[binary].append(measure(binary, directory, server))
            for binary, rows in runs.items():
                wall, cpu, rss, digests = zip(*rows)
                assert len(set(digests)) == 1
                print('%s: median wall %.3fs, CPU %.3fs, peak RSS %d KiB, request digest %s' %
                      (binary, statistics.median(wall), statistics.median(cpu), statistics.median(rss), digests[0]))
    finally:
        server.shutdown()
        server.server_close()
        worker.join()


if __name__ == '__main__':
    main()
