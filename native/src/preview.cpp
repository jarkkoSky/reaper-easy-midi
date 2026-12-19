#include "preview.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "reaper_api.h"
#include "song.h"

namespace easymidi::preview {

namespace {

struct Playing {
  preview_register_t reg{};
  ReaProject *project = nullptr; // the preview plays in this project tab, wherever you switch
  MediaTrack *track = nullptr;
  std::filesystem::path file;
  double seconds = 0; // how long the note sounds
  double length = 0; // the source's length, as REAPER counts the preview's position
  std::chrono::steady_clock::time_point started;
};
std::vector<Playing *> g_playing;
int g_count = 0;

int (*PlayTrackPreview2Ex)(ReaProject *, preview_register_t *, int, double) = nullptr;
int (*StopTrackPreview2)(ReaProject *, preview_register_t *) = nullptr;
PCM_source *(*PCM_Source_CreateFromFile)(const char *) = nullptr;
void (*PCM_Source_Destroy)(PCM_source *) = nullptr;
int (*GetTrackNumSends)(MediaTrack *, int) = nullptr;
double (*GetTrackSendInfo_Value)(MediaTrack *, int, int, const char *) = nullptr;
void *(*GetSetTrackSendInfo)(MediaTrack *, int, int, const char *, void *) = nullptr;

// The track whose instrument plays the notes: the track itself, or with no instrument of its own,
// the first track with one that it sends MIDI to. A track preview doesn't follow sends, so it plays
// there directly. Null: no instrument hears this track.
MediaTrack *instrumentTrack(MediaTrack *track) {
  if (TrackFX_GetInstrument(track) >= 0) return track;
  if (!GetTrackNumSends || !GetTrackSendInfo_Value || !GetSetTrackSendInfo) return nullptr;
  for (int i = 0, n = GetTrackNumSends(track, 0); i < n; ++i) {
    const int midi = (int)GetTrackSendInfo_Value(track, 0, i, "I_MIDIFLAGS");
    if (GetTrackSendInfo_Value(track, 0, i, "B_MUTE") != 0 || (midi & 31) == 31) continue;
    auto *dest = (MediaTrack *)GetSetTrackSendInfo(track, 0, i, "P_DESTTRACK", nullptr);
    if (dest && TrackFX_GetInstrument(dest) >= 0) return dest;
  }
  return nullptr;
}

double position(preview_register_t &reg) {
#ifdef _WIN32
  EnterCriticalSection(&reg.cs);
  const double pos = reg.curpos;
  LeaveCriticalSection(&reg.cs);
#else
  pthread_mutex_lock(&reg.mutex);
  const double pos = reg.curpos;
  pthread_mutex_unlock(&reg.mutex);
#endif
  return pos;
}

void finish(Playing *p) {
  // With its project tab closed, REAPER dropped the preview already. If it can't be stopped,
  // its source and register are left alone (a few bytes), never freed under the audio thread.
  const bool open = ValidatePtr2(nullptr, p->project, "ReaProject*");
  if (open && !StopTrackPreview2(p->project, &p->reg)) return;
  PCM_Source_Destroy(p->reg.src);
#ifdef _WIN32
  DeleteCriticalSection(&p->reg.cs);
#else
  pthread_mutex_destroy(&p->reg.mutex);
#endif
  std::error_code ignored;
  std::filesystem::remove(p->file, ignored);
  delete p;
}

void bigEndian(std::string &out, unsigned value, int bytes) {
  for (int i = bytes - 1; i >= 0; --i) out += (char)((value >> (8 * i)) & 0xff);
}
void varLength(std::string &out, unsigned value) {
  std::string bytes(1, (char)(value & 0x7f));
  while (value >>= 7) bytes.insert(bytes.begin(), (char)(0x80 | (value & 0x7f)));
  out += bytes;
}

// A type 0 MIDI file, 960 ticks per quarter note: the note, then a little silence so
// the note-off is inside the source.
// REAPER plays a MIDI source at the project's tempo, not the file's: bpm is the tempo it plays at.
std::string midiFile(int chan, int pitch, int vel, double seconds, double bpm) {
  const unsigned ticks = (unsigned)std::max(1.0, std::round(seconds * bpm / 60 * 960));
  std::string track;
  varLength(track, 0);
  track += "\xff\x51\x03";
  bigEndian(track, 500000, 3); // 120 BPM
  varLength(track, 0);
  track += (char)(0x90 | chan), track += (char)pitch, track += (char)vel;
  varLength(track, ticks);
  track += (char)(0x80 | chan), track += (char)pitch, track += (char)0;
  varLength(track, 96);
  track += "\xff\x2f";
  track += (char)0;
  std::string file = "MThd";
  bigEndian(file, 6, 4);
  bigEndian(file, 0, 2);
  bigEndian(file, 1, 2);
  bigEndian(file, 960, 2);
  file += "MTrk";
  bigEndian(file, (unsigned)track.size(), 4);
  return file + track;
}

MediaTrack *previewTrack() {
  if (MediaTrack *track = editedTrack()) return track;
  return GetSelectedTrack(nullptr, 0);
}

} // namespace

void init(void *(*getFunc)(const char *name)) {
  PlayTrackPreview2Ex = (decltype(PlayTrackPreview2Ex))getFunc("PlayTrackPreview2Ex");
  StopTrackPreview2 = (decltype(StopTrackPreview2))getFunc("StopTrackPreview2");
  PCM_Source_CreateFromFile = (decltype(PCM_Source_CreateFromFile))getFunc("PCM_Source_CreateFromFile");
  PCM_Source_Destroy = (decltype(PCM_Source_Destroy))getFunc("PCM_Source_Destroy");
  GetTrackNumSends = (decltype(GetTrackNumSends))getFunc("GetTrackNumSends");
  GetTrackSendInfo_Value = (decltype(GetTrackSendInfo_Value))getFunc("GetTrackSendInfo_Value");
  GetSetTrackSendInfo = (decltype(GetSetTrackSendInfo))getFunc("GetSetTrackSendInfo");
}

bool play(int chan, int pitch, int vel, double seconds, double volume) {
  if (!PlayTrackPreview2Ex || !StopTrackPreview2 || !PCM_Source_CreateFromFile || !PCM_Source_Destroy) return false;
  if (chan < 0 || chan > 15 || pitch < 0 || pitch > 127 || vel < 1 || vel > 127) return false;
  if (!(seconds > 0)) seconds = 0.3;
  seconds = std::min(seconds, 4.0);
  MediaTrack *track = previewTrack();
  if (track) track = instrumentTrack(track);
  // No instrument: the notes would go nowhere you can hear.
  if (!track) return false;

  std::error_code error;
  std::filesystem::path dir = std::filesystem::temp_directory_path(error);
  if (error) return false;
  auto *p = new Playing;
  p->file = dir / ("easy-midi-preview-" + std::to_string(++g_count % 1000) + ".mid");
  {
    std::ofstream out(p->file, std::ios::binary | std::ios::trunc);
    int num = 4, den = 4;
    double bpm = 120;
    TimeMap_GetTimeSigAtTime(nullptr, GetPlayStateEx(nullptr) & 1 ? GetPlayPositionEx(nullptr) : GetCursorPosition(), &num, &den, &bpm);
    if (!(bpm >= 1 && bpm <= 1000)) bpm = 120;
    out << midiFile(chan, pitch, vel, seconds, bpm);
    if (!out) { delete p; return false; }
  }
  p->reg.src = PCM_Source_CreateFromFile(p->file.u8string().c_str());
  if (!p->reg.src) {
    std::filesystem::remove(p->file, error);
    delete p;
    return false;
  }
#ifdef _WIN32
  InitializeCriticalSection(&p->reg.cs);
#else
  pthread_mutexattr_t attr;
  pthread_mutexattr_init(&attr);
  pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
  pthread_mutex_init(&p->reg.mutex, &attr);
  pthread_mutexattr_destroy(&attr);
#endif
  p->reg.m_out_chan = -1; // through preview_track
  p->reg.preview_track = track;
  p->project = EnumProjects(-1, nullptr, 0);
  p->track = track;
  p->reg.curpos = 0;
  p->reg.loop = false;
  p->reg.volume = std::max(0.0, std::min(volume, 1.0));
  p->seconds = seconds;
  p->length = p->reg.src->GetLength();
  p->started = std::chrono::steady_clock::now();
  if (!PlayTrackPreview2Ex(p->project, &p->reg, 0, -1)) {
    PCM_Source_Destroy(p->reg.src);
#ifdef _WIN32
    DeleteCriticalSection(&p->reg.cs);
#else
    pthread_mutex_destroy(&p->reg.mutex);
#endif
    std::filesystem::remove(p->file, error);
    delete p;
    return false;
  }
  g_playing.push_back(p);
  return true;
}

void onTimer() {
  const auto now = std::chrono::steady_clock::now();
  g_playing.erase(std::remove_if(g_playing.begin(), g_playing.end(),
                                 [&](Playing *p) {
                                   const double elapsed = std::chrono::duration<double>(now - p->started).count();
                                   // A closed project tab or a deleted track (an undo of a new track) ends it at once.
                                   const bool there = ValidatePtr2(nullptr, p->project, "ReaProject*") &&
                                                      ValidatePtr2(p->project, p->track, "MediaTrack*");
                                   // Otherwise once the source has played to its end, so its note-off was sent,
                                   // and the note has had its time. A few seconds on, in any case.
                                   const bool over = position(p->reg) >= p->length && elapsed >= p->seconds + 0.2;
                                   if (there && !over && elapsed < p->seconds + 3) return false;
                                   finish(p);
                                   return true;
                                 }),
                  g_playing.end());
}

void stopAll() {
  for (Playing *p : g_playing) finish(p);
  g_playing.clear();
}

} // namespace easymidi::preview
