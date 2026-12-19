#include "transport.h"

#include <charconv>
#include <cmath>

#include "reaper_api.h"
#include "song.h"

namespace easymidi::transport {
namespace {

// What toggleLoop() changed, to put back when playback stops.
struct Saved {
  bool active = false, sawPlaying = false;
  int waited = 0, repeat = 0;
  double loopStart = 0, loopEnd = 0, selStart = 0, selEnd = 0, cursor = 0;
  ReaProject *project = nullptr;
} g_saved;

ReaProject *current() { return EnumProjects(-1, nullptr, 0); }

// Independent of the process locale, which may use decimal commas.
std::string number(double v) {
  char text[64];
  auto [end, error] = std::to_chars(text, text + sizeof(text), std::isfinite(v) ? std::round(v * 1e6) / 1e6 : 0.0);
  return error == std::errc() ? std::string(text, end) : "0";
}

void restore() {
  Saved s = g_saved;
  g_saved = Saved{};
  holdCursor(-1);
  // The user may have closed that project meanwhile.
  if (!s.project || !ValidatePtr2(nullptr, s.project, "ReaProject*")) return;
  GetSet_LoopTimeRange2(s.project, true, false, &s.selStart, &s.selEnd, false);
  GetSet_LoopTimeRange2(s.project, true, true, &s.loopStart, &s.loopEnd, false);
  GetSetRepeatEx(s.project, s.repeat);
  SetEditCurPos2(s.project, s.cursor, false, false);
}

} // namespace

std::string state(const std::vector<double> &barLengthsQN) {
  ReaProject *project = current();
  const int playState = GetPlayStateEx(project);
  const double anchor = anchorQN();
  int num = 4, den = 4;
  double bpm = 0;
  TimeMap_GetTimeSigAtTime(project, TimeMap2_QNToTime(project, anchor), &num, &den, &bpm);
  std::string json = "{\"state\":" + std::to_string(playState) + ",\"pos\":";
  json += playState & 3 ? number(TimeMap2_timeToQN(project, GetPlayPositionEx(project)) - anchor) : "null";
  // The edit cursor, only while bar 1 is the shown item's or empty bars' (not a fallback that
  // itself moves with the cursor): "at" in seconds, to tell a move of the cursor from one of bar 1.
  const double cursor = editCursorTime();
  json += ",\"cursor\":" + (editedTrack() ? number(TimeMap2_timeToQN(project, cursor) - anchor) : "null");
  json += ",\"at\":" + number(cursor);
  json += ",\"bpm\":" + number(bpm) + ",\"meters\":[";
  double qn = anchor;
  for (size_t j = 0; j < barLengthsQN.size() && j < 10000; j++) {
    // Just inside the bar, so a time signature marker on its first beat counts.
    TimeMap_GetTimeSigAtTime(project, TimeMap2_QNToTime(project, qn + 1e-6), &num, &den, &bpm);
    json += (j ? ",[" : "[") + std::to_string(num) + "," + std::to_string(den) + "]";
    qn += barLengthsQN[j];
  }
  return json + "]}";
}

std::string toggleLoop(double startQN, double lengthQN) {
  ReaProject *project = current();
  const int playState = GetPlayStateEx(project);
  if (playState & 1) {
    OnStopButtonEx(project);
    return "stopped";
  }
  if (!(lengthQN > 0) || !std::isfinite(startQN) || !std::isfinite(lengthQN)) return "stopped";
  // Paused: stop first, or Play would resume where it paused instead of at the bar.
  if (playState & 2) OnStopButtonEx(project);
  // A loop still going in another project tab is put back there before this one starts.
  if (g_saved.active && g_saved.project != project) restore();
  const double anchor = anchorQN();
  if (!g_saved.active) {
    Saved s;
    s.active = true;
    s.project = project;
    GetSet_LoopTimeRange2(project, false, true, &s.loopStart, &s.loopEnd, false);
    GetSet_LoopTimeRange2(project, false, false, &s.selStart, &s.selEnd, false);
    s.repeat = GetSetRepeatEx(project, -1);
    s.cursor = GetCursorPosition();
    g_saved = s;
    // Moving the edit cursor to the bar must not move where the editor's bar 1 is.
    holdCursor(s.cursor);
  }
  g_saved.sawPlaying = false;
  g_saved.waited = 0;
  double start = TimeMap2_QNToTime(project, anchor + startQN), end = TimeMap2_QNToTime(project, anchor + startQN + lengthQN);
  GetSet_LoopTimeRange2(project, true, true, &start, &end, false);
  GetSetRepeatEx(project, 1);
  SetEditCurPos2(project, start, false, false);
  OnPlayButtonEx(project);
  return "playing";
}

void onTimer() {
  if (!g_saved.active) return;
  ReaProject *project = g_saved.project;
  const bool valid = ValidatePtr2(nullptr, project, "ReaProject*");
  const bool playing = valid && (GetPlayStateEx(project) & 3); // paused still loops on resume
  if (playing) g_saved.sawPlaying = true;
  // Give playback a moment to start before taking "not playing" as stopped.
  else if (!valid || g_saved.sawPlaying || ++g_saved.waited > 60) restore();
}

void restoreNow() {
  if (g_saved.active) restore();
}

} // namespace easymidi::transport
