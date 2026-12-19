#pragma once
// REAPER's transport as the editor sees it: tempo, time signatures and play position measured
// from bar 1 of the editor (anchorQN() in song.h), and looping a bar through REAPER.
#include <string>
#include <vector>

namespace easymidi::transport {

// JSON for the page: {"state":<GetPlayState bits>,"pos":<quarter notes from bar 1, or null when
// stopped>,"cursor":<the edit cursor in quarter notes from bar 1, or null with no item or empty
// bars shown>,"at":<the edit cursor in seconds>,"bpm":<tempo at bar 1>,"meters":[[num,den],...]} with REAPER's time signature at the
// start of each bar, the bars laid end to end with the given lengths in quarter notes.
std::string state(const std::vector<double> &barLengthsQN);

// Stops REAPER if it is playing. Otherwise (also when paused) loops startQN..startQN+lengthQN (from bar 1) in REAPER:
// sets the loop points, turns repeat on and starts playback there. Returns "playing" or "stopped".
std::string toggleLoop(double startQN, double lengthQN);

// Called from REAPER's timer: once a loop started by toggleLoop() stops, by any means, puts the
// loop points, time selection, repeat and edit cursor back as they were.
void onTimer();

// Puts back what a loop started by toggleLoop() changed, now (when the extension unloads).
void restoreNow();

} // namespace easymidi::transport
