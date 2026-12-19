#pragma once
// The pattern the Easy Midi page sends: "|"-separated lines, see reaperPayload() in dist/index.html.
//   easymidi 1 | ppq 3360 | bpm 100 | length 13440 | meter 0 4 4 | groove 58 16 40 30 7 | mix m9:38 s9:36
//   | note start length channel pitch velocity [1]
// "groove" (swing and humanize settings) is only there when the page plays its notes off the grid.
// "mix" lists the lanes muted (m) or soloed (s) in the editor, as channel:pitch. A note ending in 1
// is silenced by them: it is written as a muted note, so REAPER plays what the editor would.
#include <string>
#include <vector>

class MediaTrack;

namespace easymidi {

struct Note {
  double start = 0, length = 0;
  int chan = 0, pitch = 0, vel = 0;
  bool muted = false;
};

struct Song {
  int version = 0;
  double ppq = 0, bpm = 0, length = 0;
  // The page's swing and humanize settings, numbers only, kept with the item (P_EXT:easymidi_groove)
  // so the page can put the notes back on its grid when it opens the item again. Empty: straight.
  std::string groove;
  // The editor's mute and solo buttons, kept with the item (P_EXT:easymidi_mix). Empty: none.
  std::string mix;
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

// REAPER's edit cursor in seconds; while Easy Midi loops a bar, where it was before that.
double editCursorTime();

// Keeps anchorQN() and new items at this time (seconds) in the current project while Easy Midi
// has moved its edit cursor to loop a bar. A negative time releases it.
void holdCursor(double time);

// Links the editor to what is selected in REAPER and returns it for the page, in the payload
// format above. That is the first selected MIDI item or, with none, the first selected track's
// MIDI item under the edit cursor, counted from the item's start in bars of REAPER's time signature:
//   easymidi 1 | ppq 3360 | length L | meter at num den ... | groove ... | note ... | skipped 2 | track {GUID} | where Drums
// "groove" is what the page last wrote with the item, if it had one, followed by "resolution N",
// the take's ticks per quarter note.
// "mix" is what the page last wrote with the item. The muted notes Easy Midi wrote for it (listed
// in P_EXT:easymidi_silent by position and pitch) come as "note ... 1"; "skipped" counts other
// muted notes, muted in REAPER, which the editor leaves alone. A selected track without a MIDI item
// at the cursor gives one empty bar and the line "new": the next sync creates an item there.
// Throws std::runtime_error with a message for the user.
std::string openSelection();

// Whether REAPER's selection moved to an item or track other than the one being edited, since
// the last call or open. The editor then opens it.
// LinkedItemChanged when the item being edited was changed in REAPER, so the editor shows it
// again and drops its own changes not yet written. 0 when nothing changed.
enum { SelectionMoved = 1, LinkedItemChanged = 2 };
int selectionChanged();
// Takes the current selection as followed, for an open the page was already asked to do.
void selectionSeen();

// The track of the item being edited, or of the empty bars shown for a track; null with neither.
// Its lanes are the ones the editor shows.
MediaTrack *editedTrack();

} // namespace easymidi
