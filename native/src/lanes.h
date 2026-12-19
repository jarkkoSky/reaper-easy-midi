#pragma once
// Drum maps per track: the page's lane setup (names, MIDI notes, channels), saved with the
// track an item is written to and, as a fallback for other tracks, with its instrument.
// The setup is the page's own percent-encoded JSON; the extension only stores it.
#include <string>

namespace easymidi {

// True for text the page could have sent: percent-encoded and not too long to store.
bool validLanes(const std::string &encoded);

// request is "guid lanes" from the page. Saves the lanes in the track of the active project
// with that GUID (P_EXT, kept in the project) and under its instrument's name (REAPER's
// ExtState, kept across projects). Touches no item and adds no undo point.
// Throws std::runtime_error with a message for the user.
void saveLanes(const std::string &request);

// "guid\nname\nlanes\ninstrument" for the first selected track, where lanes are the track's own,
// or else those saved for its instrument, or else empty, and instrument is the name of the track's
// first instrument FX (empty without one). Empty with no track selected.
std::string selectedTrackLanes();

} // namespace easymidi
