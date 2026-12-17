// Parses and inserts patterns against the mock REAPER API.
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
  const std::string payload = "easymidi 1|ppq 3360|bpm 100|length 13440|meter 0 4 4|note 0 1680 9 36 100|note 3360 1680 0 60 90";
  Song song = parseSong(payload);
  CHECK(song.notes.size() == 2 && song.ppq == 3360 && song.length == 13440);

  // No track selected: a new "Easy Midi" track. Cursor at 2 s = quarter note 4.
  mock::state.cursor = 2;
  CHECK(insertSong(song) == "2 notes on Easy Midi");
  auto *item = mock::state.items.at(0);
  CHECK(item->startQN == 4 && item->endQN == 8 && item->track->name == "Easy Midi" && item->takeName == "Easy Midi");
  CHECK(item->notes.size() == 2);
  auto &a = item->notes[0], &b = item->notes[1];
  CHECK(a.s == 0 && a.e == 480 && a.chan == 9 && a.pitch == 36 && a.vel == 100);
  CHECK(b.s == 960 && b.e == 1440 && b.chan == 0 && b.pitch == 60 && b.vel == 90);
  CHECK(mock::state.undo.back() == "Insert Easy Midi pattern");

  // The selected track is used.
  mock::state.tracks[0]->selected = false;
  mock::state.tracks.push_back(new mock::Track{"Drums", 2, true});
  CHECK(insertSong(song) == "2 notes on Drums");
  CHECK(mock::state.items.at(1)->track->name == "Drums");

  CHECK(errorOf("easymidi 2|ppq 3360|length 10") == "This version of the editor needs a newer Easy Midi extension.");
  CHECK(errorOf("easymidi 1|ppq 3360|length 0") == "The pattern is empty.");
  CHECK(errorOf("easymidi 1|ppq 3360|length 10|note 0 10 9 36") == "A note is incomplete.");
  CHECK(errorOf("easymidi 1|ppq 3360|length 10|note 0 10 9 200 100") == "A note is out of range.");
  CHECK(errorOf("easymidi 1|ppq 3360|length 10|note -5 10 9 36 100") == "A note is out of range.");
  CHECK(errorOf("easymidi 1|ppq 3360|length 10|note 0 10 9 36 100.5") == "A note is out of range.");
  CHECK(errorOf("easymidi 1|ppq 3360|length 10|note 1e300 10 9 36 100") == "A note is out of range.");
  std::puts("song tests passed");
}
