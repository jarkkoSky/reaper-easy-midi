// Follows REAPER's tempo, time signatures and play position, and loops a bar, through the mock API
// (120 BPM: 1 quarter note = 0.5 s).
#include <cstdio>
#include <cstdlib>
#include <string>

#include "mock_reaper.h"
#include "song.h"
#include "transport.h"

using namespace easymidi;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

int main() {
  mock::install();
  auto &s = mock::state;
  // Edit cursor at bar 2 (quarter note 4); REAPER switches to 3/4 at quarter note 8 and 7/8 at 11.
  s.cursor = 2;
  s.timeSigs = {{0, 4, 4}, {8, 3, 4}, {11, 7, 8}};
  CHECK(anchorQN() == 4);
  std::string json = transport::state({4, 4, 3, 3.5});
  CHECK(json == "{\"state\":0,\"pos\":null,\"cursor\":null,\"at\":2,\"bpm\":120,\"meters\":[[4,4],[3,4],[7,8],[7,8]]}");
  CHECK(transport::state({}) == "{\"state\":0,\"pos\":null,\"cursor\":null,\"at\":2,\"bpm\":120,\"meters\":[]}");

  // Playing: the position is in quarter notes from the editor's bar 1.
  s.playState = 1;
  s.playPosition = 3.25; // quarter note 6.5
  CHECK(transport::state({4}).find("\"pos\":2.5,") != std::string::npos);
  // Paused counts too; stopped doesn't.
  s.playState = 2;
  CHECK(transport::state({4}).find("\"pos\":2.5,") != std::string::npos);

  // Play while REAPER plays: stop.
  s.playState = 1;
  CHECK(transport::toggleLoop(4, 4) == "stopped" && s.playState == 0 && s.stops == 1);

  // Loop bar 2 (4..8 from bar 1 = quarter notes 8..12 = 4..6 s). Remembers what it changes.
  s.loopStart = 1; s.loopEnd = 3; s.selStart = 7; s.selEnd = 8; s.repeat = 0;
  CHECK(transport::toggleLoop(4, 4) == "playing");
  CHECK(s.loopStart == 4 && s.loopEnd == 6 && s.repeat == 1 && s.cursor == 4 && s.playState == 1 && s.plays == 1);
  // The edit cursor moved to the bar, but bar 1 stays where it was, also for a new item, and the
  // editor still sees the edit cursor where the user left it (once there is an item, from bar 1).
  CHECK(anchorQN() == 4);
  CHECK(syncSong(parseSong("easymidi 1|ppq 960|length 3840|note 0 960 9 36 100")) == "Easy Midi · 1 note");
  CHECK(s.items.size() == 1 && s.items[0]->startQN == 4);
  CHECK(transport::state({4}).find("\"cursor\":0,\"at\":2,") != std::string::npos);

  // While it plays nothing is put back; once REAPER stops (here by its own stop button) it is.
  transport::onTimer();
  CHECK(s.loopStart == 4 && s.repeat == 1);
  s.playState = 0;
  transport::onTimer();
  CHECK(s.loopStart == 1 && s.loopEnd == 3 && s.selStart == 7 && s.selEnd == 8 && s.repeat == 0 && s.cursor == 2);
  transport::onTimer(); // nothing more to put back
  CHECK(s.cursor == 2);

  // Bar 1 now follows the linked item, wherever the edit cursor goes. The edit cursor is measured
  // from it: quarter note 60 is 56 from bar 1.
  s.cursor = 30;
  CHECK(anchorQN() == 4);
  CHECK(transport::state({4}).find("\"cursor\":56,\"at\":30,") != std::string::npos);
  s.items[0]->startQN = 6; // moved in REAPER
  CHECK(anchorQN() == 6);

  // A loop that never gets going (REAPER refused to play) is put back after a while.
  s.repeat = 0;
  CHECK(transport::toggleLoop(0, 4) == "playing" && s.repeat == 1);
  s.playState = 0;
  for (int i = 0; i < 60; i++) transport::onTimer();
  CHECK(s.repeat == 1);
  transport::onTimer();
  CHECK(s.repeat == 0 && s.cursor == 30);

  // Pausing Easy Midi's loop keeps it; Play while paused starts the bar again, not where it paused.
  s.loopStart = 1; s.loopEnd = 3; s.repeat = 0;
  CHECK(transport::toggleLoop(0, 4) == "playing");
  s.playState = 2;
  s.playPosition = 3.9;
  transport::onTimer();
  CHECK(s.repeat == 1 && s.loopStart == 3);
  CHECK(transport::toggleLoop(0, 4) == "playing" && s.stops == 2 && s.playPosition == 3);
  transport::onTimer();
  s.playState = 0;
  transport::onTimer();
  CHECK(s.repeat == 0 && s.loopStart == 1 && s.cursor == 30);

  // A loop still active in another project tab is put back there before one starts in this
  // tab, and the cursor held for that tab doesn't move bar 1 here. (The mock has one transport.)
  s.items[0]->deleted = true; // unlinked: bar 1 where the next item goes, the bar at the edit cursor
  s.timeSigs = {{0, 4, 4}};
  s.cursor = 11; // quarter note 22, in the bar from 20
  CHECK(anchorQN() == 20);
  s.cursor = 10; s.loopStart = 1; s.loopEnd = 3; s.repeat = 0;
  CHECK(transport::toggleLoop(4, 4) == "playing" && s.loopStart == 12 && s.cursor == 12);
  transport::onTimer();
  s.project = 2;
  CHECK(anchorQN() == 24); // tab 2's own edit cursor, not tab 1's held one
  s.playState = 0;
  CHECK(transport::toggleLoop(0, 4) == "playing");
  // Tab 1 was put back (cursor 10 s), then the loop starts at the bar from there.
  CHECK(s.loopStart == 10 && s.loopEnd == 12 && s.repeat == 1 && s.cursor == 10);
  transport::onTimer();
  s.playState = 0;
  transport::onTimer();
  CHECK(s.loopStart == 1 && s.loopEnd == 3 && s.repeat == 0 && s.cursor == 10);
  s.project = 1;

  // Nonsense lengths don't start anything.
  CHECK(transport::toggleLoop(0, 0) == "stopped" && s.plays == 6);
  std::puts("transport tests passed");
}
