// Opens dist/index.html in the native window outside REAPER (mock API), makes an edit
// and checks that the extension wrote it into a MIDI item, that the page took REAPER's tempo
// and that Play started REAPER. Run under xvfb-run.
#include <gtk/gtk.h>

#include <chrono>
#include <cstdio>
#include <string>

#include "editor.h"
#include "mock_reaper.h"
#include "webview/webview.h"

int main() {
  mock::install();
  // The selected track has a drum map from an earlier session: the page must show it.
  mock::state.tracks.push_back(new mock::Track{"Easy Midi", 1, true});
  mock::state.tracks[0]->ext["easymidi_lanes"] = "%5B%7B%22kind%22%3A0%2C%22p%22%3A36%2C%22name%22%3A%22Big%20kick%22%7D%5D";
  gtk_init(nullptr, nullptr);
  easymidi::editor::toggle(std::string("file://") + EASYMIDI_PAGE_DIR + "/index.html");
  auto *view = static_cast<webview::webview *>(easymidi::editor::view());
  std::string report;
  view->bind("testReport", [&](const std::string &request) {
    report = webview::detail::json_parse(request, "", 0);
    return std::string("null");
  });
  auto pump = [](double seconds, auto until) {
    auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (!until() && std::chrono::steady_clock::now() < end) g_main_context_iteration(nullptr, FALSE);
  };
  pump(4, [] { return false; }); // let the page and kit load
  // The window fitted its height to the page (one lane: far less than the 820 px it opened at).
  view->eval("testReport(innerHeight+' '+editorHeight()+' '+userSized)");
  pump(5, [&] { return !report.empty(); });
  std::printf("fit: %s\n", report.c_str());
  int fitHeight = 0, wanted = 0;
  const bool fitted = std::sscanf(report.c_str(), "%d %d", &fitHeight, &wanted) == 2 && fitHeight == wanted &&
                      fitHeight < 600 && report.find("false") != std::string::npos;
  report.clear();
  // An edit (Enter inserts the selected lane) must reach REAPER without any button.
  view->eval("(async()=>{try{await checkReaper();if($('reaper').hidden)return testReport('controls hidden');"
             "document.body.dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',bubbles:true}));"
             "for(let i=0;i<50&&!$('reaperStatus').textContent.startsWith('In REAPER');i++)await new Promise(r=>setTimeout(r,100));"
             "for(let i=0;i<50&&$('bpm').value!=='120';i++)await new Promise(r=>setTimeout(r,100));"
             "const shown=lanes[0].name;openLane(0);$('laneName').value='Kick in';applyLane();await new Promise(r=>setTimeout(r,1500));"
             "toggle();await new Promise(r=>setTimeout(r,300));"
             "testReport(shown+' / '+song().notes.length+' / '+$('reaperStatus').textContent+' / '+$('bpm').value+' '+$('top').disabled+' '+$('play').textContent)}"
             "catch(e){testReport('error '+e)}})()");
  pump(15, [&] { return !report.empty(); });
  std::printf("page: %s\n", report.c_str());
  const std::string pageReport = report;
  size_t inserted = mock::state.items.empty() ? 0 : mock::state.items[0]->notes.size();
  std::printf("inserted: %zu notes, visible: %d\n", inserted, (int)easymidi::editor::isVisible());
  const std::string saved = mock::state.tracks[0]->ext["easymidi_lanes"];
  const size_t itemsAfterEdit = mock::state.items.size();

  // "Edit selected MIDI item": the page loads the selected item, and the next edit rewrites it.
  auto *mine = new mock::Item{mock::state.tracks.at(0), 8, 16};
  mine->guid = "{mine}", mine->selected = true;
  mine->notes = {{0, 240, 9, 36, 100}, {960, 1200, 9, 38, 90}, {4 * 960, 4 * 960 + 480, 0, 60, 80}};
  mock::state.items.push_back(mine);
  report.clear();
  easymidi::editor::openSelected("");
  view->eval("(async()=>{for(let i=0;i<50&&!$('reaperStatus').textContent.startsWith('Editing');i++)await new Promise(r=>setTimeout(r,100));"
             "const opened=$('reaperStatus').textContent;mask=1n;"
             "seek(1680);document.body.dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',bubbles:true}));"
             "for(let i=0;i<50&&!$('reaperStatus').textContent.startsWith('In REAPER');i++)await new Promise(r=>setTimeout(r,100));"
             "testReport(opened+' / '+$('reaperStatus').textContent)})()");
  pump(15, [&] { return !report.empty(); });
  std::printf("open: %s, item now %zu notes, %zu items\n", report.c_str(), mine->notes.size(), mock::state.items.size());
  const bool openedOk = report == "Editing in REAPER: Easy Midi · 3 notes / In REAPER: Easy Midi · 4 notes" &&
                        mine->notes.size() == 4 && mine->startQN == 8 && mine->endQN == 16 && mock::state.items.size() == 2;

  // Following the selection: REAPER's timer opens another item once it is selected.
  easymidi::editor::followSelection(); // nothing changed: nothing happens
  mine->selected = false;
  auto *next = new mock::Item{mock::state.tracks.at(0), 20, 24};
  next->guid = "{next}", next->selected = true;
  next->notes = {{0, 240, 9, 42, 100}};
  mock::state.items.push_back(next);
  report.clear();
  easymidi::editor::followSelection();
  view->eval("(async()=>{for(let i=0;i<50&&!$('reaperStatus').textContent.endsWith('1 note');i++)await new Promise(r=>setTimeout(r,100));"
             "testReport($('reaperStatus').textContent)})()");
  pump(10, [&] { return !report.empty(); });
  std::printf("follow: %s\n", report.c_str());
  const bool followed = report == "Editing in REAPER: Easy Midi · 1 note";

  easymidi::editor::toggle("");
  const bool hidden = !easymidi::editor::isVisible();
  easymidi::editor::destroy();
  std::printf("saved lanes: %.60s...\n", saved.c_str());
  // Renaming the lane saves it with the track, without another write to the item.
  if (saved.rfind("%5B%7B%22kind%22%3A0%2C%22p%22%3A36%2C%22name%22%3A%22Kick%20in%22%7D", 0) != 0 || itemsAfterEdit != 1) {
    std::puts("editor test FAILED: lanes not saved with the track");
    return 1;
  }
  const std::string want = "Big kick / " + std::to_string(inserted) + " / In REAPER: Easy Midi · " + std::to_string(inserted) + (inserted == 1 ? " note" : " notes") + " / 120 true ■";
  std::printf("REAPER plays: %d, repeat %d, loop %g..%g s\n", mock::state.plays, mock::state.repeat, mock::state.loopStart, mock::state.loopEnd);
  if (!fitted) { std::puts("editor test FAILED: the window did not fit the page"); return 1; }
  if (inserted == 0 || pageReport != want || !openedOk || !followed || !hidden || mock::state.plays != 1 || mock::state.repeat != 1 || mock::state.loopEnd != 2) { std::puts("editor test FAILED"); return 1; }
  std::puts("editor test passed");
}
