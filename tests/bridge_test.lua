-- Run: lua tests/bridge_test.lua
package.path = 'tests/?.lua;' .. package.path
local M = require('mock_reaper')
local Bridge = dofile('reaper/Easy Midi.lua')

assert(Bridge.webPort("[reaper]\ncsurf_cnt=2\ncsurf_0=OSC 0 8000\ncsurf_1=HTTP 0 8080 '' 'index.html' 0 ''\n") == 8080)
assert(Bridge.webPort("csurf_0=HTTP 4 9001 'a:b' 'x.html' 0 ''") == 9001)
assert(Bridge.webPort('[reaper]\n') == nil)

-- One bar of 4/4: kick on beat 1 (drums, ch 10), C4 eighth note on beat 2 (ch 1).
local payload = 'easymidi 1|ppq 3360|bpm 100|length 13440|meter 0 4 4|note 0 1680 9 36 100|note 3360 1680 0 60 90'
local function send(id, text, size, new)
  local parts = {}
  for i = 1, #text, size do parts[#parts + 1] = text:sub(i, i + size - 1) end
  for i, p in ipairs(parts) do M.state['EasyMidi/part' .. i] = p end
  M.state['EasyMidi/request'] = id .. ' ' .. #parts .. (new == true and ' new' or new and ' ' .. new or '')
  Bridge.handle()
  return M.state['EasyMidi/result']
end
local function check(got, want) assert(got == want, ('got %q, want %q'):format(tostring(got), want)) end

-- First change: no track selected, so a new "Easy Midi" track. Cursor at 2 s = quarter note 4.
M.cursor = 2
check(send('a1', payload, 17), 'a1 ok Easy Midi · 2 notes')
assert(M.state['EasyMidi/request'] == nil and M.state['EasyMidi/part1'] == nil, 'request and parts are consumed')
local item = M.items[1]
assert(item.startQN == 4 and item.endQN == 8 and item.track.name == 'Easy Midi')
local n = item.take.notes
assert(#n == 2)
assert(n[1].s == 0 and n[1].e == 480 and n[1].chan == 9 and n[1].pitch == 36 and n[1].vel == 100)
assert(n[2].s == 960 and n[2].e == 1440 and n[2].chan == 0 and n[2].pitch == 60 and n[2].vel == 90)
check(M.undo[#M.undo], 'Easy Midi: new item')

-- Later changes rewrite the same item, even after the cursor and track selection moved.
M.cursor = 10
M.tracks[1].selected = false
M.tracks[2] = {name = 'Drums', number = 2, selected = true}
local two = 'easymidi 1|ppq 3360|bpm 100|length 26880|meter 0 4 4|meter 13440 4 4|note 0 1680 9 36 100'
check(send('b2', two, 1000), 'b2 ok Easy Midi · 1 note')
assert(#M.items == 1 and item.startQN == 4 and item.endQN == 12 and #item.take.notes == 1)
check(M.undo[#M.undo], 'Easy Midi: edit')

-- "New item" starts another at the cursor on the selected track; later changes go there.
check(send('c3', payload, 1000, true), 'c3 ok Drums · 2 notes')
assert(#M.items == 2 and M.items[2].startQN == 20 and M.items[2].track.name == 'Drums')
check(send('d4', two, 1000), 'd4 ok Drums · 1 note')
assert(#M.items == 2 and #M.items[2].take.notes == 1 and #item.take.notes == 1)

-- If the linked item was deleted in REAPER, the next change creates a new one.
M.items[2].deleted = true
check(send('e5', payload, 1000), 'e5 ok Drums · 2 notes')
assert(#M.items == 3)

-- The same address reused for another item (a closed and reopened project) isn't written to.
M.items[3].guid = '{someone-else}'
check(send('k11', payload, 1000), 'k11 ok Drums · 2 notes')
assert(#M.items == 4)
-- Another project tab is active: a new item there, not a write into the other tab.
M.project = 'project 2'
check(send('l12', two, 1000), 'l12 ok Drums · 1 note')
assert(#M.items == 5 and #M.items[4].take.notes == 2)

-- Errors come back to the page without stopping the script, and change nothing.
check(send('f6', 'easymidi 2|ppq 3360|length 10', 1000), 'f6 error This version of the editor needs a newer Easy Midi script.')
assert(send('g7', 'easymidi 1|ppq 3360|length 0', 1000):match('^g7 error The pattern is empty'))
check(send('h8', 'easymidi 1|ppq 3360|length 10|note 0 10 9 200 100', 1000), 'h8 error A note is out of range.')
check(send('i9', 'easymidi 1|ppq 3360|length 10|note -5 10 9 36 100', 1000), 'i9 error A note is out of range.')
check(send('j10', 'easymidi 1|ppq 3360|length 10|note 0 10 9 36.5 100', 1000), 'j10 error A note is out of range.')
assert(#M.items == 5 and #M.items[5].take.notes == 1)

-- A request the page gave up on: "unless" makes a new item only if that request was never handled.
check(send('m13', payload, 1000, 'unless l12'), 'm13 ok Drums · 2 notes')
assert(#M.items == 5 and #M.items[5].take.notes == 2, 'l12 was handled: same item')
check(send('n14', payload, 1000, 'unless lost1,lost2'), 'n14 ok Drums · 2 notes')
assert(#M.items == 6, 'neither was handled: a new item')
check(send('o15', two, 1000, 'unless lost3,n14'), 'o15 ok Drums · 1 note')
assert(#M.items == 6 and #M.items[6].take.notes == 1, 'one of them was handled: same item')
-- A request that failed made nothing, so it doesn't count as handled.
assert(send('p16', 'easymidi 1|ppq 3360|length 10|note 0 10 9 200 100', 1000, 'new'):match('^p16 error'))
check(send('q17', payload, 1000, 'unless p16'), 'q17 ok Drums · 2 notes')
assert(#M.items == 7, 'p16 failed: a new item')
print('bridge tests passed')
