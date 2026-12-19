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
  std::filesystem::path file;
  double length = 0; // seconds of the source
  std::chrono::steady_clock::time_point started;
};
std::vector<Playing *> g_playing;
int g_count = 0;

int (*PlayTrackPreview2Ex)(ReaProject *, preview_register_t *, int, double) = nullptr;
int (*StopTrackPreview2)(ReaProject *, preview_register_t *) = nullptr;
PCM_source *(*PCM_Source_CreateFromFile)(const char *) = nullptr;
void (*PCM_Source_Destroy)(PCM_source *) = nullptr;

void lock(preview_register_t &reg) {
#ifdef _WIN32
  EnterCriticalSection(&reg.cs);
#else
  pthread_mutex_lock(&reg.mutex);
#endif
}
void unlock(preview_register_t &reg) {
#ifdef _WIN32
  LeaveCriticalSection(&reg.cs);
#else
  pthread_mutex_unlock(&reg.mutex);
#endif
}

void finish(Playing *p) {
  StopTrackPreview2(nullptr, &p->reg);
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

// A type 0 MIDI file at 120 BPM, 960 ticks per quarter note: the note, then a little silence so
// the note-off is inside the source.
std::string midiFile(int chan, int pitch, int vel, double seconds) {
  const unsigned ticks = (unsigned)std::max(1.0, std::round(seconds * 2 * 960));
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
}

bool play(int chan, int pitch, int vel, double seconds, double volume) {
  if (!PlayTrackPreview2Ex || !StopTrackPreview2 || !PCM_Source_CreateFromFile || !PCM_Source_Destroy) return false;
  if (chan < 0 || chan > 15 || pitch < 0 || pitch > 127 || vel < 1 || vel > 127) return false;
  if (!(seconds > 0)) seconds = 0.3;
  seconds = std::min(seconds, 4.0);
  MediaTrack *track = previewTrack();
  // No instrument: the notes would go nowhere you can hear.
  if (!track || TrackFX_GetInstrument(track) < 0) return false;

  std::error_code error;
  std::filesystem::path dir = std::filesystem::temp_directory_path(error);
  if (error) return false;
  auto *p = new Playing;
  p->file = dir / ("easy-midi-preview-" + std::to_string(++g_count % 1000) + ".mid");
  {
    std::ofstream out(p->file, std::ios::binary | std::ios::trunc);
    out << midiFile(chan, pitch, vel, seconds);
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
  p->reg.curpos = 0;
  p->reg.loop = false;
  p->reg.volume = std::max(0.0, std::min(volume, 1.0));
  p->length = p->reg.src->GetLength();
  p->started = std::chrono::steady_clock::now();
  if (!PlayTrackPreview2Ex(nullptr, &p->reg, 0, -1)) {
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
                                   lock(p->reg);
                                   const double pos = p->reg.curpos;
                                   unlock(p->reg);
                                   // Also by the clock, in case the source reports no length.
                                   const double elapsed = std::chrono::duration<double>(now - p->started).count();
                                   if (pos < p->length && elapsed < std::max(p->length, 0.0) + 1 && elapsed < 6) return false;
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
