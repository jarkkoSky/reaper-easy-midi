#pragma once
// Notes the editor plays while you write them, through the instrument on the track being edited,
// so they sound like the item will. Each note plays as a short MIDI file through a REAPER track
// preview, which sends it into the track's FX chain.

namespace easymidi::preview {

// Looks up the REAPER functions previews need. Without them (an older REAPER, the tests), play()
// returns false and the editor plays its own sounds.
void init(void *(*getFunc)(const char *name));

// Plays one note (channel 0-15, pitch 0-127, velocity 1-127) for `seconds` at `volume` (0-1)
// through the track the editor shows (or the selected track). Returns false when there is no
// track with an instrument to play it, so the editor plays its own sound instead.
bool play(int chan, int pitch, int vel, double seconds, double volume);

// From REAPER's timer: ends previews whose note is over.
void onTimer();

// Ends every preview now (the extension unloads).
void stopAll();

} // namespace easymidi::preview
