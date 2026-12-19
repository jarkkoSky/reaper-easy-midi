// Parses patterns and syncs them into REAPER through the mock API.
#include <algorithm>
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
  // Another project tab is active: no write into the other tab, and no copy of its item here.
  mock::state.project = 2;
  try { syncSong(two); CHECK(false); } catch (const std::runtime_error &e) { CHECK(std::string(e.what()).find("another project tab") != std::string::npos); }
  CHECK(mock::state.items.size() == 4 && mock::state.items[3]->notes.size() == 2);
  unlink(); // what "New item" does: a new item in this tab
  CHECK(syncSong(two) == "Drums · 1 note" && mock::state.items.size() == 5);

  // Opening the selection: the selected MIDI item's notes from the item's start, in REAPER's bars.
  // Later syncs rewrite that item. An audio item doesn't count; with nothing selected, a message.
  for (auto *i : mock::state.items) i->selected = false;
  for (auto *t : mock::state.tracks) t->selected = false;
  // With nothing selected, the item being edited is read again.
  CHECK(openSelection() == "easymidi 1|ppq 3360|length 26880|meter 0 4 4|meter 13440 4 4|note 0 1680 9 36 100|skipped 0|track {track-2}|where Drums");
  unlink();
  try { openSelection(); CHECK(false); } catch (const std::runtime_error &e) { CHECK(std::string(e.what()) == "Select a MIDI item or a track in REAPER first."); }
  auto *drumTrack = mock::state.tracks[1];
  auto *audio = new mock::Item{drumTrack, 0, 4};
  audio->midi = false, audio->selected = true;
  auto *mine = new mock::Item{drumTrack, 8, 20};
  mine->guid = "{mine}", mine->selected = true;
  // A muted note, notes hidden before and after the item's edges, and a note running past its end.
  mine->notes = {{0, 240, 9, 36, 100}, {960, 1920, 0, 60, 90}, {1920, 2400, 9, 38, 80, true},
                 {-480, 480, 9, 42, 100}, {12 * 960, 13 * 960, 9, 42, 100}, {11 * 960, 13 * 960, 0, 64, 127}};
  mock::state.items.push_back(audio);
  mock::state.items.push_back(mine);
  mock::state.timeSigs = {{0, 4, 4}, {16, 3, 4}};
  CHECK(openSelection() == "easymidi 1|ppq 3360|length 40320|meter 0 4 4|meter 13440 4 4|meter 26880 3 4|meter 36960 3 4"
                           "|note 0 840 9 36 100|note 3360 3360 0 60 90|note 36960 6720 0 64 127|skipped 1|track {track-2}|where Drums");
  CHECK(!selectionChanged()); // what was just opened
  const size_t before = mock::state.items.size();
  CHECK(syncSong(one) == "Drums · 2 notes" && mock::state.items.size() == before);
  // The editor's notes replace the shown ones; the muted and hidden notes stay. The length is kept
  // when it doesn't change, and follows the song when it does.
  CHECK(mine->notes.size() == 5 && mine->startQN == 8 && mine->endQN == 12 && mock::state.undo.back() == "Easy Midi: edit");
  CHECK(std::count_if(mine->notes.begin(), mine->notes.end(), [](auto &n) { return n.muted || n.s < 0 || n.s >= 12 * 960; }) == 3);
  // An edit made in REAPER to the item being edited makes the editor read it again.
  CHECK(!selectionChanged());
  mine->notes.push_back({4 * 960, 4 * 960 + 240, 9, 40, 100});
  CHECK(selectionChanged() && !selectionChanged());
  openSelection(); // what the editor does then
  CHECK(syncSong(one) == "Drums · 2 notes" && !selectionChanged()); // its own writes don't count
  // A change made in REAPER that the editor hasn't read again is never written over.
  mine->notes.push_back({2 * 960, 2 * 960 + 240, 9, 41, 100});
  try { syncSong(one); CHECK(false); } catch (const std::runtime_error &e) { CHECK(std::string(e.what()).find("changed in REAPER") != std::string::npos); }
  CHECK(std::any_of(mine->notes.begin(), mine->notes.end(), [](auto &n) { return n.pitch == 41; }));
  CHECK(selectionChanged() == LinkedItemChanged && !selectionChanged());
  // Not even once the change was seen: only after the editor has read the item again.
  try { syncSong(one); CHECK(false); } catch (const std::runtime_error &e) { CHECK(std::string(e.what()).find("changed in REAPER") != std::string::npos); }
  CHECK(openSelection().find(" 9 41 100|") != std::string::npos);
  CHECK(syncSong(one) == "Drums · 2 notes");
  // A longer song shows notes that were hidden past the item's end (the 42 at QN 12): they stay,
  // and the editor reads the item again.
  const Song longer = parseSong("easymidi 1|ppq 3360|length 53760|meter 0 4 4|note 0 1680 9 36 100");
  CHECK(syncSong(longer) == "Drums · 1 note" && mine->endQN == 24);
  CHECK(std::any_of(mine->notes.begin(), mine->notes.end(), [](auto &n) { return n.pitch == 42 && n.s == 12 * 960; }));
  CHECK(syncSong(longer) == "Drums · 1 note"); // writes still go on
  CHECK(selectionChanged() == SelectionMoved && !selectionChanged());
  // Growing over nothing hidden needs no new read.
  CHECK(syncSong(one) == "Drums · 2 notes" && syncSong(two) == "Drums · 1 note" && !selectionChanged());
  // A note just under half a tick before the item start is shown, so it is replaced, not doubled.
  mine->notes.push_back({-0.1, 240, 9, 49, 100});
  CHECK(openSelection().find("|note 0 840 9 49 100|") != std::string::npos);
  CHECK(syncSong(one) == "Drums · 2 notes");
  CHECK(std::none_of(mine->notes.begin(), mine->notes.end(), [](auto &n) { return n.pitch == 49; }));
  // A name with "|" can't break the payload.
  drumTrack->name = "Kit | Room";
  CHECK(openSelection().find("|where Kit / Room") != std::string::npos);
  drumTrack->name = "Drums";
  // The page's groove is kept with the item and sent back when it opens; a song without one clears it.
  CHECK(parseSong("easymidi 1|ppq 3360|length 13440|groove 58 16 40 30 7").groove == "58 16 40 30 7");
  CHECK(parseSong("easymidi 1|ppq 3360|length 13440|groove  58 x|16;").groove == "58");
  const Song swung = parseSong("easymidi 1|ppq 3360|length 13440|meter 0 4 4|groove 66 16 0 0 1|note 0 1680 9 36 100");
  CHECK(syncSong(swung) == "Drums · 1 note" && mine->ext["easymidi_groove"] == "66 16 0 0 1");
  CHECK(openSelection().find("|meter 0 4 4|groove 66 16 0 0 1|resolution 960|note ") != std::string::npos);
  CHECK(syncSong(one) == "Drums · 2 notes" && !mine->ext.count("easymidi_groove"));
  CHECK(openSelection().find("groove") == std::string::npos);
  // Lanes muted or soloed in the editor: their notes are written muted, so REAPER plays what the
  // editor would, and come back as the editor's notes with the mix. Notes muted in REAPER stay skipped.
  CHECK(parseSong("easymidi 1|ppq 3360|length 13440|mix m9:36 s0:60 x;|").mix == "m9:36 s0:60");
  CHECK(parseSong("easymidi 1|ppq 3360|length 13440|note 0 1680 9 36 100 1").notes[0].muted);
  CHECK(!parseSong("easymidi 1|ppq 3360|length 13440|note 0 1680 9 36 100").notes[0].muted);
  const Song soloed = parseSong("easymidi 1|ppq 3360|length 13440|meter 0 4 4|mix s0:60|note 0 1680 9 36 100 1|note 3360 1680 0 60 90");
  CHECK(syncSong(soloed) == "Drums · 2 notes" && mine->ext["easymidi_mix"] == "s0:60" && mine->ext["easymidi_silent"] == "0:1188");
  auto kickNote = std::find_if(mine->notes.begin(), mine->notes.end(), [](auto &n) { return n.pitch == 36; });
  CHECK(kickNote != mine->notes.end() && kickNote->muted);
  mine->notes.push_back({1920, 2160, 0, 62, 80, true}); // muted in REAPER by the user (one more is from above)
  const std::string opened = openSelection();
  CHECK(opened.find("|resolution") == std::string::npos && opened.find("|mix s0:60|note 0 1680 9 36 100 1|note 3360 1680 0 60 90|skipped 2") != std::string::npos);
  // Unsoloing writes the kick back unmuted, once, and leaves the user's muted note alone.
  CHECK(syncSong(one) == "Drums · 2 notes" && !mine->ext.count("easymidi_mix") && !mine->ext.count("easymidi_silent"));
  CHECK(std::count_if(mine->notes.begin(), mine->notes.end(), [](auto &n) { return n.pitch == 36; }) == 1);
  CHECK(std::none_of(mine->notes.begin(), mine->notes.end(), [](auto &n) { return n.pitch == 36 && n.muted; }));
  CHECK(std::count_if(mine->notes.begin(), mine->notes.end(), [](auto &n) { return n.pitch == 62 && n.muted; }) == 1);
  mine->notes.erase(std::remove_if(mine->notes.begin(), mine->notes.end(), [](auto &n) { return n.pitch == 62; }), mine->notes.end());
  // A kick muted in REAPER by the user, then the kick lane muted in the editor: only the editor's
  // own muted kick is replaced on the next writes, never the user's.
  mine->notes.push_back({2880, 3120, 9, 36, 90, true});
  openSelection(); // changed here, as in REAPER: read again before the next write
  const Song kickMuted = parseSong("easymidi 1|ppq 3360|length 13440|meter 0 4 4|mix m9:36|note 0 1680 9 36 100 1|note 3360 1680 0 60 90");
  CHECK(syncSong(kickMuted) == "Drums · 2 notes" && mine->ext["easymidi_silent"] == "0:1188");
  CHECK(syncSong(kickMuted) == "Drums · 2 notes");
  CHECK(std::count_if(mine->notes.begin(), mine->notes.end(), [](auto &n) { return n.pitch == 36 && n.muted; }) == 2);
  CHECK(std::count_if(mine->notes.begin(), mine->notes.end(), [](auto &n) { return n.pitch == 36 && n.s == 2880 && n.vel == 90; }) == 1);
  CHECK(openSelection().find("|note 0 1680 9 36 100 1|note 3360 1680 0 60 90|skipped 2") != std::string::npos);
  CHECK(syncSong(one) == "Drums · 2 notes" && !mine->ext.count("easymidi_silent"));
  CHECK(std::count_if(mine->notes.begin(), mine->notes.end(), [](auto &n) { return n.pitch == 36 && n.muted; }) == 1);
  mine->notes.erase(std::remove_if(mine->notes.begin(), mine->notes.end(), [](auto &n) { return n.s == 2880; }), mine->notes.end());
  openSelection();
  // A long list is kept in parts, and a shorter one clears the parts it no longer needs.
  {
    std::string many = "easymidi 1|ppq 3360|length 13440|meter 0 4 4|mix m9:36";
    for (int i = 0; i < 400; ++i) many += "|note " + std::to_string(i * 33) + " 30 9 36 100 1";
    CHECK(syncSong(parseSong(many)) == "Drums · 400 notes" && mine->ext.count("easymidi_silent1"));
    CHECK(openSelection().find("skipped 1|") != std::string::npos);
    CHECK(syncSong(one) == "Drums · 2 notes" && !mine->ext.count("easymidi_silent") && !mine->ext.count("easymidi_silent1"));
  }

  // A looped item that repeats its MIDI can't be edited.
  mine->loop = true, mine->sourceQN = 2;
  try { openSelection(); CHECK(false); } catch (const std::runtime_error &e) { CHECK(std::string(e.what()).find("looped") != std::string::npos); }
  mine->loop = false;

  // Following the selection: another item opens; clicking its own track away from items doesn't.
  CHECK(!selectionChanged());
  mine->selected = false, audio->selected = false;
  auto *other = new mock::Item{mock::state.tracks[0], 0, 4};
  other->guid = "{other}", other->selected = true;
  mock::state.items.push_back(other);
  CHECK(selectionChanged() && !selectionChanged());
  other->selected = false;
  drumTrack->selected = true;
  mock::state.cursor = 100; // past every item: the linked item's track, so stay
  CHECK(openSelection().find("|new|") != std::string::npos); // explicit open: empty bars for a new item
  mock::state.tracks[0]->selected = true, drumTrack->selected = false;
  CHECK(selectionChanged());
  // The track's item under the edit cursor opens.
  mock::state.cursor = 1;
  CHECK(openSelection().find("|where Easy Midi") != std::string::npos && openSelection().find("|new|") == std::string::npos);
  const size_t count = mock::state.items.size();
  // A track without an item at the cursor: the next sync creates one there.
  mock::state.cursor = 50;
  CHECK(openSelection().find("|length 0|meter 0 3 4|new|track {track-1}|where Easy Midi") != std::string::npos);
  // Before anything is written, the empty bars follow the edit cursor to another bar (QN 103..106),
  // but not within their own bar.
  CHECK(!selectionChanged());
  mock::state.cursor = 51; // QN 102, still in bar 100..103
  CHECK(!selectionChanged());
  mock::state.cursor = 52;
  CHECK(selectionChanged() == SelectionMoved && !selectionChanged());
  // A move while REAPER plays is taken as seen: the bars stay.
  mock::state.playState = 1, mock::state.cursor = 53; // QN 106
  CHECK(!selectionChanged());
  mock::state.playState = 0;
  CHECK(!selectionChanged());
  mock::state.cursor = 50;
  CHECK(selectionChanged() == SelectionMoved);
  CHECK(openSelection().find("|new|") != std::string::npos && !selectionChanged());
  // The item goes on that track at that cursor, even if the selection or cursor moved meanwhile.
  mock::state.tracks[0]->selected = false, mock::state.cursor = 70;
  CHECK(syncSong(one) == "Easy Midi · 2 notes" && mock::state.items.size() == count + 1 && mock::state.items.back()->startQN == 100);
  CHECK(mock::state.items.back()->track == mock::state.tracks[0]);
  // An item put where the empty bars were since: the new one goes after it, not on top of it.
  mock::state.tracks[0]->selected = true, mock::state.cursor = 52; // QN 104, where the item just made ends
  CHECK(openSelection().find("|new|") != std::string::npos);
  mock::state.items.push_back(new mock::Item{mock::state.tracks[0], 104, 110});
  CHECK(syncSong(one) == "Easy Midi · 2 notes" && mock::state.items.back()->startQN >= 110);
  mock::state.tracks[0]->selected = false;
  mock::state.timeSigs = {{0, 4, 4}};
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
  // While an item is being edited, its track's lanes are shown, whatever is selected.
  CHECK(selectedTrackLanes().rfind("{track-", 0) == 0);
  unlink();
  CHECK(selectedTrackLanes() == "");
  mock::state.tracks.push_back(new mock::Track{"", 30, true});
  auto *drums = mock::state.tracks.back();
  drums->instrument = "VSTi: Drum Kit (Maker)";
  CHECK(selectedTrackLanes() == "{track-30}\nTrack 30\n\nVSTi: Drum Kit (Maker)");
  const size_t itemsBefore = mock::state.items.size(), undoBefore = mock::state.undo.size();
  saveLanes("{track-30} " + kick);
  CHECK(drums->ext["easymidi_lanes"] == kick && drums->name.empty() && mock::state.dirty == 1);
  CHECK(mock::state.extState["EasyMidi/lanes VSTi__Drum_Kit__Maker_"] == kick);
  CHECK(mock::state.items.size() == itemsBefore && mock::state.undo.size() == undoBefore);
  CHECK(selectedTrackLanes() == "{track-30}\nTrack 30\n" + kick + "\nVSTi: Drum Kit (Maker)");
  // Another track with the same instrument starts from that map until it has its own.
  drums->selected = false;
  mock::state.tracks.push_back(new mock::Track{"Drums 2", 40, true});
  auto *drums2 = mock::state.tracks.back();
  drums2->instrument = drums->instrument;
  CHECK(selectedTrackLanes() == "{track-40}\nDrums 2\n" + kick + "\nVSTi: Drum Kit (Maker)");
  saveLanes("{track-40} " + snare);
  CHECK(selectedTrackLanes() == "{track-40}\nDrums 2\n" + snare + "\nVSTi: Drum Kit (Maker)" && drums->ext["easymidi_lanes"] == kick);
  // A track that is gone saves nothing; text the page can't have sent is refused.
  saveLanes("{track-99} " + kick);
  CHECK(mock::state.dirty == 2);
  bool refused = false;
  try { saveLanes("{track-30} {\"x\":1}"); } catch (const std::runtime_error &) { refused = true; }
  CHECK(refused && drums->ext["easymidi_lanes"] == kick);
  // No instrument: the last line is empty.
  drums2->instrument = "";
  CHECK(selectedTrackLanes() == "{track-40}\nDrums 2\n" + snare + "\n");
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
