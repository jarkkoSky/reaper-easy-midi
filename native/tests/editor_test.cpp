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
  size_t inserted = mock::state.items.empty() ? 0 : mock::state.items[0]->notes.size();
  std::printf("inserted: %zu notes, visible: %d\n", inserted, (int)easymidi::editor::isVisible());
  easymidi::editor::toggle("");
  const bool hidden = !easymidi::editor::isVisible();
  easymidi::editor::destroy();
  const std::string saved = mock::state.tracks[0]->ext["easymidi_lanes"];
  std::printf("saved lanes: %.60s...\n", saved.c_str());
  // Renaming the lane saves it with the track, without another write to the item.
  if (saved.rfind("%5B%7B%22kind%22%3A0%2C%22p%22%3A36%2C%22name%22%3A%22Kick%20in%22%7D", 0) != 0 || mock::state.items.size() != 1) {
    std::puts("editor test FAILED: lanes not saved with the track");
    return 1;
  }
  const std::string want = "Big kick / " + std::to_string(inserted) + " / In REAPER: Easy Midi · " + std::to_string(inserted) + (inserted == 1 ? " note" : " notes") + " / 120 true ■";
  std::printf("REAPER plays: %d, repeat %d, loop %g..%g s\n", mock::state.plays, mock::state.repeat, mock::state.loopStart, mock::state.loopEnd);
  if (inserted == 0 || report != want || !hidden || mock::state.plays != 1 || mock::state.repeat != 1 || mock::state.loopEnd != 2) { std::puts("editor test FAILED"); return 1; }
  std::puts("editor test passed");
}
