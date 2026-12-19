#include "song.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <sstream>
#include <stdexcept>

#include "reaper_api.h"

namespace easymidi {

namespace {
// Groove settings are numbers: anything else is dropped, so they can't break a payload line.
std::string cleanGroove(const std::string &text) {
  std::string out;
  for (char c : text) {
    if ((c >= '0' && c <= '9') || c == '.') out += c;
    else if (c == ' ' && !out.empty() && out.back() != ' ') out += c;
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out.substr(0, 100);
}
// Mute and solo words like "m9:38 s0:60": anything else is dropped.
std::string cleanMix(const std::string &text) {
  std::string out;
  for (char c : text) {
    if ((c >= '0' && c <= '9') || c == ':' || c == 'm' || c == 's') out += c;
    else if (c == ' ' && !out.empty() && out.back() != ' ') out += c;
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out.substr(0, 2000);
}
} // namespace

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
    else if (key == "groove") {
      std::string value;
      std::getline(words, value);
      song.groove = cleanGroove(value);
    }
    else if (key == "mix") {
      std::string value;
      std::getline(words, value);
      song.mix = cleanMix(value);
    }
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
      int muted = 0;
      if (words >> muted) n.muted = muted == 1;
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

// The notes Easy Midi wrote muted for the editor's mute and solo buttons, each as its start in
// take ticks and channel * 128 + pitch. Other muted notes were muted in REAPER: the editor leaves
// them alone. Kept with the item in P_EXT:easymidi_silent, easymidi_silent1, ... (3000 characters each).
using Silent = std::set<std::pair<long long, int>>;
std::string silentKey(int part) { return "P_EXT:easymidi_silent" + (part ? std::to_string(part) : ""); }
Silent silentOf(MediaItem *item) {
  Silent out;
  for (int part = 0;; ++part) {
    char value[4096] = "";
    if (!GetSetMediaItemInfo_String(item, silentKey(part).c_str(), value, false) || !value[0]) return out;
    std::istringstream words(value);
    std::string word;
    while (words >> word) {
      long long at = 0;
      int key = 0;
      if (std::sscanf(word.c_str(), "%lld:%d", &at, &key) == 2 && key >= 0 && key < 16 * 128) out.insert({at, key});
    }
  }
}
void storeSilent(MediaItem *item, const Silent &silent) {
  std::vector<std::string> parts(1);
  for (const auto &[at, key] : silent) {
    const std::string word = std::to_string(at) + ':' + std::to_string(key);
    if (parts.back().size() + word.size() + 1 > 3000) parts.emplace_back();
    parts.back() += (parts.back().empty() ? "" : " ") + word;
  }
  // Parts the list used before and no longer needs are cleared.
  for (int part = 0;; ++part) {
    char old[4096] = "";
    const bool had = GetSetMediaItemInfo_String(item, silentKey(part).c_str(), old, false) && old[0];
    if (part >= (int)parts.size() && !had) break;
    std::string value = part < (int)parts.size() ? parts[part] : "";
    GetSetMediaItemInfo_String(item, silentKey(part).c_str(), &value[0], true);
  }
}
bool isSilent(const Silent &silent, double ppq, int chan, int pitch) {
  return silent.count({std::llround(ppq), chan * 128 + pitch}) > 0;
}

// Replaces the take's notes in the first `shown` ticks (3360 per quarter note) from startQN with
// the song's. Notes muted in REAPER and notes outside that range, which the editor doesn't show,
// stay as they are. Positions are rounded to ticks the same way openSelection() does.
void writeNotes(MediaItem *item, MediaItem_Take *take, double startQN, const Song &song, double shown) {
  const Silent silent = silentOf(item);
  Silent nowSilent;
  int count = 0;
  MIDI_CountEvts(take, &count, nullptr, nullptr);
  while (count-- > 0) {
    bool muted = false;
    double s = 0;
    int chan = 0, pitch = 0;
    if (!MIDI_GetNote(take, count, nullptr, &muted, &s, nullptr, &chan, &pitch, nullptr)) continue;
    const bool ours = muted && isSilent(silent, s, chan, pitch);
    const double tick = std::round((MIDI_GetProjQNFromPPQPos(take, s) - startQN) * 3360);
    if ((!muted || ours) && tick >= 0 && tick < shown) MIDI_DeleteNote(take, count);
    else if (ours) nowSilent.insert({std::llround(s), chan * 128 + pitch}); // outside the range: still ours
  }
  for (const Note &n : song.notes) {
    // Whole take ticks, the fraction dropped: the page relies on notes coming back no later than
    // written (see ungroove() in dist/index.html). 1e-6 keeps a tick that floating point put just under.
    const double s = std::floor(MIDI_GetPPQPosFromProjQN(take, startQN + n.start / song.ppq) + 1e-6);
    const double e = std::floor(MIDI_GetPPQPosFromProjQN(take, startQN + (n.start + n.length) / song.ppq) + 1e-6);
    const bool noSort = true;
    MIDI_InsertNote(take, false, n.muted, s, e, n.chan, n.pitch, n.vel, &noSort);
    if (n.muted) nowSilent.insert({std::llround(s), n.chan * 128 + n.pitch});
  }
  MIDI_Sort(take);
  storeSilent(item, nowSilent);
}

const char *kGrooveKey = "P_EXT:easymidi_groove";
// Keeps the song's groove with the item (an empty one clears it), in the same undo point as its notes.
void storeGroove(MediaItem *item, const std::string &groove) {
  std::string value = groove;
  GetSetMediaItemInfo_String(item, kGrooveKey, &value[0], true);
}
std::string grooveOf(MediaItem *item) {
  char value[4096] = ""; // REAPER's getter assumes a large buffer
  if (!GetSetMediaItemInfo_String(item, kGrooveKey, value, false)) return "";
  return cleanGroove(value);
}
const char *kMixKey = "P_EXT:easymidi_mix";
void storeMix(MediaItem *item, const std::string &mix) {
  std::string value = mix;
  GetSetMediaItemInfo_String(item, kMixKey, &value[0], true);
}
std::string mixOf(MediaItem *item) {
  char value[4096] = "";
  if (!GetSetMediaItemInfo_String(item, kMixKey, value, false)) return "";
  return cleanMix(value);
}

// Where a new item goes: set when the editor shows empty bars for a selected track.
MediaTrack *g_newTrack = nullptr;
double g_newQN = 0;
// Where the edit cursor last put the empty bars for g_newTrack, as selectionChanged() saw it.
double g_seenNewQN = 0;

// The linked item as the editor last wrote or read it, to notice changes made in REAPER.
std::string g_linkedState;
// The editor must read the linked item again: changed in REAPER (no writes until it has), or
// grown over notes it never had (writes go on).
bool g_reloadPending = false, g_exposed = false;
std::string stateOf(MediaItem *item, MediaItem_Take *take) {
  char hash[128] = "";
  MIDI_GetHash(take, true, hash, sizeof(hash));
  std::ostringstream out;
  out.precision(12);
  out << hash << ' ' << GetMediaItemInfo_Value(item, "D_POSITION") << ' ' << GetMediaItemInfo_Value(item, "D_LENGTH") << ' '
      << GetMediaItemTakeInfo_Value(take, "D_STARTOFFS");
  return out.str();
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

// Where a new item goes on track: the start of the bar cursorQN (the edit cursor) is in, unless an item
// on the track is in the way there, then the first bar line after the track's last item.
double newItemStart(ReaProject *proj, MediaTrack *track, double lengthQN, double cursorQN) {
  const double start = barLine(proj, cursorQN, false);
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
  const bool planned = g_newTrack && ValidatePtr2(proj, g_newTrack, "MediaTrack*");
  MediaTrack *track = planned ? g_newTrack : GetSelectedTrack(proj, 0);
  const double cursorQN = planned ? g_newQN : TimeMap2_timeToQN(proj, cursorTime());
  g_newTrack = nullptr;
  Undo_BeginBlock2(proj);
  if (!track) {
    InsertTrackAtIndex(CountTracks(proj), true);
    track = GetTrack(proj, CountTracks(proj) - 1);
    char name[] = "Easy Midi";
    GetSetMediaTrackInfo_String(track, "P_NAME", name, true);
    SetOnlyTrackSelected(track);
  }
  // Empty bars shown for a selected track go where they were shown, unless an item was put
  // there since.
  const double startQN = newItemStart(proj, track, planned ? 1e-3 : song.length / song.ppq, cursorQN);
  const bool inQN = true;
  MediaItem *item = CreateNewMIDIItemInProj(track, startQN, startQN + song.length / song.ppq, &inQN);
  MediaItem_Take *take = item ? GetActiveTake(item) : nullptr;
  if (take) {
    char takeName[] = "Easy Midi";
    GetSetMediaItemTakeInfo_String(take, "P_NAME", takeName, true);
    writeNotes(item, take, startQN, song, song.length);
    storeGroove(item, song.groove);
    storeMix(item, song.mix);
  }
  Undo_EndBlock2(proj, "Easy Midi: new item", -1);
  if (!take) throw std::runtime_error("REAPER could not create the MIDI item.");
  return item;
}

// The track's name, or "Track 3" for an unnamed one.
std::string trackLabel(MediaTrack *track) {
  char name[4096] = "";
  GetSetMediaTrackInfo_String(track, "P_NAME", name, false);
  return name[0] ? name : "Track " + std::to_string((int)GetMediaTrackInfo_Value(track, "IP_TRACKNUMBER"));
}

std::string trackGuid(MediaTrack *track) {
  char guid[64] = "";
  GetSetMediaTrackInfo_String(track, "GUID", guid, false);
  return guid;
}

MediaItem_Take *midiTake(MediaItem *item) {
  MediaItem_Take *take = item ? GetActiveTake(item) : nullptr;
  return take && TakeIsMIDI(take) ? take : nullptr;
}

// What the editor follows: the first selected MIDI item. With none, the first selected track
// and its MIDI item under the edit cursor, if it has one.
struct Selection {
  MediaItem *item = nullptr;
  MediaTrack *track = nullptr;
};

Selection currentSelection() {
  Selection found;
  for (int i = 0, count = CountSelectedMediaItems(nullptr); i < count; ++i) {
    MediaItem *item = GetSelectedMediaItem(nullptr, i);
    if (midiTake(item)) return {item, GetMediaItem_Track(item)};
  }
  found.track = GetSelectedTrack(nullptr, 0);
  if (!found.track) return found;
  const double cursor = cursorTime();
  for (int i = 0, count = CountTrackMediaItems(found.track); i < count; ++i) {
    MediaItem *item = GetTrackMediaItem(found.track, i);
    const double position = GetMediaItemInfo_Value(item, "D_POSITION");
    if (position <= cursor && cursor < position + GetMediaItemInfo_Value(item, "D_LENGTH") && midiTake(item)) {
      found.item = item;
      break;
    }
  }
  return found;
}

std::string selectionKey(const Selection &s) {
  return s.item ? "item " + guidOf(s.item) : s.track ? "track " + trackGuid(s.track) : "";
}
std::string g_lastSelection; // the selection the editor last followed

// Bars from startQN for length ticks (at 3360 per quarter note), each in REAPER's time
// signature at its start. Throws for an item too long for the editor.
std::string meterLines(double startQN, double length) {
  const double ppq = 3360;
  std::ostringstream meters;
  double at = 0;
  for (int bars = 0; bars == 0 || at < length; ++bars) {
    if (bars == 999) throw std::runtime_error("The item is too long for Easy Midi (999 bars at most).");
    int num = 4, den = 4;
    double tempo = 0;
    // Half a tick into the bar, so rounding can't land just before a time signature change.
    TimeMap_GetTimeSigAtTime(nullptr, TimeMap2_QNToTime(nullptr, startQN + (at + 0.5) / ppq), &num, &den, &tempo);
    if (num < 1 || num > 32 || den < 1 || den > 32 || (den & (den - 1))) num = den = 4;
    meters << "|meter " << (long long)at << ' ' << num << ' ' << den;
    at += num * 4 * ppq / den;
  }
  return meters.str();
}

} // namespace

std::string syncSong(const Song &song) {
  // Never copy an item from another project tab into this one (a closed tab is no longer one).
  if (g_item && g_project != EnumProjects(-1, nullptr, 0) && ValidatePtr2(nullptr, g_project, "ReaProject*") &&
      ValidatePtr2(g_project, g_item, "MediaItem*") && guidOf(g_item) == g_guid)
    throw std::runtime_error("the item you are editing is in another project tab. Select an item or track here to edit it.");
  bool exposed = false;
  if (MediaItem_Take *take = linkedTake()) {
    // Changed in REAPER since the editor read it: never write over that. The editor shows it
    // again on the next timer tick (selectionChanged()).
    if (g_reloadPending || stateOf(g_item, take) != g_linkedState)
      throw std::runtime_error("the item was changed in REAPER. Easy Midi shows it again.");
    const double position = GetMediaItemInfo_Value(g_item, "D_POSITION");
    const double startQN = TimeMap2_timeToQN(nullptr, position);
    const double length = std::round((TimeMap2_timeToQN(nullptr, position + GetMediaItemInfo_Value(g_item, "D_LENGTH")) - startQN) * 3360);
    // Notes hidden past the item's end that a longer item would show: the editor never had
    // them, so it reads the item again after this write.
    if (song.length > length + 0.5) {
      const Silent silent = silentOf(g_item);
      int count = 0;
      MIDI_CountEvts(take, &count, nullptr, nullptr);
      for (int i = 0; i < count && !exposed; ++i) {
        bool muted = false;
        double s = 0;
        int chan = 0, pitch = 0;
        if (!MIDI_GetNote(take, i, nullptr, &muted, &s, nullptr, &chan, &pitch, nullptr) || (muted && !isSilent(silent, s, chan, pitch))) continue;
        const double tick = std::round((MIDI_GetProjQNFromPPQPos(take, s) - startQN) * 3360);
        exposed = tick >= length && tick < song.length;
      }
    }
    // Only notes the editor showed are replaced: those within the item's length before this write.
    writeNotes(g_item, take, startQN, song, length);
    storeGroove(g_item, song.groove);
    storeMix(g_item, song.mix);
    if (std::abs(song.length - length) >= 0.5) MIDI_SetItemExtents(g_item, startQN, startQN + song.length / song.ppq);
    Undo_OnStateChange_Item(nullptr, "Easy Midi: edit", g_item);
  } else {
    g_item = createItem(song);
    g_project = EnumProjects(-1, nullptr, 0);
    g_guid = guidOf(g_item);
  }
  if (MediaItem_Take *take = linkedTake()) g_linkedState = stateOf(g_item, take);
  g_exposed = g_exposed || exposed;
  UpdateArrange();
  const size_t n = song.notes.size();
  return trackLabel(GetMediaItem_Track(g_item)) + " · " + std::to_string(n) + (n == 1 ? " note" : " notes");
}

void unlink() {
  g_item = nullptr;
  g_reloadPending = g_exposed = false;
  g_newTrack = nullptr;
}

std::string openSelection() {
  Selection selection = currentSelection();
  // Nothing selected: reload the item being edited, if there is one in this project tab.
  if (!selection.track && linkedTake()) selection = {g_item, GetMediaItem_Track(g_item)};
  if (!selection.track) throw std::runtime_error("Select a MIDI item or a track in REAPER first.");
  std::string where = trackLabel(selection.track);
  std::replace(where.begin(), where.end(), '|', '/');
  const std::string about = "|track " + trackGuid(selection.track) + "|where " + where;
  MediaItem_Take *take = midiTake(selection.item);
  if (!take) {
    // No MIDI item here yet: empty bars, and the first change creates one at the edit cursor.
    // The bars shown are where the item will go: the cursor's bar, or after the track's items
    // if one is in the way there.
    const double startQN = newItemStart(nullptr, selection.track, 1e-3, TimeMap2_timeToQN(nullptr, cursorTime()));
    const std::string meters = meterLines(startQN, 0);
    unlink();
    g_newTrack = selection.track, g_newQN = g_seenNewQN = startQN;
    g_lastSelection = selectionKey(selection);
    return "easymidi 1|ppq 3360|length 0" + meters + "|new" + about;
  }
  MediaItem *item = selection.item;
  const double ppq = 3360; // the editor's ticks per quarter note
  const double position = GetMediaItemInfo_Value(item, "D_POSITION"), seconds = GetMediaItemInfo_Value(item, "D_LENGTH");
  const double startQN = TimeMap2_timeToQN(nullptr, position);
  const double endQN = TimeMap2_timeToQN(nullptr, position + seconds);
  const double length = std::round((endQN - startQN) * ppq);
  if (!(length > 0)) throw std::runtime_error("The selected item has no length.");
  if (GetMediaItemInfo_Value(item, "B_LOOPSRC") != 0) {
    bool inQN = false;
    const double source = GetMediaSourceLength(GetMediaItemTake_Source(take), &inQN);
    const double rate = GetMediaItemTakeInfo_Value(take, "D_PLAYRATE");
    const double offset = GetMediaItemTakeInfo_Value(take, "D_STARTOFFS"); // seconds into the source
    const double offsetQN = TimeMap2_timeToQN(nullptr, position + offset) - startQN;
    const double shown = (inQN ? endQN - startQN + offsetQN : seconds + offset) * (rate > 0 ? rate : 1);
    if (source > 0 && shown > source * 1.0001 + 1e-6)
      throw std::runtime_error("Easy Midi can't edit a looped item yet. Turn off Loop source in its item properties, or trim it to one loop.");
  }
  const std::string meters = meterLines(startQN, length);

  std::ostringstream out;
  out << "easymidi 1|ppq 3360|length " << (long long)length << meters;
  const std::string groove = grooveOf(item);
  // With a groove, the take's ticks per quarter note too: notes come back rounded to them.
  if (!groove.empty())
    out << "|groove " << groove << "|resolution "
        << std::llround(MIDI_GetPPQPosFromProjQN(take, startQN + 1) - MIDI_GetPPQPosFromProjQN(take, startQN));
  const std::string mix = mixOf(item);
  if (!mix.empty()) out << "|mix " << mix;
  const Silent silent = silentOf(item);
  int count = 0, skipped = 0;
  MIDI_CountEvts(take, &count, nullptr, nullptr);
  for (int i = 0; i < count; ++i) {
    bool muted = false;
    double s = 0, e = 0;
    int chan = 0, pitch = 0, vel = 0;
    if (!MIDI_GetNote(take, i, nullptr, &muted, &s, &e, &chan, &pitch, &vel)) continue;
    const double start = std::round((MIDI_GetProjQNFromPPQPos(take, s) - startQN) * ppq);
    const double end = std::round((MIDI_GetProjQNFromPPQPos(take, e) - startQN) * ppq);
    if (start < 0 || start >= length) continue; // hidden by the item's edges: kept, not shown
    if (chan < 0 || chan > 15 || pitch < 0 || pitch > 127 || (muted && !isSilent(silent, s, chan, pitch))) { ++skipped; continue; }
    out << "|note " << (long long)start << ' ' << (long long)std::max(1.0, end - start) << ' ' << chan << ' ' << pitch << ' '
        << std::max(1, std::min(vel, 127)) << (muted ? " 1" : "");
  }

  g_item = item;
  g_project = EnumProjects(-1, nullptr, 0);
  g_guid = guidOf(item);
  g_newTrack = nullptr;
  g_lastSelection = selectionKey(selection);
  g_linkedState = stateOf(item, take);
  g_reloadPending = g_exposed = false;
  out << "|skipped " << skipped << about;
  return out.str();
}

MediaTrack *editedTrack() {
  if (linkedTake()) return GetMediaItem_Track(g_item);
  if (g_newTrack && ValidatePtr2(nullptr, g_newTrack, "MediaTrack*")) return g_newTrack;
  return nullptr;
}

void selectionSeen() { g_lastSelection = selectionKey(currentSelection()); }

int selectionChanged() {
  // The item being edited was changed in REAPER (its notes, edges, or an undo): show it again.
  if (MediaItem_Take *take = linkedTake()) {
    const std::string state = stateOf(g_item, take);
    if (state != g_linkedState) {
      g_linkedState = state;
      g_reloadPending = true; // until openSelection() has read it
      return LinkedItemChanged;
    }
    if (g_exposed) {
      g_exposed = false;
      return SelectionMoved;
    }
  }
  const Selection selection = currentSelection();
  const std::string key = selectionKey(selection);
  // Empty bars for a track with nothing written yet: when the edit cursor moves to another bar
  // there, show the bars there instead.
  if (!linkedTake() && g_newTrack && selection.track == g_newTrack && !selection.item && key == g_lastSelection &&
      ValidatePtr2(nullptr, g_newTrack, "MediaTrack*")) {
    const double startQN = newItemStart(nullptr, g_newTrack, 1e-3, TimeMap2_timeToQN(nullptr, cursorTime()));
    if (std::abs(startQN - g_seenNewQN) > 1e-6) {
      g_seenNewQN = startQN;
      // A move while REAPER plays counts as seen, as on the page: stopping doesn't move the bars.
      if (!(GetPlayStateEx(EnumProjects(-1, nullptr, 0)) & 3)) return SelectionMoved;
    }
  }
  if (key == g_lastSelection) return false;
  g_lastSelection = key;
  if (!selection.track) return false; // nothing selected: keep what the editor shows
  // Still on the item being edited, or on its track away from other items.
  if (linkedTake() && (selection.item == g_item || (!selection.item && GetMediaItem_Track(g_item) == selection.track))) return false;
  return SelectionMoved;
}

double anchorQN() {
  if (linkedTake()) return TimeMap2_timeToQN(nullptr, GetMediaItemInfo_Value(g_item, "D_POSITION"));
  // Where the first sync will put the item: on the selected track, or on a new track.
  // Empty bars shown for a selected track: where that track's first note goes.
  if (g_newTrack && ValidatePtr2(nullptr, g_newTrack, "MediaTrack*")) return g_newQN;
  if (MediaTrack *track = GetSelectedTrack(nullptr, 0)) return newItemStart(nullptr, track, 1e-3, TimeMap2_timeToQN(nullptr, cursorTime()));
  return barLine(nullptr, TimeMap2_timeToQN(nullptr, cursorTime()), false);
}

double editCursorTime() { return cursorTime(); }

void holdCursor(double time) {
  g_heldCursor = time;
  g_heldProject = EnumProjects(-1, nullptr, 0);
}

} // namespace easymidi
