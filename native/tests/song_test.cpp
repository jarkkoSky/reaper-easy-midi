// Parses patterns and syncs them into REAPER through the mock API.
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

#include "mock_reaper.h"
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

  // After unlink(), the next sync creates an item at the cursor on the selected track.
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

  CHECK(errorOf("easymidi 2|ppq 3360|length 10") == "This version of the editor needs a newer Easy Midi extension.");
  CHECK(errorOf("easymidi 1|ppq 3360|length 0") == "The pattern is empty.");
  CHECK(errorOf("easymidi 1|ppq 3360|length 10|note 0 10 9 36") == "A note is incomplete.");
  CHECK(errorOf("easymidi 1|ppq 3360|length 10|note 0 10 9 200 100") == "A note is out of range.");
  CHECK(errorOf("easymidi 1|ppq 3360|length 10|note -5 10 9 36 100") == "A note is out of range.");
  CHECK(errorOf("easymidi 1|ppq 3360|length 10|note 0 10 9 36 100.5") == "A note is out of range.");
  CHECK(errorOf("easymidi 1|ppq 3360|length 10|note 1e300 10 9 36 100") == "A note is out of range.");
  std::puts("song tests passed");
}
