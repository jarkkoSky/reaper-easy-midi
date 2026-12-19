#include "lanes.h"

#include <cctype>
#include <stdexcept>
#include <vector>

#include "reaper_api.h"
#include "song.h"

namespace easymidi {
namespace {

const char *kTrackKey = "P_EXT:easymidi_lanes";
const size_t kMaxLanes = 60000;

std::string trackString(MediaTrack *track, const char *key) {
  // REAPER copies the whole value: the buffer is bigger than anything saveLanes() stores.
  std::vector<char> buffer(kMaxLanes + 4096, '\0');
  if (!track) return "";
  if (!GetSetMediaTrackInfo_String(track, key, buffer.data(), false)) return "";
  buffer.back() = '\0';
  return buffer.data();
}

std::string guidOf(MediaTrack *track) {
  char guid[64] = "";
  GetSetMediaTrackInfo_String(track, "GUID", guid, false);
  return guid;
}

// The track's instrument as REAPER shows it, e.g. "VSTi: EZdrummer 3 (Toontrack)". Empty without one.
std::string instrumentName(MediaTrack *track) {
  const int fx = TrackFX_GetInstrument(track);
  char name[512] = "";
  if (fx < 0 || !TrackFX_GetFXName(track, fx, name, sizeof(name))) return "";
  return name;
}

// ExtState key for the track's instrument, e.g. "lanes VSTi_MT_PowerDrumKit". Empty without one.
std::string instrumentKey(MediaTrack *track) {
  const std::string name = instrumentName(track);
  if (name.empty()) return "";
  std::string key = "lanes ";
  for (const unsigned char c : name) key += std::isalnum(c) ? (char)c : '_';
  return key;
}

} // namespace

bool validLanes(const std::string &encoded) {
  if (encoded.empty() || encoded.size() > kMaxLanes) return false;
  for (const unsigned char c : encoded)
    if (!std::isalnum(c) && std::string("%-_.!~*'()").find((char)c) == std::string::npos) return false;
  return true;
}

void saveLanes(const std::string &request) {
  const size_t space = request.find(' ');
  const std::string guid = request.substr(0, space), encoded = space == std::string::npos ? "" : request.substr(space + 1);
  if (!validLanes(encoded)) throw std::runtime_error("The lanes could not be saved.");
  MediaTrack *track = nullptr;
  for (int i = 0, n = CountTracks(nullptr); i < n && !track; i++)
    if (guidOf(GetTrack(nullptr, i)) == guid) track = GetTrack(nullptr, i);
  if (!track) return; // deleted, or another project tab: nothing to save to
  std::string value = encoded;
  GetSetMediaTrackInfo_String(track, kTrackKey, &value[0], true);
  const std::string key = instrumentKey(track);
  if (!key.empty()) SetExtState("EasyMidi", key.c_str(), encoded.c_str(), true);
  MarkProjectDirty(nullptr);
}

std::string selectedTrackLanes() {
  MediaTrack *track = editedTrack();
  if (!track) track = GetSelectedTrack(nullptr, 0);
  if (!track) return "";
  std::string lanes = trackString(track, kTrackKey);
  if (!validLanes(lanes)) {
    const std::string key = instrumentKey(track);
    const char *saved = key.empty() ? nullptr : GetExtState("EasyMidi", key.c_str());
    lanes = saved && validLanes(saved) ? saved : "";
  }
  std::string name = trackString(track, "P_NAME");
  for (char &c : name) if (c == '\n' || c == '\r') c = ' ';
  if (name.empty()) name = "Track " + std::to_string((int)GetMediaTrackInfo_Value(track, "IP_TRACKNUMBER"));
  // The instrument tells the page which drum map the notes follow (EZdrummer or General MIDI).
  std::string instrument = instrumentName(track);
  for (char &c : instrument) if (c == '\n' || c == '\r') c = ' ';
  return guidOf(track) + "\n" + name + "\n" + lanes + "\n" + instrument;
}

} // namespace easymidi
