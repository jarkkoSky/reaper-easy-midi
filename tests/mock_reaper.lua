-- Minimal stand-in for REAPER's API, enough to run the Easy Midi bridge outside REAPER.
-- Tempo 120 everywhere, so 1 quarter note = 0.5 s; take PPQ is 960.
local M = {state = {}, tracks = {}, items = {}, cursor = 0, undo = {}}
local r = {}
function r.GetExtState(s, k) return M.state[s .. '/' .. k] or '' end
function r.SetExtState(s, k, v) M.state[s .. '/' .. k] = v end
function r.DeleteExtState(s, k) M.state[s .. '/' .. k] = nil end
function r.GetSelectedTrack(_, i) for _, t in ipairs(M.tracks) do if t.selected then return t end end end
function r.CountTracks() return #M.tracks end
function r.InsertTrackAtIndex(i) table.insert(M.tracks, i + 1, {name = '', number = i + 1}) end
function r.GetTrack(_, i) return M.tracks[i + 1] end
function r.SetOnlyTrackSelected(t) for _, v in ipairs(M.tracks) do v.selected = v == t end end
function r.GetSetMediaTrackInfo_String(t, key, v, set) if set then t.name = v end return true, t.name end
function r.GetMediaTrackInfo_Value(t) return t.number end
function r.GetCursorPosition() return M.cursor end
function r.TimeMap2_timeToQN(_, t) return t * 2 end
function r.CreateNewMIDIItemInProj(track, s, e, qn)
  assert(qn, 'expected quarter-note positions')
  local item = {track = track, startQN = s, endQN = e, take = {notes = {}}}
  M.items[#M.items + 1] = item
  return item
end
function r.GetActiveTake(item) item.take.item = item; return item.take end
function r.GetSetMediaItemTakeInfo_String(take, key, v) take.name = v return true, v end
function r.MIDI_GetPPQPosFromProjQN(take, qn) return (qn - take.item.startQN) * 960 end
function r.MIDI_InsertNote(take, sel, mute, s, e, chan, pitch, vel) take.notes[#take.notes + 1] = {s = s, e = e, chan = chan, pitch = pitch, vel = vel} end
function r.MIDI_Sort(take) table.sort(take.notes, function(a, b) return a.s < b.s or a.s == b.s and a.pitch < b.pitch end) end
function r.Undo_BeginBlock2() M.undo[#M.undo + 1] = 'begin' end
function r.Undo_EndBlock2(_, name) M.undo[#M.undo + 1] = name end
function r.UpdateArrange() end
reaper = r
EASY_MIDI_TEST = true
return M
