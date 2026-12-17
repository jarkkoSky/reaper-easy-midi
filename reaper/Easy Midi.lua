-- @description Easy Midi: step editor for REAPER
-- @version 0.1.0
-- @author jarkkoSky
-- @about
--   Opens the Easy Midi step editor in a browser through REAPER's web interface,
--   and inserts what you write there as a MIDI item on the selected track.
--   Run the action again to stop it. Needs a "Web browser interface" control
--   surface in Preferences > Control/OSC/web.

local SECTION = 'EasyMidi'
local PAGE = 'easy_midi.html'
local POLL = 0.15 -- seconds between checks for a request from the page

local Bridge = {}

-- Port of the first "Web browser interface" control surface, from reaper.ini.
-- Its lines look like: csurf_0=HTTP 0 8080 '' 'index.html' 0 ''
function Bridge.webPort(ini)
  for line in ini:gmatch('[^\r\n]+') do
    local port = line:match('^csurf_%d+=HTTP%s+%-?%d+%s+(%d+)')
    if port then return tonumber(port) end
  end
end

-- Payload: "|"-separated lines.
--   easymidi 1 | ppq 3360 | bpm 100 | length 13440 | meter 0 4 4 | note start length channel pitch velocity
function Bridge.parse(text)
  local song = {notes = {}, meters = {}}
  for line in text:gmatch('[^|]+') do
    local words = {}
    for w in line:gmatch('%S+') do words[#words + 1] = w end
    local key, n = words[1], {}
    for i = 2, #words do n[i - 1] = tonumber(words[i]) end
    if key == 'easymidi' then song.version = n[1]
    elseif key == 'ppq' then song.ppq = n[1]
    elseif key == 'bpm' then song.bpm = n[1]
    elseif key == 'length' then song.length = n[1]
    elseif key == 'meter' then song.meters[#song.meters + 1] = {at = n[1], num = n[2], den = n[3]}
    elseif key == 'note' then
      song.notes[#song.notes + 1] = {start = n[1], length = n[2], chan = n[3], pitch = n[4], vel = n[5]}
    end
  end
  if song.version ~= 1 then error('This version of the editor needs a newer Easy Midi script.') end
  if not (song.ppq and song.ppq > 0 and song.ppq < 1e6 and song.length and song.length > 0 and song.length < 1e12) then error('The pattern is empty.') end
  for _, v in ipairs(song.notes) do
    if not (v.start and v.length and v.chan and v.pitch and v.vel) then error('A note is incomplete.') end
    if v.start < 0 or v.chan < 0 or v.chan > 15 or v.pitch < 0 or v.pitch > 127 or v.vel < 1 or v.vel > 127
      or v.length <= 0 or not (v.start + v.length < 1e12) or v.chan % 1 ~= 0 or v.pitch % 1 ~= 0 or v.vel % 1 ~= 0 then
      error('A note is out of range.')
    end
  end
  return song
end

-- Writes the song as one MIDI item at the edit cursor, on the first selected track
-- or on a new "Easy Midi" track. Positions follow the project's tempo map in quarter notes.
function Bridge.insert(song)
  local r, proj = reaper, 0
  local track = r.GetSelectedTrack(proj, 0)
  r.Undo_BeginBlock2(proj)
  if not track then
    r.InsertTrackAtIndex(r.CountTracks(proj), true)
    track = r.GetTrack(proj, r.CountTracks(proj) - 1)
    r.GetSetMediaTrackInfo_String(track, 'P_NAME', 'Easy Midi', true)
    r.SetOnlyTrackSelected(track)
  end
  local startQN = r.TimeMap2_timeToQN(proj, r.GetCursorPosition())
  local item = r.CreateNewMIDIItemInProj(track, startQN, startQN + song.length / song.ppq, true)
  local take = item and r.GetActiveTake(item)
  if not take then
    r.Undo_EndBlock2(proj, 'Insert Easy Midi pattern', -1)
    error('REAPER could not create the MIDI item.')
  end
  r.GetSetMediaItemTakeInfo_String(take, 'P_NAME', 'Easy Midi', true)
  for _, v in ipairs(song.notes) do
    local s = r.MIDI_GetPPQPosFromProjQN(take, startQN + v.start / song.ppq)
    local e = r.MIDI_GetPPQPosFromProjQN(take, startQN + (v.start + v.length) / song.ppq)
    r.MIDI_InsertNote(take, false, false, s, e, v.chan, v.pitch, v.vel, true)
  end
  r.MIDI_Sort(take)
  r.Undo_EndBlock2(proj, 'Insert Easy Midi pattern', -1)
  r.UpdateArrange()
  local _, name = r.GetSetMediaTrackInfo_String(track, 'P_NAME', '', false)
  return #song.notes .. ' notes on ' .. (name ~= '' and name or 'track ' .. math.floor(r.GetMediaTrackInfo_Value(track, 'IP_TRACKNUMBER')))
end

-- The page writes part1..partN, then request = "<id> <N>". We answer in result = "<id> ok|error <message>".
function Bridge.handle()
  local r = reaper
  local request = r.GetExtState(SECTION, 'request')
  if request == '' then return end
  r.DeleteExtState(SECTION, 'request', false)
  local id, count = request:match('^(%S+)%s+(%d+)$')
  if not id then return end
  local parts = {}
  for i = 1, tonumber(count) do
    parts[i] = r.GetExtState(SECTION, 'part' .. i)
    r.DeleteExtState(SECTION, 'part' .. i, false)
  end
  local ok, message = pcall(function() return Bridge.insert(Bridge.parse(table.concat(parts))) end)
  if not ok then message = tostring(message):gsub('^.-:%d+: ', '') end
  r.SetExtState(SECTION, 'result', id .. (ok and ' ok ' or ' error ') .. message, false)
end

function Bridge.openPage()
  local r = reaper
  local file, ini = io.open(r.get_ini_file()), ''
  if file then ini = file:read('a') or ''; file:close() end
  local port = Bridge.webPort(ini)
  if not port then
    r.ShowMessageBox('Easy Midi runs in REAPER\'s web interface.\n\n'
      .. '1. Open Preferences > Control/OSC/web and click Add.\n'
      .. '2. Choose "Web browser interface", keep port 8080 and click OK.\n'
      .. '3. Run this action again.', 'Easy Midi', 0)
    return false
  end
  local url = 'http://localhost:' .. port .. '/' .. PAGE
  if r.CF_ShellExecute then r.CF_ShellExecute(url)
  elseif r.GetOS():match('^Win') then os.execute('start "" "' .. url .. '"')
  elseif r.GetOS():match('^OSX') or r.GetOS():match('^mac') then os.execute('open "' .. url .. '"')
  else os.execute('xdg-open "' .. url .. '" &') end
  return true
end

function Bridge.run()
  local r = reaper
  if not Bridge.openPage() then return end
  if r.set_action_options then r.set_action_options(1 | 4) end -- run again to stop; toggle on
  r.SetExtState(SECTION, 'bridge', 'ready', false)
  r.atexit(function()
    r.DeleteExtState(SECTION, 'bridge', false)
    if r.set_action_options then r.set_action_options(8) end
  end)
  local last = 0
  local function loop()
    local now = r.time_precise()
    if now - last >= POLL then last = now; Bridge.handle() end
    r.defer(loop)
  end
  loop()
end

if reaper and not EASY_MIDI_TEST then Bridge.run() end
return Bridge
