-- Run: lua tests/bridge_test.lua
package.path = 'tests/?.lua;' .. package.path
local M = require('mock_reaper')
local Bridge = dofile('reaper/Easy Midi.lua')

assert(Bridge.webPort("[reaper]\ncsurf_cnt=2\ncsurf_0=OSC 0 8000\ncsurf_1=HTTP 0 8080 '' 'index.html' 0 ''\n") == 8080)
assert(Bridge.webPort("csurf_0=HTTP 4 9001 'a:b' 'x.html' 0 ''") == 9001)
assert(Bridge.webPort('[reaper]\n') == nil)

-- Files a call the way the page does (the argument split into parts of `size`) and runs it.
local count, tab = 0, 'tab1' -- the browser tab that calls
local function call(name, arg, size, page)
  count = count + 1
  local id, parts = 'c' .. count, {}
  arg = arg or ''
  for i = 1, #arg, size or 900 do parts[#parts + 1] = arg:sub(i, i + (size or 900) - 1) end
  for i, p in ipairs(parts) do M.state['EasyMidi/arg' .. i] = p end
  M.state['EasyMidi/call'] = id .. ' ' .. name .. ' ' .. #parts .. ' ' .. (page or tab)
  Bridge.handle()
  assert(M.state['EasyMidi/call'] == nil and M.state['EasyMidi/arg1'] == nil, 'the call and its arguments are consumed')
  local answer = M.state['EasyMidi/answer']
  assert(answer:sub(1, #id + 1) == id .. ' ', 'answers this call')
  return answer:sub(#id + 2)
end
local function check(got, want) assert(got == want, ('got %q, want %q'):format(tostring(got), want)) end

-- One bar of 4/4: kick on beat 1 (drums, ch 10), C4 eighth note on beat 2 (ch 1).
local payload = 'easymidi 1|ppq 3360|bpm 100|length 13440|meter 0 4 4|note 0 1680 9 36 100|note 3360 1680 0 60 90'
local two = 'easymidi 1|ppq 3360|bpm 100|length 26880|meter 0 4 4|meter 13440 4 4|note 0 1680 9 36 100'

-- Until a page says it is ready, the script only asks for that.
check(call('sync', payload), 'error Easy Midi is starting.')
check(call('ready'), 'ok ')

-- First change of a page: no track selected, so a new "Easy Midi" track, at the start of the
-- edit cursor's bar. Cursor at 2.5 s = quarter note 5, in the bar that starts at quarter note 4.
M.cursor = 2.5
check(call('new', payload, 17), 'ok Easy Midi · 2 notes')
local item = M.items[1]
assert(item.startQN == 4 and item.endQN == 8 and item.track.name == 'Easy Midi')
local n = item.take.notes
assert(#n == 2)
assert(n[1].s == 0 and n[1].e == 480 and n[1].chan == 9 and n[1].pitch == 36 and n[1].vel == 100)
assert(n[2].s == 960 and n[2].e == 1440 and n[2].chan == 0 and n[2].pitch == 60 and n[2].vel == 90)
check(M.undo[#M.undo], 'Easy Midi: new item')
check(M.state['EasyMidi/linked'], item.guid)

-- Later changes rewrite the same item, even after the cursor and track selection moved.
M.cursor = 10
M.tracks[1].selected = false
local drums = M.addTrack('Drums', true)
check(call('sync', two), 'ok Easy Midi · 1 note')
assert(#M.items == 1 and item.startQN == 4 and item.endQN == 12 and #item.take.notes == 1)
check(M.undo[#M.undo], 'Easy Midi: edit')

-- "New item" starts another on the selected track at the cursor's bar; later changes go there.
check(call('new', payload), 'ok Drums · 2 notes')
assert(#M.items == 2 and M.items[2].startQN == 20 and M.items[2].track == drums)
check(call('sync', two), 'ok Drums · 1 note')
assert(#M.items == 2 and #M.items[2].take.notes == 1 and #item.take.notes == 1)

-- A new item where one is in the way goes after the track's last item, on a bar line.
M.cursor = 11
check(call('new', payload), 'ok Drums · 2 notes')
assert(#M.items == 3 and M.items[3].startQN == 28, 'after the item that ends at quarter note 28')

-- If the linked item was deleted in REAPER, the next change creates a new one.
M.items[3].deleted = true
check(call('sync', payload), 'ok Drums · 2 notes')
assert(#M.items == 4)

-- The same address reused for another item (a closed and reopened project) isn't written to.
M.items[4].guid = '{someone-else}'
check(call('sync', payload), 'ok Drums · 2 notes')
assert(#M.items == 5)

-- Errors come back to the page without stopping the script, and change nothing.
check(call('sync', 'easymidi 2|ppq 3360|length 10'), 'error This version of the editor needs a newer Easy Midi script.')
assert(call('sync', 'easymidi 1|ppq 3360|length 0'):match('^error The pattern is empty'))
check(call('sync', 'easymidi 1|ppq 3360|length 10|note 0 10 9 200 100'), 'error A note is out of range.')
check(call('sync', 'easymidi 1|ppq 3360|length 10|note -5 10 9 36 100'), 'error A note is out of range.')
check(call('sync', 'easymidi 1|ppq 3360|length 10|note 0 10 9 36.5 100'), 'error A note is out of range.')
check(call('sync', 'easymidi 1|ppq 3360|length 10|note 0 10'), 'error A note is incomplete.')
check(call('nonsense'), 'error This version of the editor needs a newer Easy Midi script.')
assert(#M.items == 5 and #M.items[5].take.notes == 2)

-- Opening the selected item: its notes in the editor's ticks, muted ones counted and left alone.
local keys = M.addTrack('Keys')
local opened = reaper.CreateNewMIDIItemInProj(keys, 40, 44, true)
reaper.MIDI_InsertNote(opened.take, false, false, 0, 960, 0, 60, 100)
reaper.MIDI_InsertNote(opened.take, false, true, 960, 1920, 0, 62, 100)
reaper.MIDI_InsertNote(opened.take, false, false, 1920, 2400, 0, 64, 80)
opened.ext['P_EXT:easymidi_groove'] = '58 16 40 30 7'
-- A page that says it is ready is sent what is selected (the Drums track), like a new window.
tab = 'tab3' -- a newly opened page
check(call('ready'), 'ok ')
check(call('transport', '4'):match('"open":(%d)'), '1')
check(call('transport', '4'):match('"open":(%d)'), '0', 'only once')
opened.selected = true
check(call('transport', '4'):match('"open":(%d)'), '1')
check(call('transport', '4'):match('"open":(%d)'), '0', 'only once')
check(call('open'), 'ok easymidi 1|ppq 3360|length 13440|meter 0 4 4|groove 58 16 40 30 7|resolution 960'
  .. '|note 0 3360 0 60 100|note 6720 1680 0 64 80|skipped 1|track ' .. keys.guid .. '|where Keys')
-- Edits now go to that item, and only replace the notes the editor showed.
check(call('sync', 'easymidi 1|ppq 3360|length 13440|meter 0 4 4|note 0 3360 0 67 100'), 'ok Keys · 1 note')
assert(#opened.take.notes == 2 and opened.take.notes[1].pitch == 67 and opened.take.notes[2].muted, 'the muted note stays')
check(opened.ext['P_EXT:easymidi_groove'], '')
-- Changed in REAPER: the next write is refused and the page is told to show the item again.
opened.take.notes[1].pitch = 50
assert(call('sync', 'easymidi 1|ppq 3360|length 13440|note 0 3360 0 69 100'):match('^error the item was changed in REAPER'))
check(call('transport', '4'):match('"open":(%d)'), '2')
check(call('transport', '4'):match('"open":(%d)'), '2', 'until it has been shown again')
assert(call('open'):match('note 0 3360 0 50 100'))
check(call('sync', 'easymidi 1|ppq 3360|length 13440|meter 0 4 4|note 0 3360 0 69 100'), 'ok Keys · 1 note')
-- Another browser tab that says it is ready takes over; the first one is turned away.
check(call('ready', nil, nil, 'tab2'), 'ok ')
check(call('transport', '4'), 'error Easy Midi is open in another browser tab.')
check(call('ready'), 'ok ')
check(call('transport', '4', nil, 'tab2'), 'error Easy Midi is open in another browser tab.')
-- A new page starts unlinked, so it never writes into an item it hasn't shown; it opens the selection.
check(M.state['EasyMidi/linked'], '')
opened.selected = true
check(call('transport', '4'):match('"open":(%d)'), '1')
assert(call('open'):match('^ok easymidi'))
-- A page that stayed open while the script was run again goes on as it was.
check(call('ready', 'again'), 'ok ')
check(call('transport', '4'):match('"open":(%d)'), '0')
check(M.state['EasyMidi/linked'], opened.guid)

-- Selecting the edited item's track away from its items keeps the item.
opened.selected = false
drums.selected, keys.selected = false, true
M.cursor = 30 -- quarter note 60, after all items
check(call('transport', '4'):match('"open":(%d)'), '0')
-- A selected track with no item under the cursor: empty bars, and the first note makes the item there.
keys.selected, drums.selected = false, true
check(call('transport', '4'):match('"open":(%d)'), '1')
check(call('open'), 'ok easymidi 1|ppq 3360|length 0|meter 0 4 4|new|track ' .. drums.guid .. '|where Drums')
check(call('sync', payload), 'ok Drums · 2 notes')
assert(#M.items == 7 and M.items[7].track == drums and M.items[7].startQN == 60)

-- Lanes: saved with the track and under its instrument, read back for the edited track, or
-- from the instrument for a track without its own.
drums.instrument = 'VSTi: Kit (Acme)'
check(call('track'), 'ok ' .. drums.guid .. '\nDrums\n')
check(call('lanes', drums.guid .. ' %5B%7B%22kind%22%3A0%7D%5D'), 'ok ')
check(drums.ext['P_EXT:easymidi_lanes'], '%5B%7B%22kind%22%3A0%7D%5D')
check(M.state['EasyMidi/lanes VSTi__Kit__Acme_'], '%5B%7B%22kind%22%3A0%7D%5D')
assert(M.persisted['EasyMidi/lanes VSTi__Kit__Acme_'] and M.dirty)
check(call('track'), 'ok ' .. drums.guid .. '\nDrums\n%5B%7B%22kind%22%3A0%7D%5D')
check(call('lanes', drums.guid .. ' <script>'), 'error The lanes could not be saved.')
check(call('lanes', '{gone} %5B%5D'), 'ok ')
local kit = M.addTrack('Kit 2')
kit.instrument = 'VSTi: Kit (Acme)'
drums.selected, kit.selected = false, true
assert(call('open'):find('|new|track ' .. kit.guid, 1, true))
check(call('track'), 'ok ' .. kit.guid .. '\nKit 2\n%5B%7B%22kind%22%3A0%7D%5D')

-- Transport: tempo, time signatures and play position from bar 1 (where the empty bars are).
M.cursor = 30
check(call('transport', '4 4 2'), 'ok {"state":0,"pos":null,"bpm":120,"meters":[[4,4],[4,4],[4,4]],"open":0}')
M.loop, M.sel, M.repeat_ = {1, 2}, {3, 4}, 0
check(call('play', '4 4'), 'ok playing')
assert(M.play == 1 and M.loop[1] == 32 and M.loop[2] == 34 and M.repeat_ == 1 and M.cursor == 32)
Bridge.onTimer() -- sees it playing
M.playPos = 33
check(call('transport', '4 4'), 'ok {"state":1,"pos":6,"bpm":120,"meters":[[4,4],[4,4]],"open":0}')
check(call('play', '0 4'), 'ok stopped')
Bridge.onTimer()
assert(M.loop[1] == 1 and M.loop[2] == 2 and M.sel[1] == 3 and M.repeat_ == 0 and M.cursor == 30, 'put back')

-- Running the action again finds the item it was writing to.
check(M.state['EasyMidi/linked'], '', 'empty bars: no item linked')
M.items[7].selected = true
assert(call('open'):match('^ok easymidi 1|ppq 3360|length 13440'))
check(M.state['EasyMidi/linked'], M.items[7].guid)
Bridge = dofile('reaper/Easy Midi.lua')
Bridge.relink()
check(call('transport', '4'), 'error Easy Midi is starting.')
check(call('ready', 'again'), 'ok ') -- the page that stayed open
check(call('sync', two), 'ok Drums · 1 note')
assert(#M.items == 7 and #M.items[7].take.notes == 1)
print('bridge tests passed')
