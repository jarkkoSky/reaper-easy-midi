-- @description Easy Midi: step editor for REAPER
-- @version 0.5.0
-- @author jarkkoSky
-- @about
--   Opens the Easy Midi step editor in a browser through REAPER's web interface.
--   It works like the Easy Midi extension, with no native code: every change you make is
--   written straight into a MIDI item, the editor follows the MIDI item or track you select,
--   REAPER's tempo, time signatures and play cursor, plays the bar through REAPER, and keeps
--   lane setups with each track. Run the action again to stop it. Needs a "Web browser
--   interface" control surface in Preferences > Control/OSC/web.

local SECTION = 'EasyMidi'
local PAGE = 'easy_midi.html'
-- What the script answers in ExtState "bridge" while it runs. The page talks to it only when
-- it knows this protocol: "call" = "<id> <name> <N> <page>" with the argument in arg1..argN,
-- answered in "answer" = "<id> ok <text>" or "<id> error <message>". <page> names the browser
-- tab: the script serves the tab that said "ready" last.
local PROTOCOL = 'v2'
local PPQ = 3360 -- the editor's ticks per quarter note

local Bridge = {}
local r = reaper

-- Port of the first "Web browser interface" control surface, from reaper.ini.
-- Its lines look like: csurf_0=HTTP 0 8080 '' 'index.html' 0 ''
function Bridge.webPort(ini)
  for line in ini:gmatch('[^\r\n]+') do
    local port = line:match('^csurf_%d+=HTTP%s+%-?%d+%s+(%d+)')
    if port then return tonumber(port) end
  end
end

-- A number as text with a decimal point whatever the locale, rounded to 6 decimals.
local function num(v)
  if v ~= v or v == math.huge or v == -math.huge then v = 0 end
  local text = ('%.6f'):format(v):gsub(',', '.'):gsub('%.?0+$', '')
  if text == '-0' or text == '' then text = '0' end
  return text
end
local function round(v) return math.floor(v + 0.5) end
local function int(v) return ('%d'):format(round(v)) end

-- Groove settings are numbers: anything else is dropped, so they can't break a payload line.
local function cleanGroove(text)
  local out = text:gsub('[^0-9%. ]', ''):gsub(' +', ' '):gsub('^ ', ''):gsub(' $', '')
  return out:sub(1, 100):gsub(' $', '')
end

-- Payload: "|"-separated lines, see reaperPayload() in dist/index.html.
--   easymidi 1 | ppq 3360 | bpm 100 | length 13440 | meter 0 4 4 | groove 58 16 40 30 7 | note start length channel pitch velocity
function Bridge.parse(text)
  local song = {notes = {}, groove = ''}
  for line in text:gmatch('[^|]+') do
    local key, rest = line:match('^%s*(%S+)%s*(.-)%s*$')
    local n = {}
    for w in (rest or ''):gmatch('%S+') do n[#n + 1] = tonumber(w) end
    if key == 'easymidi' then song.version = n[1]
    elseif key == 'ppq' then song.ppq = n[1]
    elseif key == 'bpm' then song.bpm = n[1]
    elseif key == 'length' then song.length = n[1]
    elseif key == 'groove' then song.groove = cleanGroove(rest)
    elseif key == 'note' then
      local v = {start = n[1], length = n[2], chan = n[3], pitch = n[4], vel = n[5]}
      if not (v.start and v.length and v.chan and v.pitch and v.vel) then error('A note is incomplete.', 0) end
      if v.start < 0 or not (v.start + v.length < 1e12) or v.chan < 0 or v.chan > 15 or v.pitch < 0 or v.pitch > 127
        or v.vel < 1 or v.vel > 127 or v.length <= 0 or v.chan % 1 ~= 0 or v.pitch % 1 ~= 0 or v.vel % 1 ~= 0 then
        error('A note is out of range.', 0)
      end
      song.notes[#song.notes + 1] = v
    end
  end
  if song.version ~= 1 then error('This version of the editor needs a newer Easy Midi script.', 0) end
  if not (song.ppq and song.ppq > 0 and song.ppq < 1e6 and song.length and song.length > 0 and song.length < 1e12) then
    error('The pattern is empty.', 0)
  end
  return song
end

---------------------------------------------------------------------------------------------
-- The linked item (port of native/src/song.cpp)

-- The item the editor writes to, its project and GUID. A pointer alone isn't enough: after a
-- project closes, the same address can come back as one of the user's own items.
local linked, linkedProject, linkedGuid
local heldCursor, heldProject = -1, nil
-- Where a new item goes: set when the editor shows empty bars for a selected track.
local newTrack, newQN = nil, 0
-- The linked item as the editor last wrote or read it, to notice changes made in REAPER.
local linkedState = ''
-- The editor must read the linked item again: changed in REAPER (no writes until it has), or
-- grown over notes it never had (writes go on).
local reloadPending, exposed = false, false
-- Told the page to show the changed item again, and it hasn't tried to yet.
local reloadAsked = false
local lastSelection = ''

local function project() return (r.EnumProjects(-1)) end

local function cursorTime()
  if heldCursor >= 0 and project() == heldProject then return heldCursor end
  return r.GetCursorPosition()
end

local function itemGuid(item) return select(2, r.GetSetMediaItemInfo_String(item, 'GUID', '', false)) end
local function trackGuid(track) return select(2, r.GetSetMediaTrackInfo_String(track, 'GUID', '', false)) end

-- Remembered outside the script too, so running the action again keeps writing to the same item.
local function remember()
  r.SetExtState(SECTION, 'linked', linked and linkedGuid or '', false)
end

local function midiTake(item)
  local take = item and r.GetActiveTake(item)
  if take and r.TakeIsMIDI(take) then return take end
end

local function linkedTake()
  local proj = project()
  if not linked or proj ~= linkedProject or not r.ValidatePtr2(proj, linked, 'MediaItem*') or itemGuid(linked) ~= linkedGuid then
    return nil
  end
  return midiTake(linked)
end

local function stateOf(item, take)
  local _, hash = r.MIDI_GetHash(take, true, '')
  return table.concat({hash, num(r.GetMediaItemInfo_Value(item, 'D_POSITION')), num(r.GetMediaItemInfo_Value(item, 'D_LENGTH')),
    num(r.GetMediaItemTakeInfo_Value(take, 'D_STARTOFFS'))}, ' ')
end

local function link(item)
  linked, linkedProject, linkedGuid = item, project(), itemGuid(item)
  remember()
end

-- Finds the item a previous run of the script was writing to, by its GUID.
function Bridge.relink()
  local guid = r.GetExtState(SECTION, 'linked')
  if guid == '' then return end
  for i = 0, r.CountMediaItems(0) - 1 do
    local item = r.GetMediaItem(0, i)
    if itemGuid(item) == guid then
      link(item)
      local take = midiTake(item)
      if take then linkedState = stateOf(item, take) end
      return
    end
  end
end

-- Replaces the take's notes in the first `shown` ticks from startQN with the song's. Muted notes
-- and notes outside that range, which the editor doesn't show, stay as they are. Positions are
-- rounded to ticks the same way openSelection() does.
local function writeNotes(take, startQN, song, shown)
  local _, count = r.MIDI_CountEvts(take)
  for i = count - 1, 0, -1 do
    local ok, _, muted, s = r.MIDI_GetNote(take, i)
    if ok then
      local tick = round((r.MIDI_GetProjQNFromPPQPos(take, s) - startQN) * PPQ)
      if not muted and tick >= 0 and tick < shown then r.MIDI_DeleteNote(take, i) end
    end
  end
  for _, v in ipairs(song.notes) do
    -- Whole take ticks, the fraction dropped: the page relies on notes coming back no later
    -- than written (see ungroove() in dist/index.html).
    local s = math.floor(r.MIDI_GetPPQPosFromProjQN(take, startQN + v.start / song.ppq) + 1e-6)
    local e = math.floor(r.MIDI_GetPPQPosFromProjQN(take, startQN + (v.start + v.length) / song.ppq) + 1e-6)
    r.MIDI_InsertNote(take, false, false, s, e, v.chan, v.pitch, v.vel, true)
  end
  r.MIDI_Sort(take)
end

local GROOVE = 'P_EXT:easymidi_groove'
local function storeGroove(item, groove) r.GetSetMediaItemInfo_String(item, GROOVE, groove, true) end
local function grooveOf(item)
  local ok, value = r.GetSetMediaItemInfo_String(item, GROOVE, '', false)
  return ok and cleanGroove(value) or ''
end

-- The start of the bar qn is in (atOrAfter false) or the first bar line at or after qn (true).
local function barLine(qn, atOrAfter)
  local _, start, finish = r.TimeMap_QNToMeasures(0, qn)
  if finish - qn < 1e-6 then return finish end
  if atOrAfter and qn - start > 1e-6 then return finish end
  return start
end

-- Where a new item goes on track: the start of the bar cursorQN is in, unless an item on the
-- track is in the way there, then the first bar line after the track's last item.
local function newItemStart(track, lengthQN, cursorQN)
  local start = barLine(cursorQN, false)
  local blocked, lastEnd = false, 0
  for i = 0, r.CountTrackMediaItems(track) - 1 do
    local item = r.GetTrackMediaItem(track, i)
    local pos = r.GetMediaItemInfo_Value(item, 'D_POSITION')
    local s = r.TimeMap2_timeToQN(0, pos)
    local e = r.TimeMap2_timeToQN(0, pos + r.GetMediaItemInfo_Value(item, 'D_LENGTH'))
    if s < start + lengthQN - 1e-6 and e > start + 1e-6 then blocked = true end
    lastEnd = math.max(lastEnd, e)
  end
  return blocked and barLine(lastEnd, true) or start
end

local function createItem(song)
  local planned = newTrack and r.ValidatePtr2(0, newTrack, 'MediaTrack*')
  local track = planned and newTrack or r.GetSelectedTrack(0, 0)
  local cursorQN = planned and newQN or r.TimeMap2_timeToQN(0, cursorTime())
  newTrack = nil
  r.Undo_BeginBlock2(0)
  if not track then
    r.InsertTrackAtIndex(r.CountTracks(0), true)
    track = r.GetTrack(0, r.CountTracks(0) - 1)
    r.GetSetMediaTrackInfo_String(track, 'P_NAME', 'Easy Midi', true)
    r.SetOnlyTrackSelected(track)
  end
  -- Empty bars shown for a selected track go where they were shown, unless an item was put there since.
  local startQN = newItemStart(track, planned and 1e-3 or song.length / song.ppq, cursorQN)
  local item = r.CreateNewMIDIItemInProj(track, startQN, startQN + song.length / song.ppq, true)
  local take = item and r.GetActiveTake(item)
  if take then
    r.GetSetMediaItemTakeInfo_String(take, 'P_NAME', 'Easy Midi', true)
    writeNotes(take, startQN, song, song.length)
    storeGroove(item, song.groove)
  end
  r.Undo_EndBlock2(0, 'Easy Midi: new item', -1)
  if not take then error('REAPER could not create the MIDI item.', 0) end
  return item
end

-- The track's name, or "Track 3" for an unnamed one.
local function trackLabel(track)
  local _, name = r.GetSetMediaTrackInfo_String(track, 'P_NAME', '', false)
  if name == '' then name = 'Track ' .. int(r.GetMediaTrackInfo_Value(track, 'IP_TRACKNUMBER')) end
  return name
end

-- What the editor follows: the first selected MIDI item. With none, the first selected track
-- and its MIDI item under the edit cursor, if it has one.
local function currentSelection()
  for i = 0, r.CountSelectedMediaItems(0) - 1 do
    local item = r.GetSelectedMediaItem(0, i)
    if midiTake(item) then return {item = item, track = r.GetMediaItem_Track(item)} end
  end
  local found = {track = r.GetSelectedTrack(0, 0)}
  if not found.track then return found end
  local cursor = cursorTime()
  for i = 0, r.CountTrackMediaItems(found.track) - 1 do
    local item = r.GetTrackMediaItem(found.track, i)
    local position = r.GetMediaItemInfo_Value(item, 'D_POSITION')
    if position <= cursor and cursor < position + r.GetMediaItemInfo_Value(item, 'D_LENGTH') and midiTake(item) then
      found.item = item
      break
    end
  end
  return found
end

local function selectionKey(s)
  if s.item then return 'item ' .. itemGuid(s.item) end
  if s.track then return 'track ' .. trackGuid(s.track) end
  return ''
end

-- Bars from startQN for length ticks, each in REAPER's time signature at its start.
local function meterLines(startQN, length)
  local out, at, bars = {}, 0, 0
  while bars == 0 or at < length do
    if bars == 999 then error('The item is too long for Easy Midi (999 bars at most).', 0) end
    -- Half a tick into the bar, so rounding can't land just before a time signature change.
    local n, d = r.TimeMap_GetTimeSigAtTime(0, r.TimeMap2_QNToTime(0, startQN + (at + 0.5) / PPQ))
    if not n or n < 1 or n > 32 or not d or d < 1 or d > 32 or (d & (d - 1)) ~= 0 then n, d = 4, 4 end
    out[#out + 1] = '|meter ' .. int(at) .. ' ' .. int(n) .. ' ' .. int(d)
    at = at + n * 4 * PPQ / d
    bars = bars + 1
  end
  return table.concat(out)
end

function Bridge.unlink()
  linked = nil
  reloadPending, exposed = false, false
  newTrack = nil
  remember()
end

-- Writes the song into the linked item, replacing its notes and length. With no linked item
-- (or once it was deleted), creates one on the first selected track, or on a new "Easy Midi"
-- track. Returns e.g. "Drums · 9 notes".
function Bridge.sync(song)
  -- Never copy an item from another project tab into this one (a closed tab is no longer one).
  if linked and linkedProject ~= project() and r.ValidatePtr2(0, linkedProject, 'ReaProject*')
    and r.ValidatePtr2(linkedProject, linked, 'MediaItem*') and itemGuid(linked) == linkedGuid then
    error('the item you are editing is in another project tab. Select an item or track here to edit it.', 0)
  end
  local grew = false
  local take = linkedTake()
  if take then
    -- Changed in REAPER since the editor read it: never write over that. The editor shows it again.
    if reloadPending or stateOf(linked, take) ~= linkedState then
      error('the item was changed in REAPER. Easy Midi shows it again.', 0)
    end
    local position = r.GetMediaItemInfo_Value(linked, 'D_POSITION')
    local startQN = r.TimeMap2_timeToQN(0, position)
    local length = round((r.TimeMap2_timeToQN(0, position + r.GetMediaItemInfo_Value(linked, 'D_LENGTH')) - startQN) * PPQ)
    -- Notes hidden past the item's end that a longer item would show: the editor never had
    -- them, so it reads the item again after this write.
    if song.length > length + 0.5 then
      local _, count = r.MIDI_CountEvts(take)
      for i = 0, count - 1 do
        local ok, _, muted, s = r.MIDI_GetNote(take, i)
        if ok and not muted then
          local tick = round((r.MIDI_GetProjQNFromPPQPos(take, s) - startQN) * PPQ)
          if tick >= length and tick < song.length then grew = true break end
        end
      end
    end
    -- Only notes the editor showed are replaced: those within the item's length before this write.
    writeNotes(take, startQN, song, length)
    storeGroove(linked, song.groove)
    if math.abs(song.length - length) >= 0.5 then r.MIDI_SetItemExtents(linked, startQN, startQN + song.length / song.ppq) end
    r.Undo_OnStateChange_Item(0, 'Easy Midi: edit', linked)
  else
    link(createItem(song))
  end
  take = linkedTake()
  if take then linkedState = stateOf(linked, take) end
  exposed = exposed or grew
  r.UpdateArrange()
  local n = #song.notes
  return trackLabel(r.GetMediaItem_Track(linked)) .. ' · ' .. n .. (n == 1 and ' note' or ' notes')
end

-- Links the editor to what is selected in REAPER and returns it for the page:
--   easymidi 1 | ppq 3360 | length L | meter ... | groove ... | resolution N | note ... | skipped 2 | track {GUID} | where Drums
-- A selected track without a MIDI item at the cursor gives one empty bar and the line "new".
function Bridge.openSelection()
  local selection = currentSelection()
  -- Nothing selected: reload the item being edited, if there is one in this project tab.
  if not selection.track and linkedTake() then selection = {item = linked, track = r.GetMediaItem_Track(linked)} end
  if not selection.track then error('Select a MIDI item or a track in REAPER first.', 0) end
  local about = '|track ' .. trackGuid(selection.track) .. '|where ' .. trackLabel(selection.track):gsub('|', '/')
  local take = midiTake(selection.item)
  if not take then
    -- No MIDI item here yet: empty bars, and the first change creates one where they are shown.
    local startQN = newItemStart(selection.track, 1e-3, r.TimeMap2_timeToQN(0, cursorTime()))
    local meters = meterLines(startQN, 0)
    Bridge.unlink()
    newTrack, newQN = selection.track, startQN
    lastSelection = selectionKey(selection)
    return 'easymidi 1|ppq 3360|length 0' .. meters .. '|new' .. about
  end
  local item = selection.item
  local position, seconds = r.GetMediaItemInfo_Value(item, 'D_POSITION'), r.GetMediaItemInfo_Value(item, 'D_LENGTH')
  local startQN = r.TimeMap2_timeToQN(0, position)
  local endQN = r.TimeMap2_timeToQN(0, position + seconds)
  local length = round((endQN - startQN) * PPQ)
  if not (length > 0) then error('The selected item has no length.', 0) end
  if r.GetMediaItemInfo_Value(item, 'B_LOOPSRC') ~= 0 then
    local source, inQN = r.GetMediaSourceLength(r.GetMediaItemTake_Source(take))
    local rate = r.GetMediaItemTakeInfo_Value(take, 'D_PLAYRATE')
    local offset = r.GetMediaItemTakeInfo_Value(take, 'D_STARTOFFS')
    local offsetQN = r.TimeMap2_timeToQN(0, position + offset) - startQN
    local shown = (inQN and (endQN - startQN + offsetQN) or (seconds + offset)) * (rate > 0 and rate or 1)
    if source > 0 and shown > source * 1.0001 + 1e-6 then
      error('Easy Midi can\'t edit a looped item yet. Turn off Loop source in its item properties, or trim it to one loop.', 0)
    end
  end
  local out = {'easymidi 1|ppq 3360|length ' .. int(length) .. meterLines(startQN, length)}
  local groove = grooveOf(item)
  -- With a groove, the take's ticks per quarter note too: notes come back rounded to them.
  if groove ~= '' then
    out[#out + 1] = '|groove ' .. groove .. '|resolution '
      .. int(r.MIDI_GetPPQPosFromProjQN(take, startQN + 1) - r.MIDI_GetPPQPosFromProjQN(take, startQN))
  end
  local _, count = r.MIDI_CountEvts(take)
  local skipped = 0
  for i = 0, count - 1 do
    local ok, _, muted, s, e, chan, pitch, vel = r.MIDI_GetNote(take, i)
    if ok then
      local start = round((r.MIDI_GetProjQNFromPPQPos(take, s) - startQN) * PPQ)
      local finish = round((r.MIDI_GetProjQNFromPPQPos(take, e) - startQN) * PPQ)
      if start >= 0 and start < length then -- hidden by the item's edges: kept, not shown
        if muted or chan < 0 or chan > 15 or pitch < 0 or pitch > 127 then skipped = skipped + 1
        else
          out[#out + 1] = '|note ' .. int(start) .. ' ' .. int(math.max(1, finish - start)) .. ' ' .. chan .. ' ' .. pitch .. ' '
            .. math.max(1, math.min(vel, 127))
        end
      end
    end
  end
  link(item)
  newTrack = nil
  lastSelection = selectionKey(selection)
  linkedState = stateOf(item, take)
  reloadPending, exposed = false, false
  out[#out + 1] = '|skipped ' .. skipped .. about
  return table.concat(out)
end

-- The track of the item being edited, or of the empty bars shown for a track.
local function editedTrack()
  if linkedTake() then return r.GetMediaItem_Track(linked) end
  if newTrack and r.ValidatePtr2(0, newTrack, 'MediaTrack*') then return newTrack end
end


-- 0: nothing to do. 1: REAPER's selection moved to an item or track other than the one being
-- edited, or the item grew over notes the editor never had: open it. 2: the item being edited
-- was changed in REAPER: show it again, dropping changes not yet written.
function Bridge.selectionChanged()
  local take = linkedTake()
  if take then
    -- Until the editor tries to read it again: an answer the page never got mustn't leave it stuck.
    if reloadPending and reloadAsked then return 2 end
    local state = stateOf(linked, take)
    if state ~= linkedState then
      linkedState = state
      reloadPending, reloadAsked = true, true -- until openSelection() has read it
      return 2
    end
    if exposed then
      exposed = false
      return 1
    end
  end
  local selection = currentSelection()
  local key = selectionKey(selection)
  if key == lastSelection then return 0 end
  lastSelection = key
  if not selection.track then return 0 end -- nothing selected: keep what the editor shows
  -- Still on the item being edited, or on its track away from other items.
  if linkedTake() and (selection.item == linked or (not selection.item and r.GetMediaItem_Track(linked) == selection.track)) then
    return 0
  end
  return 1
end

-- Where bar 1 of the editor is in REAPER, in quarter notes.
local function anchorQN()
  if linkedTake() then return r.TimeMap2_timeToQN(0, r.GetMediaItemInfo_Value(linked, 'D_POSITION')) end
  if newTrack and r.ValidatePtr2(0, newTrack, 'MediaTrack*') then return newQN end
  local track = r.GetSelectedTrack(0, 0)
  if track then return newItemStart(track, 1e-3, r.TimeMap2_timeToQN(0, cursorTime())) end
  return barLine(r.TimeMap2_timeToQN(0, cursorTime()), false)
end

---------------------------------------------------------------------------------------------
-- Drum maps per track (port of native/src/lanes.cpp)

local LANES = 'P_EXT:easymidi_lanes'
local MAX_LANES = 60000

local function validLanes(encoded)
  return #encoded > 0 and #encoded <= MAX_LANES and not encoded:find("[^%w%%%-_%.!~%*'%(%)]")
end

-- ExtState key for the track's instrument, e.g. "lanes VSTi_MT_PowerDrumKit". Empty without one.
local function instrumentKey(track)
  local fx = r.TrackFX_GetInstrument(track)
  if fx < 0 then return '' end
  local ok, name = r.TrackFX_GetFXName(track, fx, '')
  if not ok or name == '' then return '' end
  return 'lanes ' .. name:gsub('[^%w]', '_')
end

-- request is "guid lanes" from the page. Saves the lanes with that track of the active project
-- and under its instrument's name. Touches no item and adds no undo point.
function Bridge.saveLanes(request)
  local guid, encoded = request:match('^(%S*) ?(.*)$')
  if not validLanes(encoded) then error('The lanes could not be saved.', 0) end
  for i = 0, r.CountTracks(0) - 1 do
    local track = r.GetTrack(0, i)
    if trackGuid(track) == guid then
      r.GetSetMediaTrackInfo_String(track, LANES, encoded, true)
      local key = instrumentKey(track)
      if key ~= '' then r.SetExtState(SECTION, key, encoded, true) end
      r.MarkProjectDirty(0)
      return ''
    end
  end
  return '' -- deleted, or another project tab: nothing to save to
end

-- "guid\nname\nlanes" for the edited or first selected track; lanes are the track's own, or
-- else those saved for its instrument, or else empty. Empty with no track.
function Bridge.trackLanes()
  local track = editedTrack() or r.GetSelectedTrack(0, 0)
  if not track then return '' end
  local _, lanes = r.GetSetMediaTrackInfo_String(track, LANES, '', false)
  if not validLanes(lanes or '') then
    local key = instrumentKey(track)
    local saved = key ~= '' and r.GetExtState(SECTION, key) or ''
    lanes = validLanes(saved) and saved or ''
  end
  local name = trackLabel(track):gsub('[\r\n]', ' ')
  return trackGuid(track) .. '\n' .. name .. '\n' .. lanes
end

---------------------------------------------------------------------------------------------
-- Transport (port of native/src/transport.cpp)

local saved = {active = false}

local function restore()
  local s = saved
  saved = {active = false}
  heldCursor = -1
  if not s.project or not r.ValidatePtr2(0, s.project, 'ReaProject*') then return end
  r.GetSet_LoopTimeRange2(s.project, true, false, s.selStart, s.selEnd, false)
  r.GetSet_LoopTimeRange2(s.project, true, true, s.loopStart, s.loopEnd, false)
  r.GetSetRepeatEx(s.project, s.repeat_)
  r.SetEditCurPos2(s.project, s.cursor, false, false)
end

-- JSON for the page: {"state":..,"pos":..,"bpm":..,"meters":[[num,den],...],"open":N}, the bars
-- laid end to end with the given lengths in quarter notes from bar 1. "open" is selectionChanged().
function Bridge.transport(barLengths, follow)
  local proj = project()
  local playState = r.GetPlayStateEx(proj)
  local anchor = anchorQN()
  local _, _, bpm = r.TimeMap_GetTimeSigAtTime(proj, r.TimeMap2_QNToTime(proj, anchor))
  local out = {'{"state":', int(playState), ',"pos":',
    (playState & 3) ~= 0 and num(r.TimeMap2_timeToQN(proj, r.GetPlayPositionEx(proj)) - anchor) or 'null',
    ',"bpm":', num(bpm), ',"meters":['}
  local qn = anchor
  for j = 1, math.min(#barLengths, 10000) do
    local n, d = r.TimeMap_GetTimeSigAtTime(proj, r.TimeMap2_QNToTime(proj, qn + 1e-6))
    out[#out + 1] = (j > 1 and ',[' or '[') .. int(n) .. ',' .. int(d) .. ']'
    qn = qn + barLengths[j]
  end
  out[#out + 1] = '],"open":' .. (follow and Bridge.selectionChanged() or 0) .. '}'
  return table.concat(out)
end

-- Stops REAPER if it is playing. Otherwise loops startQN..startQN+lengthQN (from bar 1).
function Bridge.toggleLoop(startQN, lengthQN)
  local proj = project()
  local playState = r.GetPlayStateEx(proj)
  if (playState & 1) ~= 0 then
    r.OnStopButtonEx(proj)
    return 'stopped'
  end
  if not (lengthQN and lengthQN > 0 and startQN and startQN == startQN and math.abs(startQN) < 1e12 and lengthQN < 1e12) then
    return 'stopped'
  end
  if (playState & 2) ~= 0 then r.OnStopButtonEx(proj) end -- paused: Play would resume there
  if saved.active and saved.project ~= proj then restore() end
  local anchor = anchorQN()
  if not saved.active then
    local s = {active = true, project = proj}
    s.loopStart, s.loopEnd = r.GetSet_LoopTimeRange2(proj, false, true, 0, 0, false)
    s.selStart, s.selEnd = r.GetSet_LoopTimeRange2(proj, false, false, 0, 0, false)
    s.repeat_ = r.GetSetRepeatEx(proj, -1)
    s.cursor = r.GetCursorPosition()
    saved = s
    -- Moving the edit cursor to the bar must not move where the editor's bar 1 is.
    heldCursor, heldProject = s.cursor, proj
  end
  saved.sawPlaying, saved.waited = false, 0
  local start = r.TimeMap2_QNToTime(proj, anchor + startQN)
  local finish = r.TimeMap2_QNToTime(proj, anchor + startQN + lengthQN)
  r.GetSet_LoopTimeRange2(proj, true, true, start, finish, false)
  r.GetSetRepeatEx(proj, 1)
  r.SetEditCurPos2(proj, start, false, false)
  r.OnPlayButtonEx(proj)
  return 'playing'
end

-- Once a loop started by toggleLoop() stops, by any means, puts things back as they were.
function Bridge.onTimer()
  if not saved.active then return end
  local valid = r.ValidatePtr2(0, saved.project, 'ReaProject*')
  local playing = valid and (r.GetPlayStateEx(saved.project) & 3) ~= 0
  if playing then saved.sawPlaying = true
  else
    saved.waited = saved.waited + 1
    -- Give playback a moment (about 2 s of defer cycles) to start before taking it as stopped.
    if not valid or saved.sawPlaying or saved.waited > 60 then restore() end
  end
end

function Bridge.restoreNow() if saved.active then restore() end end

---------------------------------------------------------------------------------------------
-- Calls from the page

local function numbers(text)
  local out = {}
  for w in text:gmatch('%S+') do out[#out + 1] = tonumber(w) or 0/0 end
  return out
end

local pageReady, owner = false, nil
local OTHER_TAB = 'Easy Midi is open in another browser tab.'
-- The answer until a page has said ready, e.g. right after the action was run again.
local NOT_READY = 'Easy Midi is starting.'
local calls = {}
function calls.sync(arg) return Bridge.sync(Bridge.parse(arg)) end
function calls.new(arg)
  local song = Bridge.parse(arg)
  Bridge.unlink()
  return Bridge.sync(song)
end
function calls.open()
  reloadAsked = false
  return Bridge.openSelection()
end
function calls.track() return Bridge.trackLanes() end
function calls.lanes(arg) return Bridge.saveLanes(arg) end
function calls.transport(arg) return Bridge.transport(numbers(arg), pageReady) end
function calls.play(arg)
  local n = numbers(arg)
  return Bridge.toggleLoop(n[1], n[2])
end
-- The page has loaded. Like the extension's window when it opens, it then shows what is
-- selected in REAPER: the next transport answer says "open". "again": a page that stayed open
-- while the script was run again goes on with what it shows, and follows later changes.
function calls.ready(arg, page)
  local same = page == owner
  pageReady, owner = true, page
  -- The page's own ready again (its answer went missing) changes nothing either.
  if arg == 'again' or same then
    lastSelection = selectionKey(currentSelection())
  else
    -- A new page never writes into an item it hasn't shown: it opens one, or starts a new one.
    Bridge.unlink()
    lastSelection = ''
  end
  return ''
end

-- Runs the call the page filed in ExtState, if any, and answers it.
function Bridge.handle()
  local call = r.GetExtState(SECTION, 'call')
  if call == '' then return end
  r.DeleteExtState(SECTION, 'call', false)
  local id, name, count, page = call:match('^(%S+) (%a+) (%d+) ?(%S*)$')
  if not id then return end
  local parts = {}
  for i = 1, tonumber(count) do
    parts[i] = r.GetExtState(SECTION, 'arg' .. i)
    r.DeleteExtState(SECTION, 'arg' .. i, false)
  end
  local fn = calls[name]
  local ok, result = pcall(function()
    if not fn then error('This version of the editor needs a newer Easy Midi script.', 0) end
    if name ~= 'ready' and not owner then error(NOT_READY, 0) end
    if name ~= 'ready' and page ~= owner then error(OTHER_TAB, 0) end
    return fn(table.concat(parts), page)
  end)
  if not ok then result = tostring(result):gsub('^.-:%d+: ', '') end
  r.SetExtState(SECTION, 'answer', id .. (ok and ' ok ' or ' error ') .. tostring(result), false)
end

-- The web interface's port, or nil after telling the user how to add one.
function Bridge.port()
  local file, ini = io.open(r.get_ini_file()), ''
  if file then ini = file:read('a') or ''; file:close() end
  local port = Bridge.webPort(ini)
  if not port then
    r.ShowMessageBox('Easy Midi runs in REAPER\'s web interface.\n\n'
      .. '1. Open Preferences > Control/OSC/web and click Add.\n'
      .. '2. Choose "Web browser interface", keep port 8080 and click OK.\n'
      .. '3. Run this action again.', 'Easy Midi', 0)
  end
  return port
end

function Bridge.openPage(port)
  local url = 'http://localhost:' .. port .. '/' .. PAGE
  if r.CF_ShellExecute then r.CF_ShellExecute(url)
  elseif r.GetOS():match('^Win') then os.execute('start "" "' .. url .. '"')
  elseif r.GetOS():match('^OSX') or r.GetOS():match('^mac') then os.execute('open "' .. url .. '"')
  else os.execute('xdg-open "' .. url .. '" &') end
end

function Bridge.run()
  local port = Bridge.port()
  if not port then return end
  if r.set_action_options then r.set_action_options(1 | 4) end -- run again to stop; toggle on
  -- A call an open page filed while the script was stopped is answered too: "starting", so
  -- the page says ready at once.
  Bridge.relink()
  r.SetExtState(SECTION, 'bridge', PROTOCOL, false)
  r.atexit(function()
    Bridge.restoreNow()
    r.DeleteExtState(SECTION, 'bridge', false)
    if r.set_action_options then r.set_action_options(8) end
  end)
  -- An editor tab still open from an earlier run finds the script within about 3 s (it checks
  -- that often). Open one only if none does, so running the action never makes a second tab.
  local openAt = r.time_precise() + 3.5
  local function loop()
    Bridge.handle()
    Bridge.onTimer()
    if openAt and (pageReady or r.time_precise() >= openAt) then
      if not pageReady then Bridge.openPage(port) end
      openAt = nil
    end
    r.defer(loop)
  end
  loop()
end

if reaper and not EASY_MIDI_TEST then Bridge.run() end
return Bridge
