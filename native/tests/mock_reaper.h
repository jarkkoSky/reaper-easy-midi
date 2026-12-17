#pragma once
// A stand-in for the REAPER API: tempo 120 everywhere (1 quarter note = 0.5 s), take PPQ 960.
#include <string>
#include <vector>

namespace mock {
struct Note { double s, e; int chan, pitch, vel; };
struct Track { std::string name; int number; bool selected = false; };
struct Item { Track *track; double startQN, endQN; std::string takeName; std::vector<Note> notes; bool deleted = false; std::string guid; };
struct State {
  std::vector<Track *> tracks;
  std::vector<Item *> items;
  double cursor = 0;
  std::vector<std::string> undo;
  std::string resourcePath = ".", console;
  int project = 1; // pretend ReaProject* of the active tab
  bool extensionsMenu = false; // AddExtensionsMainMenu was called
};
extern State state;
void install(); // points the REAPER API function pointers at the mock
} // namespace mock
