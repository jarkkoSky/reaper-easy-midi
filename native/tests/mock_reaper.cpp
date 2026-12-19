#define REAPERAPI_IMPLEMENT
#include "reaper_api.h"
#include "mock_reaper.h"

#include <algorithm>
#include <cstdint>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdio>
#include <functional>
#include <string>

namespace mock {
State state;

static Track *T(MediaTrack *t) { return reinterpret_cast<Track *>(t); }
static MediaTrack *MT(Track *t) { return reinterpret_cast<MediaTrack *>(t); }
static Item *I(MediaItem_Take *t) { return reinterpret_cast<Item *>(t); }

void install() {
  GetSelectedTrack = [](ReaProject *, int i) -> MediaTrack * {
    for (auto *t : state.tracks) if (t->selected && i-- == 0) return MT(t);
    return nullptr;
  };
  CountTracks = [](ReaProject *) { return (int)state.tracks.size(); };
  InsertTrackAtIndex = [](int i, bool) {
    state.tracks.insert(state.tracks.begin() + i, new Track{"", i + 1});
  };
  GetTrack = [](ReaProject *, int i) { return MT(state.tracks.at(i)); };
  SetOnlyTrackSelected = [](MediaTrack *t) { for (auto *v : state.tracks) v->selected = v == T(t); };
  GetSetMediaTrackInfo_String = [](MediaTrack *t, const char *key, char *value, bool set) {
    const std::string k = key;
    if (k == "GUID") {
      if (!set) strcpy(value, ("{track-" + std::to_string(T(t)->number) + "}").c_str());
      return !set;
    }
    std::string *field = k == "P_NAME" ? &T(t)->name : nullptr;
    if (k.rfind("P_EXT:", 0) == 0) {
      if (!set && !T(t)->ext.count(k.substr(6))) return false;
      field = &T(t)->ext[k.substr(6)];
    }
    if (!field) return false;
    if (set) *field = value;
    else strcpy(value, field->c_str());
    return true;
  };
  TrackFX_GetInstrument = [](MediaTrack *t) { return T(t)->instrument.empty() ? -1 : 0; };
  TrackFX_GetFXName = [](MediaTrack *t, int fx, char *buf, int size) {
    if (fx != 0 || T(t)->instrument.empty()) return false;
    snprintf(buf, size, "%s", T(t)->instrument.c_str());
    return true;
  };
  MarkProjectDirty = [](ReaProject *) { state.dirty++; };
  SetExtState = [](const char *section, const char *key, const char *value, bool persist) {
    if (persist) state.extState[std::string(section) + "/" + key] = value;
  };
  GetExtState = [](const char *section, const char *key) {
    auto it = state.extState.find(std::string(section) + "/" + key);
    return it == state.extState.end() ? "" : it->second.c_str();
  };
  GetMediaTrackInfo_Value = [](MediaTrack *t, const char *) { return (double)T(t)->number; };
  GetCursorPosition = []() { return state.cursor; };
  TimeMap2_timeToQN = [](ReaProject *, double t) { return t * 2 - state.qnError; };
  CountTrackMediaItems = [](MediaTrack *t) {
    int n = 0;
    for (auto *i : state.items) n += i->track == T(t) && !i->deleted;
    return n;
  };
  GetTrackMediaItem = [](MediaTrack *t, int n) -> MediaItem * {
    for (auto *i : state.items) if (i->track == T(t) && !i->deleted && n-- == 0) return reinterpret_cast<MediaItem *>(i);
    return nullptr;
  };
  GetMediaItemTake_Source = [](MediaItem_Take *t) { return reinterpret_cast<PCM_source *>(t); };
  GetMediaSourceLength = [](PCM_source *src, bool *inQN) {
    auto *item = reinterpret_cast<Item *>(src);
    if (inQN) *inQN = true;
    return item->sourceQN > 0 ? item->sourceQN : item->endQN - item->startQN;
  };
  GetMediaItemTakeInfo_Value = [](MediaItem_Take *, const char *key) { return std::string(key) == "D_PLAYRATE" ? 1.0 : 0.0; };
  MIDI_GetHash = [](MediaItem_Take *t, bool, char *hash, int size) {
    std::string h;
    for (auto &n : I(t)->notes) h += std::to_string(n.s) + ',' + std::to_string(n.e) + ',' + std::to_string(n.pitch) + ';';
    snprintf(hash, size, "%08zx", std::hash<std::string>{}(h));
    return true;
  };
  CountSelectedMediaItems = [](ReaProject *) {
    int n = 0;
    for (auto *i : state.items) n += i->selected && !i->deleted;
    return n;
  };
  GetSelectedMediaItem = [](ReaProject *, int n) -> MediaItem * {
    for (auto *i : state.items) if (i->selected && !i->deleted && n-- == 0) return reinterpret_cast<MediaItem *>(i);
    return nullptr;
  };
  MIDI_GetProjQNFromPPQPos = [](MediaItem_Take *t, double ppq) { return I(t)->startQN + ppq / 960; };
  MIDI_GetNote = [](MediaItem_Take *t, int i, bool *sel, bool *muted, double *s, double *e, int *chan, int *pitch, int *vel) {
    if (i < 0 || i >= (int)I(t)->notes.size()) return false;
    const Note &n = I(t)->notes[i];
    if (sel) *sel = false;
    if (muted) *muted = n.muted;
    if (s) *s = n.s;
    if (e) *e = n.e;
    if (chan) *chan = n.chan;
    if (pitch) *pitch = n.pitch;
    if (vel) *vel = n.vel;
    return true;
  };
  CreateNewMIDIItemInProj = [](MediaTrack *t, double s, double e, const bool *qn) -> MediaItem * {
    if (!qn || !*qn) return nullptr;
    state.items.push_back(new Item{T(t), s, e});
    state.items.back()->guid = "{item-" + std::to_string(state.items.size()) + "}";
    return reinterpret_cast<MediaItem *>(state.items.back());
  };
  GetActiveTake = [](MediaItem *i) { return reinterpret_cast<MediaItem_Take *>(i); };
  GetSetMediaItemTakeInfo_String = [](MediaItem_Take *t, const char *, char *v, bool) { I(t)->takeName = v; return true; };
  MIDI_GetPPQPosFromProjQN = [](MediaItem_Take *t, double qn) { return (qn - I(t)->startQN) * 960; };
  MIDI_InsertNote = [](MediaItem_Take *t, bool, bool muted, double s, double e, int chan, int pitch, int vel, const bool *) {
    I(t)->notes.push_back({s, e, chan, pitch, vel, muted});
    return true;
  };
  MIDI_Sort = [](MediaItem_Take *t) {
    auto &n = I(t)->notes;
    std::stable_sort(n.begin(), n.end(), [](const Note &a, const Note &b) { return a.s < b.s; });
  };
  Undo_BeginBlock2 = [](ReaProject *) { state.undo.push_back("begin"); };
  Undo_EndBlock2 = [](ReaProject *, const char *name, int) { state.undo.push_back(name); };
  UpdateArrange = []() {};
  GetResourcePath = []() { return state.resourcePath.c_str(); };
  ValidatePtr2 = [](ReaProject *, void *p, const char *type) {
    if (!strcmp(type, "ReaProject*")) return p == reinterpret_cast<void *>(1) || p == reinterpret_cast<void *>(2); // two open tabs
    if (std::string(type) == "MediaTrack*") return std::find(state.tracks.begin(), state.tracks.end(), p) != state.tracks.end();
    for (auto *i : state.items) if (i == p && !i->deleted) return true;
    return false;
  };
  TakeIsMIDI = [](MediaItem_Take *t) { return I(t)->midi; };
  GetMediaItemInfo_Value = [](MediaItem *i, const char *key) {
    auto *item = reinterpret_cast<Item *>(i);
    const std::string k = key;
    return k == "D_LENGTH" ? (item->endQN - item->startQN) / 2 : k == "B_LOOPSRC" ? (double)item->loop : item->startQN / 2;
  };
  // Bars laid out by state.timeSigs (each marker starts a bar).
  TimeMap_QNToMeasures = [](ReaProject *, double qn, double *start, double *end) {
    double at = 0, length = 4;
    int bar = 0;
    for (;;) {
      for (auto &m : state.timeSigs) if (m[0] <= at + 1e-9) length = m[1] * 4.0 / m[2];
      if (qn < at + length - 1e-9) break;
      at += length;
      bar++;
    }
    if (start) *start = at;
    if (end) *end = at + length;
    return bar;
  };
  MIDI_SetItemExtents = [](MediaItem *i, double s, double e) {
    reinterpret_cast<Item *>(i)->startQN = s;
    reinterpret_cast<Item *>(i)->endQN = e;
    return true;
  };
  MIDI_CountEvts = [](MediaItem_Take *t, int *notes, int *, int *) {
    if (notes) *notes = (int)I(t)->notes.size();
    return 1;
  };
  MIDI_DeleteNote = [](MediaItem_Take *t, int i) { I(t)->notes.erase(I(t)->notes.begin() + i); return true; };
  Undo_OnStateChange_Item = [](ReaProject *, const char *name, MediaItem *) { state.undo.push_back(name); };
  EnumProjects = [](int, char *, int) { return reinterpret_cast<ReaProject *>((intptr_t)state.project); };
  GetSetMediaItemInfo_String = [](MediaItem *i, const char *key, char *v, bool set) {
    Item *item = reinterpret_cast<Item *>(i);
    const std::string k = key;
    if (k.rfind("P_EXT:", 0) == 0) {
      // Like REAPER: setting an empty value removes it.
      if (set) { if (*v) item->ext[k.substr(6)] = v; else item->ext.erase(k.substr(6)); return true; }
      if (!item->ext.count(k.substr(6))) return false;
      strcpy(v, item->ext[k.substr(6)].c_str());
      return true;
    }
    if (k != "GUID" || set) return false;
    strcpy(v, item->guid.c_str());
    return true;
  };
  GetMediaItem_Track = [](MediaItem *i) { return MT(reinterpret_cast<Item *>(i)->track); };
  ShowConsoleMsg = [](const char *m) { state.console += m; };
  GetMainHwnd = []() -> HWND { return nullptr; };
  GetPlayStateEx = [](ReaProject *) { return state.playState; };
  GetPlayPositionEx = [](ReaProject *) { return state.playPosition; };
  TimeMap2_QNToTime = [](ReaProject *, double qn) { return qn / 2; };
  TimeMap_GetTimeSigAtTime = [](ReaProject *, double t, int *num, int *den, double *bpm) {
    for (auto &m : state.timeSigs) if (m[0] <= t * 2) { *num = m[1]; *den = m[2]; }
    *bpm = 120;
  };
  GetSet_LoopTimeRange2 = [](ReaProject *, bool set, bool loop, double *s, double *e, bool) {
    double &start = loop ? state.loopStart : state.selStart, &end = loop ? state.loopEnd : state.selEnd;
    if (set) { start = *s; end = *e; } else { *s = start; *e = end; }
  };
  GetSetRepeatEx = [](ReaProject *, int v) { if (v >= 0) state.repeat = v; return state.repeat; };
  SetEditCurPos2 = [](ReaProject *, double t, bool, bool) { state.cursor = t; };
  OnPlayButtonEx = [](ReaProject *) { state.playState = 1; state.playPosition = state.cursor; state.plays++; };
  OnStopButtonEx = [](ReaProject *) { state.playState = 0; state.stops++; };
}
} // namespace mock
