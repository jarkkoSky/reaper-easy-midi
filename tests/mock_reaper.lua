-- Minimal stand-in for REAPER's API, enough to run the Easy Midi bridge outside REAPER.
-- Tempo 120 and 4/4 everywhere, so 1 quarter note = 0.5 s and a bar is 4 quarter notes; take PPQ is 960.
local M = {state = {}, tracks = {}, items = {}, cursor = 0, undo = {}, project = 'project 1', play = 0, playPos = 0,
  loop = {0, 0}, sel = {0, 0}, repeat_ = 0, persisted = {}}
local r = {}
local guids = 0
local function guid() guids = guids + 1 return ('{%08d-0000-0000-0000-000000000000}'):format(guids) end

function r.GetExtState(s, k) return M.state[s .. '/' .. k] or '' end
function r.SetExtState(s, k, v, persist) M.state[s .. '/' .. k] = v if persist then M.persisted[s .. '/' .. k] = true end end
function r.DeleteExtState(s, k) M.state[s .. '/' .. k] = nil end

-- Tracks
function M.addTrack(name, selected)
  local t = {name = name or '', guid = guid(), ext = {}, selected = selected}
  M.tracks[#M.tracks + 1] = t
  return t
end
function r.GetSelectedTrack(_, i) for _, t in ipairs(M.tracks) do if t.selected then return t end end end
function r.CountTracks() return #M.tracks end
function r.InsertTrackAtIndex(i) table.insert(M.tracks, i + 1, {name = '', guid = guid(), ext = {}}) end
function r.GetTrack(_, i) return M.tracks[i + 1] end
function r.SetOnlyTrackSelected(t) for _, v in ipairs(M.tracks) do v.selected = v == t end end
function r.GetSetMediaTrackInfo_String(t, key, v, set)
  if key == 'GUID' then return true, t.guid end
  if key == 'P_NAME' then if set then t.name = v end return true, t.name end
  if set then t.ext[key] = v return true, v end
  return t.ext[key] ~= nil, t.ext[key] or ''
end
function r.GetMediaTrackInfo_Value(t)
  for i, v in ipairs(M.tracks) do if v == t then return i end end
end
function r.TrackFX_GetInstrument(t) return t.instrument and 0 or -1 end
function r.TrackFX_GetFXName(t) return true, t.instrument end
function r.MarkProjectDirty() M.dirty = true end

-- Time: 120 BPM, 4/4
function r.GetCursorPosition() return M.cursor end
function r.TimeMap2_timeToQN(_, t) return t * 2 end
function r.TimeMap2_QNToTime(_, qn) return qn / 2 end
function r.TimeMap_QNToMeasures(_, qn)
  local bar = math.floor(qn / 4 + 1e-9)
  return bar + 1, bar * 4, bar * 4 + 4
end
function r.TimeMap_GetTimeSigAtTime() return 4, 4, 120 end

-- Items: positions in quarter notes (startQN, endQN)
local function itemsOn(track)
  local list = {}
  for _, item in ipairs(M.items) do if item.track == track and not item.deleted then list[#list + 1] = item end end
  return list
end
function r.CreateNewMIDIItemInProj(track, s, e, qn)
  assert(qn, 'expected quarter-note positions')
  local item = {track = track, startQN = s, endQN = e, take = {notes = {}}, guid = '{item-' .. (#M.items + 1) .. '}', ext = {}}
  item.take.item = item
  M.items[#M.items + 1] = item
  return item
end
function r.CountMediaItems() return #M.items end
function r.GetMediaItem(_, i) return M.items[i + 1] end
function r.CountTrackMediaItems(track) return #itemsOn(track) end
function r.GetTrackMediaItem(track, i) return itemsOn(track)[i + 1] end
function r.CountSelectedMediaItems()
  local n = 0
  for _, item in ipairs(M.items) do if item.selected and not item.deleted then n = n + 1 end end
  return n
end
function r.GetSelectedMediaItem(_, i)
  for _, item in ipairs(M.items) do
    if item.selected and not item.deleted then
      if i == 0 then return item end
      i = i - 1
    end
  end
end
function r.GetActiveTake(item) return item.take end
function r.TakeIsMIDI() return true end
function r.GetMediaItem_Track(item) return item.track end
function r.GetMediaItemInfo_Value(item, key)
  if key == 'D_POSITION' then return item.startQN / 2 end
  if key == 'D_LENGTH' then return (item.endQN - item.startQN) / 2 end
  if key == 'B_LOOPSRC' then return 0 end
  error('mock: ' .. key)
end
function r.GetMediaItemTakeInfo_Value(_, key) assert(key == 'D_STARTOFFS' or key == 'D_PLAYRATE') return key == 'D_PLAYRATE' and 1 or 0 end
function r.GetSetMediaItemInfo_String(item, key, v, set)
  if key == 'GUID' then return true, item.guid end
  if set then item.ext[key] = v return true, v end
  return item.ext[key] ~= nil, item.ext[key] or ''
end
function r.GetSetMediaItemTakeInfo_String(take, key, v) take.name = v return true, v end
function r.MIDI_SetItemExtents(item, s, e) item.startQN, item.endQN = s, e return true end
function r.ValidatePtr2(_, p, kind)
  if kind == 'MediaItem*' then for _, item in ipairs(M.items) do if item == p and not item.deleted then return true end end end
  if kind == 'MediaTrack*' then for _, t in ipairs(M.tracks) do if t == p then return true end end end
  if kind == 'ReaProject*' then return p == M.project end
  return false
end

-- MIDI: take ticks are 960 per quarter note from the item's start
function r.MIDI_GetPPQPosFromProjQN(take, qn) return (qn - take.item.startQN) * 960 end
function r.MIDI_GetProjQNFromPPQPos(take, ppq) return take.item.startQN + ppq / 960 end
function r.MIDI_InsertNote(take, sel, mute, s, e, chan, pitch, vel) take.notes[#take.notes + 1] = {s = s, e = e, chan = chan, pitch = pitch, vel = vel, muted = mute} end
function r.MIDI_Sort(take) table.sort(take.notes, function(a, b) return a.s < b.s or a.s == b.s and a.pitch < b.pitch end) end
function r.MIDI_CountEvts(take) return 1, #take.notes, 0, 0 end
function r.MIDI_DeleteNote(take, i) table.remove(take.notes, i + 1) return true end
function r.MIDI_GetNote(take, i)
  local n = take.notes[i + 1]
  if not n then return false end
  return true, false, n.muted or false, n.s, n.e, n.chan, n.pitch, n.vel
end
function r.MIDI_GetHash(take)
  local parts = {}
  for _, n in ipairs(take.notes) do parts[#parts + 1] = table.concat({n.s, n.e, n.chan, n.pitch, n.vel, tostring(n.muted)}, ',') end
  return true, table.concat(parts, ';')
end

-- Undo
function r.Undo_BeginBlock2() M.undo[#M.undo + 1] = 'begin' end
function r.Undo_EndBlock2(_, name) M.undo[#M.undo + 1] = name end
function r.Undo_OnStateChange_Item(_, name) M.undo[#M.undo + 1] = name end
function r.UpdateArrange() end
function r.EnumProjects() return M.project end

-- Transport
function r.GetPlayStateEx() return M.play end
function r.GetPlayPositionEx() return M.playPos end
function r.OnStopButtonEx() M.play = 0 end
function r.OnPlayButtonEx() M.play = 1 end
function r.GetSet_LoopTimeRange2(_, set, loop, s, e)
  local range = loop and M.loop or M.sel
  if set then range[1], range[2] = s, e end
  return range[1], range[2]
end
function r.GetSetRepeatEx(_, v) if v >= 0 then M.repeat_ = v end return M.repeat_ end
function r.SetEditCurPos2(_, t) M.cursor = t end

reaper = r
EASY_MIDI_TEST = true
return M
