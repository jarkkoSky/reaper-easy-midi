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

// Writes the song into the item the editor is linked to, replacing its notes and length.
// With no linked item (or once it was deleted), creates one on the first selected track, or on
// a new "Easy Midi" track: at the start of the edit cursor's bar, or after the track's last item
// (on a bar line) when an item is already there. Returns e.g. "Drums · 9 notes".
std::string syncSong(const Song &song);

// The next sync creates a new item instead of rewriting the linked one.
void unlink();

// Where bar 1 of the editor is in REAPER, in quarter notes: the start of the linked item, or
// with none, where the first sync will create one (the bar at the edit cursor, or after the
// selected track's items there).
double anchorQN();

// Keeps anchorQN() and new items at this time (seconds) in the current project while Easy Midi
// has moved its edit cursor to loop a bar. A negative time releases it.
void holdCursor(double time);

} // namespace easymidi
