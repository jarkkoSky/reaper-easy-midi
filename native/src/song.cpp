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

namespace {

// The linked item, the project it is in and its GUID. A pointer alone isn't enough: after a
// project closes, the same address can come back as one of the user's own items.
MediaItem *g_item = nullptr;
ReaProject *g_project = nullptr;
std::string g_guid;
double g_heldCursor = -1;
ReaProject *g_heldProject = nullptr;

double cursorTime() {
  return g_heldCursor >= 0 && EnumProjects(-1, nullptr, 0) == g_heldProject ? g_heldCursor : GetCursorPosition();
}

std::string guidOf(MediaItem *item) {
  char guid[64] = "";
  GetSetMediaItemInfo_String(item, "GUID", guid, false);
  return guid;
}

void writeNotes(MediaItem_Take *take, double startQN, const Song &song) {
  int count = 0;
  MIDI_CountEvts(take, &count, nullptr, nullptr);
  while (count > 0) MIDI_DeleteNote(take, --count);
  for (const Note &n : song.notes) {
    const double s = MIDI_GetPPQPosFromProjQN(take, startQN + n.start / song.ppq);
    const double e = MIDI_GetPPQPosFromProjQN(take, startQN + (n.start + n.length) / song.ppq);
    const bool noSort = true;
    MIDI_InsertNote(take, false, false, s, e, n.chan, n.pitch, n.vel, &noSort);
  }
  MIDI_Sort(take);
}

MediaItem_Take *linkedTake() {
  ReaProject *project = EnumProjects(-1, nullptr, 0);
  if (!g_item || project != g_project || !ValidatePtr2(project, g_item, "MediaItem*") || guidOf(g_item) != g_guid)
    return nullptr;
  MediaItem_Take *take = GetActiveTake(g_item);
  return take && TakeIsMIDI(take) ? take : nullptr;
}

// The start of the bar qn is in (atOrAfter false) or the first bar line at or after qn (true).
// A qn within rounding error of a bar line counts as on it.
double barLine(ReaProject *proj, double qn, bool atOrAfter) {
  double start = qn, end = qn;
  TimeMap_QNToMeasures(proj, qn, &start, &end);
  if (end - qn < 1e-6) return end;
  return atOrAfter && qn - start > 1e-6 ? end : start;
}

// Where a new item goes on track: the start of the bar the edit cursor is in, unless an item
// on the track is in the way there, then the first bar line after the track's last item.
double newItemStart(ReaProject *proj, MediaTrack *track, double lengthQN) {
  const double start = barLine(proj, TimeMap2_timeToQN(proj, cursorTime()), false);
  bool blocked = false;
  double lastEnd = 0;
  for (int i = 0, n = CountTrackMediaItems(track); i < n; ++i) {
    MediaItem *item = GetTrackMediaItem(track, i);
    const double pos = GetMediaItemInfo_Value(item, "D_POSITION");
    const double s = TimeMap2_timeToQN(proj, pos);
    const double e = TimeMap2_timeToQN(proj, pos + GetMediaItemInfo_Value(item, "D_LENGTH"));
    if (s < start + lengthQN - 1e-6 && e > start + 1e-6) blocked = true;
    lastEnd = std::max(lastEnd, e);
  }
  return blocked ? barLine(proj, lastEnd, true) : start;
}

MediaItem *createItem(const Song &song) {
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
  const double startQN = newItemStart(proj, track, song.length / song.ppq);
  const bool inQN = true;
  MediaItem *item = CreateNewMIDIItemInProj(track, startQN, startQN + song.length / song.ppq, &inQN);
  MediaItem_Take *take = item ? GetActiveTake(item) : nullptr;
  if (take) {
    char takeName[] = "Easy Midi";
    GetSetMediaItemTakeInfo_String(take, "P_NAME", takeName, true);
    writeNotes(take, startQN, song);
  }
  Undo_EndBlock2(proj, "Easy Midi: new item", -1);
  if (!take) throw std::runtime_error("REAPER could not create the MIDI item.");
  return item;
}

} // namespace

std::string syncSong(const Song &song) {
  if (MediaItem_Take *take = linkedTake()) {
    const double startQN = TimeMap2_timeToQN(nullptr, GetMediaItemInfo_Value(g_item, "D_POSITION"));
    MIDI_SetItemExtents(g_item, startQN, startQN + song.length / song.ppq);
    writeNotes(take, startQN, song);
    Undo_OnStateChange_Item(nullptr, "Easy Midi: edit", g_item);
  } else {
    g_item = createItem(song);
    g_project = EnumProjects(-1, nullptr, 0);
    g_guid = guidOf(g_item);
  }
  UpdateArrange();
  MediaTrack *track = GetMediaItem_Track(g_item);
  char name[4096] = "";
  GetSetMediaTrackInfo_String(track, "P_NAME", name, false);
  std::string where = name[0] ? name : "Track " + std::to_string((int)GetMediaTrackInfo_Value(track, "IP_TRACKNUMBER"));
  const size_t n = song.notes.size();
  return where + " · " + std::to_string(n) + (n == 1 ? " note" : " notes");
}

void unlink() { g_item = nullptr; }

double anchorQN() {
  if (linkedTake()) return TimeMap2_timeToQN(nullptr, GetMediaItemInfo_Value(g_item, "D_POSITION"));
  // Where the first sync will put the item: on the selected track, or on a new track.
  if (MediaTrack *track = GetSelectedTrack(nullptr, 0)) return newItemStart(nullptr, track, 1e-3);
  return barLine(nullptr, TimeMap2_timeToQN(nullptr, cursorTime()), false);
}

void holdCursor(double time) {
  g_heldCursor = time;
  g_heldProject = EnumProjects(-1, nullptr, 0);
}

} // namespace easymidi
