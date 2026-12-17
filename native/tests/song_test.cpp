// Parses patterns and syncs them into REAPER through the mock API.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

#include "mock_reaper.h"
#include "lanes.h"
#include "song.h"

using namespace easymidi;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

static std::string errorOf(const std::string &payload) {
  try { parseSong(payload); } catch (const std::runtime_error &e) { return e.what(); }
  return "";
}

int main() {
  mock::install();
  // One bar of 4/4: kick on beat 1 (drums, ch 10), C4 eighth on beat 2 (ch 1).
  const Song one = parseSong("easymidi 1|ppq 3360|bpm 100|length 13440|meter 0 4 4|note 0 1680 9 36 100|note 3360 1680 0 60 90");
  CHECK(one.notes.size() == 2 && one.ppq == 3360 && one.length == 13440);
  const Song two = parseSong("easymidi 1|ppq 3360|bpm 100|length 26880|note 0 1680 9 36 100");

  // First sync: no track selected, so a new "Easy Midi" track. Cursor at 2 s = quarter note 4.
  mock::state.cursor = 2;
  CHECK(syncSong(one) == "Easy Midi · 2 notes");
  auto *item = mock::state.items.at(0);
  CHECK(item->startQN == 4 && item->endQN == 8 && item->track->name == "Easy Midi" && item->takeName == "Easy Midi");
  CHECK(item->notes.size() == 2);
  auto &a = item->notes[0], &b = item->notes[1];
  CHECK(a.s == 0 && a.e == 480 && a.chan == 9 && a.pitch == 36 && a.vel == 100);
  CHECK(b.s == 960 && b.e == 1440 && b.chan == 0 && b.pitch == 60 && b.vel == 90);
  CHECK(mock::state.undo.back() == "Easy Midi: new item");

  // Later syncs rewrite the same item and its length, wherever the cursor and selection are.
  mock::state.cursor = 10;
  mock::state.tracks[0]->selected = false;
  mock::state.tracks.push_back(new mock::Track{"Drums", 2, true});
  CHECK(syncSong(two) == "Easy Midi · 1 note");
  CHECK(mock::state.items.size() == 1 && item->startQN == 4 && item->endQN == 12 && item->notes.size() == 1);
  CHECK(mock::state.undo.back() == "Easy Midi: edit");

  // After unlink(), the next sync creates an item at the cursor's bar on the selected track.
  unlink();
  CHECK(syncSong(one) == "Drums · 2 notes");
  CHECK(mock::state.items.size() == 2 && mock::state.items[1]->startQN == 20);
  CHECK(syncSong(two) == "Drums · 1 note" && mock::state.items.size() == 2 && item->notes.size() == 1);

  // A linked item deleted in REAPER is replaced by a new one.
  mock::state.items[1]->deleted = true;
  CHECK(syncSong(one) == "Drums · 2 notes" && mock::state.items.size() == 3);

  // The same address reused for another item (a closed and reopened project) isn't written to.
  mock::state.items[2]->guid = "{someone-else}";
  CHECK(syncSong(one) == "Drums · 2 notes" && mock::state.items.size() == 4);
  // Another project tab is active: a new item there, not a write into the other tab.
  mock::state.project = 2;
  CHECK(syncSong(two) == "Drums · 1 note" && mock::state.items.size() == 5 && mock::state.items[3]->notes.size() == 2);
  mock::state.project = 1;

  // A cursor in the middle of a bar starts the item at that bar's start (2.75 s = QN 5.5, bar 4..8).
  for (auto *t : mock::state.tracks) t->selected = false;
  mock::state.tracks.push_back(new mock::Track{"Bass", 3, true});
  unlink();
  mock::state.cursor = 2.75;
  CHECK(syncSong(one) == "Bass · 2 notes" && mock::state.items.back()->startQN == 4 && mock::state.items.back()->endQN == 8);
  // New item with the cursor unmoved: the old item is in the way, so it goes after the last item.
  unlink();
  CHECK(syncSong(two) == "Bass · 1 note" && mock::state.items.back()->startQN == 8 && mock::state.items.back()->endQN == 16);
  // The last item ends mid-bar (QN 18): the next one starts on the following bar line.
  mock::state.items.back()->endQN = 18;
  unlink();
  CHECK(syncSong(one) == "Bass · 2 notes" && mock::state.items.back()->startQN == 20);
  // A cursor past every item on the track: the item goes at the cursor's bar, not after the last.
  unlink();
  mock::state.cursor = 31; // QN 62, bar 60..64
  CHECK(syncSong(one) == "Bass · 2 notes" && mock::state.items.back()->startQN == 60);
  // A cursor before every item, with room for the pattern there: the item goes at the cursor's bar.
  unlink();
  mock::state.cursor = 0;
  CHECK(syncSong(one) == "Bass · 2 notes" && mock::state.items.back()->startQN == 0);
  // A cursor on a bar line starts the item right there, also with rounding error just below it.
  unlink();
  mock::state.cursor = 40; // QN 80
  CHECK(syncSong(one) == "Bass · 2 notes" && mock::state.items.back()->startQN == 80);
  unlink();
  mock::state.cursor = 50; // QN 100
  mock::state.qnError = 1e-9;
  CHECK(syncSong(one) == "Bass · 2 notes" && std::abs(mock::state.items.back()->startQN - 100) < 1e-6);
  // An item ending on a bar line (QN 104, again just below): the next item starts on that line.
  unlink();
  CHECK(syncSong(one) == "Bass · 2 notes" && std::abs(mock::state.items.back()->startQN - 104) < 1e-6);
  mock::state.qnError = 0;

  // Drum maps: the page saves lanes with a track by GUID; the track's own map comes first,
  // then the one saved for its instrument.
  const std::string kick = "%5B%7B%22kind%22%3A0%2C%22p%22%3A36%2C%22name%22%3A%22Kick%22%7D%5D";
  const std::string snare = "%5B%7B%22kind%22%3A0%2C%22p%22%3A38%2C%22name%22%3A%22Snare%22%7D%5D";
  for (auto *t : mock::state.tracks) t->selected = false;
  CHECK(selectedTrackLanes() == "");
  mock::state.tracks.push_back(new mock::Track{"", 30, true});
  auto *drums = mock::state.tracks.back();
  drums->instrument = "VSTi: Drum Kit (Maker)";
  CHECK(selectedTrackLanes() == "{track-30}\nTrack 30\n");
  const size_t itemsBefore = mock::state.items.size(), undoBefore = mock::state.undo.size();
  saveLanes("{track-30} " + kick);
  CHECK(drums->ext["easymidi_lanes"] == kick && drums->name.empty() && mock::state.dirty == 1);
  CHECK(mock::state.extState["EasyMidi/lanes VSTi__Drum_Kit__Maker_"] == kick);
  CHECK(mock::state.items.size() == itemsBefore && mock::state.undo.size() == undoBefore);
  CHECK(selectedTrackLanes() == "{track-30}\nTrack 30\n" + kick);
  // Another track with the same instrument starts from that map until it has its own.
  drums->selected = false;
  mock::state.tracks.push_back(new mock::Track{"Drums 2", 40, true});
  auto *drums2 = mock::state.tracks.back();
  drums2->instrument = drums->instrument;
  CHECK(selectedTrackLanes() == "{track-40}\nDrums 2\n" + kick);
  saveLanes("{track-40} " + snare);
  CHECK(selectedTrackLanes() == "{track-40}\nDrums 2\n" + snare && drums->ext["easymidi_lanes"] == kick);
  // A track that is gone saves nothing; text the page can't have sent is refused.
  saveLanes("{track-99} " + kick);
  CHECK(mock::state.dirty == 2);
  bool refused = false;
  try { saveLanes("{track-30} {\"x\":1}"); } catch (const std::runtime_error &) { refused = true; }
  CHECK(refused && drums->ext["easymidi_lanes"] == kick);
  CHECK(!validLanes(std::string(60001, 'a')) && validLanes(kick) && !validLanes(""));

  CHECK(errorOf("easymidi 2|ppq 3360|length 10") == "This version of the editor needs a newer Easy Midi extension.");
  CHECK(errorOf("easymidi 1|ppq 3360|length 0") == "The pattern is empty.");
  CHECK(errorOf("easymidi 1|ppq 3360|length 10|note 0 10 9 36") == "A note is incomplete.");
  CHECK(errorOf("easymidi 1|ppq 3360|length 10|note 0 10 9 200 100") == "A note is out of range.");
  CHECK(errorOf("easymidi 1|ppq 3360|length 10|note -5 10 9 36 100") == "A note is out of range.");
  CHECK(errorOf("easymidi 1|ppq 3360|length 10|note 0 10 9 36 100.5") == "A note is out of range.");
  CHECK(errorOf("easymidi 1|ppq 3360|length 10|note 1e300 10 9 36 100") == "A note is out of range.");
  std::puts("song tests passed");
}
