-- Run: lua tests/bridge_test.lua
package.path = 'tests/?.lua;' .. package.path
local M = require('mock_reaper')
local Bridge = dofile('reaper/Easy Midi.lua')

assert(Bridge.webPort("[reaper]\ncsurf_cnt=2\ncsurf_0=OSC 0 8000\ncsurf_1=HTTP 0 8080 '' 'index.html' 0 ''\n") == 8080)
assert(Bridge.webPort("csurf_0=HTTP 4 9001 'a:b' 'x.html' 0 ''") == 9001)
assert(Bridge.webPort('[reaper]\n') == nil)

-- One bar of 4/4: kick on beat 1 (drums, ch 10), C4 eighth note on beat 2 (ch 1).
local payload = 'easymidi 1|ppq 3360|bpm 100|length 13440|meter 0 4 4|note 0 1680 9 36 100|note 3360 1680 0 60 90'
local function send(id, text, size)
  local parts = {}
  for i = 1, #text, size do parts[#parts + 1] = text:sub(i, i + size - 1) end
  for i, p in ipairs(parts) do M.state['EasyMidi/part' .. i] = p end
  M.state['EasyMidi/request'] = id .. ' ' .. #parts
  Bridge.handle()
end

-- No track selected: a new "Easy Midi" track is created. Cursor at 2 s = quarter note 4.
M.cursor = 2
send('a1', payload, 17)
assert(M.state['EasyMidi/result'] == 'a1 ok 2 notes on Easy Midi', M.state['EasyMidi/result'])
assert(M.state['EasyMidi/request'] == nil and M.state['EasyMidi/part1'] == nil, 'request and parts are consumed')
local item = M.items[1]
assert(item.startQN == 4 and item.endQN == 8 and item.track.name == 'Easy Midi')
local n = item.take.notes
assert(#n == 2)
assert(n[1].s == 0 and n[1].e == 480 and n[1].chan == 9 and n[1].pitch == 36 and n[1].vel == 100)
assert(n[2].s == 960 and n[2].e == 1440 and n[2].chan == 0 and n[2].pitch == 60 and n[2].vel == 90)
assert(M.undo[#M.undo] == 'Insert Easy Midi pattern')

-- Selected track is used.
M.tracks[1].selected = false
M.tracks[2] = {name = 'Drums', number = 2, selected = true}
send('b2', payload, 1000)
assert(M.state['EasyMidi/result'] == 'b2 ok 2 notes on Drums', M.state['EasyMidi/result'])
assert(M.items[2].track.name == 'Drums')

-- Errors come back to the page without stopping the script.
send('c3', 'easymidi 2|ppq 3360|length 10', 1000)
assert(M.state['EasyMidi/result'] == 'c3 error This version of the editor needs a newer Easy Midi script.', M.state['EasyMidi/result'])
send('d4', 'easymidi 1|ppq 3360|length 0', 1000)
assert(M.state['EasyMidi/result']:match('^d4 error The pattern is empty'))
send('e5', 'easymidi 1|ppq 3360|length 10|note 0 10 9 200 100', 1000)
assert(M.state['EasyMidi/result'] == 'e5 error A note is out of range.', M.state['EasyMidi/result'])
send('f6', 'easymidi 1|ppq 3360|length 10|note -5 10 9 36 100', 1000)
assert(M.state['EasyMidi/result'] == 'f6 error A note is out of range.')
send('g7', 'easymidi 1|ppq 3360|length 10|note 0 10 9 36.5 100', 1000)
assert(M.state['EasyMidi/result'] == 'g7 error A note is out of range.')
assert(#M.items == 2)
print('bridge tests passed')
