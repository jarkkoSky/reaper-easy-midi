#pragma once
// The pattern the Easy Midi page sends: "|"-separated lines, see reaperPayload() in dist/index.html.
//   easymidi 1 | ppq 3360 | bpm 100 | length 13440 | meter 0 4 4 | note start length channel pitch velocity
#include <string>
#include <vector>

namespace easymidi {

struct Note {
  double start = 0, length = 0;
  int chan = 0, pitch = 0, vel = 0;
};

struct Song {
  int version = 0;
  double ppq = 0, bpm = 0, length = 0;
  std::vector<Note> notes;
};

// Throws std::runtime_error with a message for the user.
Song parseSong(const std::string &text);

// Inserts the song as one MIDI item at the edit cursor, on the first selected track
// or a new "Easy Midi" track. Returns e.g. "9 notes on Drums". Needs the REAPER API.
std::string insertSong(const Song &song);

} // namespace easymidi
