"""A stand-in for REAPER's web interface: serves the page from a flat web root like
reaper_www_root, answers /_/GET|SET|DEL/EXTSTATE, and runs the Lua bridge (against a mock
REAPER API, in one long-running Lua process) whenever the page files a call.
GET /items returns each MIDI item's notes, GET /reset starts over. Usage: python3 tests/mock_reaper_server.py PORT"""
import json, shutil, subprocess, sys, threading, urllib.parse
from http.server import ThreadingHTTPServer, BaseHTTPRequestHandler
from pathlib import Path

root = Path(__file__).resolve().parent.parent
files = {'/easy_midi.html': root / 'dist/index.html', '/easy_midi_kit.js': root / 'dist/kit/kit.js'}
state, items, lock = {'EasyMidi/bridge': 'v2'}, [], threading.Lock()
def start_lua():
    return subprocess.Popen([shutil.which('lua5.4') or 'lua', 'tests/serve_bridge.lua'], cwd=root, text=True,
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE)
lua = start_lua()

def run_bridge():
    lua.stdin.write(''.join(f'{k}\t{v}\n' for k, v in state.items()) + 'END\n')
    lua.stdin.flush()
    state.clear()
    items.clear()
    for line in iter(lua.stdout.readline, ''):
        line = line.rstrip('\n')
        if line == 'DONE':
            return
        kind, *rest = line.split('\t')
        if kind == 'state': state[rest[0]] = rest[1]
        if kind == 'item':
            values = [float(x) for x in rest[1].split()]
            items.append([values[i:i + 5] for i in range(0, len(values), 5)])
    raise RuntimeError('the Lua bridge stopped')

class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def reply(self, code, body, kind='text/plain'):
        self.send_response(code); self.send_header('Content-Type', kind)
        # Without a length, Node's fetch can trip on the body (undici "assert(!this.paused)").
        self.send_header('Content-Length', str(len(body))); self.end_headers(); self.wfile.write(body)
    def do_GET(self):
        if self.path == '/reset':  # a fresh REAPER: no tracks or items, the script just started
            global lua
            with lock:
                lua.kill(); lua.wait(); lua = start_lua()
                state.clear(); items.clear(); state['EasyMidi/bridge'] = 'v2'
            return self.reply(200, b'ok')
        if self.path == '/items':
            with lock: return self.reply(200, json.dumps(items).encode(), 'application/json')
        if self.path.startswith('/_/'):
            lines = []
            with lock:
                for command in self.path[3:].split(';'):
                    parts = command.split('/')
                    if parts[:2] == ['GET', 'EXTSTATE']:
                        s, k = map(urllib.parse.unquote, parts[2:4])
                        lines.append(f'EXTSTATE\t{s}\t{k}\t{state.get(s + "/" + k, "")}')
                    elif parts[:2] == ['SET', 'EXTSTATE']:
                        s, k, v = (urllib.parse.unquote(p) for p in (parts[2], parts[3], '/'.join(parts[4:])))
                        state[s + '/' + k] = v
                        if k == 'call': run_bridge()
                    elif parts[:2] == ['DEL', 'EXTSTATE']:
                        s, k = map(urllib.parse.unquote, parts[2:4])
                        state.pop(s + '/' + k, None)
            return self.reply(200, ('\n'.join(lines) + '\n').encode())
        f = files.get(self.path)
        if f: return self.reply(200, f.read_bytes(), 'text/html' if f.suffix == '.html' else 'text/javascript')
        self.reply(404, b'not found')

try:
    server = ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1])), Handler)
    print('ready', flush=True)  # the tests wait for this line rather than polling the port
    server.serve_forever()
finally:
    lua.kill()
