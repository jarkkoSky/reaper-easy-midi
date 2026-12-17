"""A stand-in for REAPER's web interface: serves the page from a flat web root like
reaper_www_root, answers /_/GET|SET/EXTSTATE, and runs the Lua bridge (against a mock
REAPER API) whenever the page files a request. Usage: python3 tests/mock_reaper_server.py PORT"""
import json, shutil, subprocess, sys, urllib.parse
from http.server import ThreadingHTTPServer, BaseHTTPRequestHandler
from pathlib import Path

root = Path(__file__).resolve().parent.parent
files = {'/easy_midi.html': root / 'dist/index.html', '/easy_midi_kit.js': root / 'dist/kit/kit.js'}
state, inserted = {'EasyMidi/bridge': 'ready'}, []

def run_bridge():
    text = ''.join(f'{k}\t{v}\n' for k, v in state.items())
    run = subprocess.run([shutil.which('lua5.4') or 'lua', 'tests/handle_once.lua'], input=text, capture_output=True, text=True, cwd=root)
    if run.returncode:
        sys.stderr.write(run.stderr)
        raise RuntimeError('the Lua bridge failed')
    out = run.stdout
    state.clear()
    for line in out.splitlines():
        kind, *rest = line.split('\t')
        if kind == 'state': state[rest[0]] = rest[1]
        if kind == 'note': inserted.append([float(x) for x in rest])

class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def reply(self, code, body, kind='text/plain'):
        self.send_response(code); self.send_header('Content-Type', kind); self.end_headers(); self.wfile.write(body)
    def do_GET(self):
        if self.path == '/inserted':
            return self.reply(200, json.dumps(inserted).encode(), 'application/json')
        if self.path.startswith('/_/'):
            lines = []
            for command in self.path[3:].split(';'):
                parts = command.split('/')
                if parts[:2] == ['GET', 'EXTSTATE']:
                    s, k = map(urllib.parse.unquote, parts[2:4])
                    lines.append(f'EXTSTATE\t{s}\t{k}\t{state.get(s + "/" + k, "")}')
                elif parts[:2] == ['SET', 'EXTSTATE']:
                    s, k, v = (urllib.parse.unquote(p) for p in (parts[2], parts[3], '/'.join(parts[4:])))
                    state[s + '/' + k] = v
                    if k == 'request': run_bridge()
            return self.reply(200, ('\n'.join(lines) + '\n').encode())
        f = files.get(self.path)
        if f: return self.reply(200, f.read_bytes(), 'text/html' if f.suffix == '.html' else 'text/javascript')
        self.reply(404, b'not found')

ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1])), Handler).serve_forever()
