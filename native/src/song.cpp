#include "song.h"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <stdexcept>

#include "reaper_api.h"

namespace easymidi {

Song parseSong(const std::string &text) {
  Song song;
  std::stringstream lines(text);
  std::string line;
  while (std::getline(lines, line, '|')) {
    std::istringstream words(line);
    std::string key;
    words >> key;
    if (key == "easymidi") words >> song.version;
    else if (key == "ppq") words >> song.ppq;
    else if (key == "bpm") words >> song.bpm;
    else if (key == "length") words >> song.length;
    else if (key == "note") {
      Note n;
      double chan, pitch, vel;
      if (!(words >> n.start >> n.length >> chan >> pitch >> vel))
        throw std::runtime_error("A note is incomplete.");
      if (chan != std::floor(chan) || pitch != std::floor(pitch) || vel != std::floor(vel))
        throw std::runtime_error("A note is out of range.");
      n.chan = (int)std::max(-1.0, std::min(chan, 99.0));
      n.pitch = (int)std::max(-1.0, std::min(pitch, 999.0));
      n.vel = (int)std::max(-1.0, std::min(vel, 999.0));
      if (n.start < 0 || !(n.start + n.length < 1e12) || n.chan < 0 || n.chan > 15 || n.pitch < 0 || n.pitch > 127 || n.vel < 1 || n.vel > 127 || n.length <= 0)
        throw std::runtime_error("A note is out of range.");
      song.notes.push_back(n);
    }
  }
  if (song.version != 1) throw std::runtime_error("This version of the editor needs a newer Easy Midi extension.");
  if (!(song.ppq > 0 && song.ppq < 1e6 && song.length > 0 && song.length < 1e12)) throw std::runtime_error("The pattern is empty.");
  return song;
}

std::string insertSong(const Song &song) {
  ReaProject *proj = nullptr;
  MediaTrack *track = GetSelectedTrack(proj, 0);
  Undo_BeginBlock2(proj);
  if (!track) {
    InsertTrackAtIndex(CountTracks(proj), true);
    track = GetTrack(proj, CountTracks(proj) - 1);
    char name[] = "Easy Midi";
    GetSetMediaTrackInfo_String(track, "P_NAME", name, true);
    SetOnlyTrackSelected(track);
  }
  const double startQN = TimeMap2_timeToQN(proj, GetCursorPosition());
  const bool inQN = true;
  MediaItem *item = CreateNewMIDIItemInProj(track, startQN, startQN + song.length / song.ppq, &inQN);
  MediaItem_Take *take = item ? GetActiveTake(item) : nullptr;
  if (!take) {
    Undo_EndBlock2(proj, "Insert Easy Midi pattern", -1);
    throw std::runtime_error("REAPER could not create the MIDI item.");
  }
  char takeName[] = "Easy Midi";
  GetSetMediaItemTakeInfo_String(take, "P_NAME", takeName, true);
  for (const Note &n : song.notes) {
    const double s = MIDI_GetPPQPosFromProjQN(take, startQN + n.start / song.ppq);
    const double e = MIDI_GetPPQPosFromProjQN(take, startQN + (n.start + n.length) / song.ppq);
    const bool noSort = true;
    MIDI_InsertNote(take, false, false, s, e, n.chan, n.pitch, n.vel, &noSort);
  }
  MIDI_Sort(take);
  Undo_EndBlock2(proj, "Insert Easy Midi pattern", -1);
  UpdateArrange();

  char name[4096] = "";
  GetSetMediaTrackInfo_String(track, "P_NAME", name, false);
  std::string where = name[0] ? name : "track " + std::to_string((int)GetMediaTrackInfo_Value(track, "IP_TRACKNUMBER"));
  return std::to_string(song.notes.size()) + " notes on " + where;
}

} // namespace easymidi
