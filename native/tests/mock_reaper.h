#pragma once
// A stand-in for the REAPER API: tempo 120 and 4/4 everywhere (1 quarter note = 0.5 s, a bar = 4 quarter notes), take PPQ 960.
#include <map>
#include <string>
#include <vector>

namespace mock {
struct Note { double s, e; int chan, pitch, vel; bool muted = false; };
struct Track {
  std::string name; int number; bool selected = false;
  std::string instrument; // first instrument FX name, empty for none
  std::map<std::string, std::string> ext; // P_EXT:... values
};
struct Item { Track *track; double startQN, endQN; std::string takeName; std::vector<Note> notes; bool deleted = false; std::string guid; bool selected = false; bool midi = true;
              bool loop = false; double sourceQN = 0; /* 0: as long as the item */
              std::map<std::string, std::string> ext; /* P_EXT:... values */ };
struct State {
  std::vector<Track *> tracks;
  std::vector<Item *> items;
  double cursor = 0;
  std::vector<std::string> undo;
  std::string resourcePath = ".", console;
  double qnError = 0; // subtracted from every time-to-QN conversion, like rounding error
  std::map<std::string, std::string> extState; // "section/key", persisted ones only
  int dirty = 0; // MarkProjectDirty calls
  int project = 1; // pretend ReaProject* of the active tab
  // Transport. Time signature markers as {quarter note, num, den}, sorted, the first at 0.
  std::vector<std::vector<int>> timeSigs{{0, 4, 4}};
  int playState = 0, repeat = 0, plays = 0, stops = 0;
  double playPosition = 0, loopStart = 0, loopEnd = 0, selStart = 0, selEnd = 0;
  bool extensionsMenu = false; // AddExtensionsMainMenu was called
};
extern State state;
void install(); // points the REAPER API function pointers at the mock
} // namespace mock
