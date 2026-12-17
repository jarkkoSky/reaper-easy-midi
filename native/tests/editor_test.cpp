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
             "toggle();await new Promise(r=>setTimeout(r,300));"
             "testReport(song().notes.length+' / '+$('reaperStatus').textContent+' / '+$('bpm').value+' '+$('top').disabled+' '+$('play').textContent)}"
             "catch(e){testReport('error '+e)}})()");
  pump(15, [&] { return !report.empty(); });
  std::printf("page: %s\n", report.c_str());
  size_t inserted = mock::state.items.empty() ? 0 : mock::state.items[0]->notes.size();
  std::printf("inserted: %zu notes, visible: %d\n", inserted, (int)easymidi::editor::isVisible());
  easymidi::editor::toggle("");
  const bool hidden = !easymidi::editor::isVisible();
  easymidi::editor::destroy();
  const std::string want = std::to_string(inserted) + " / In REAPER: Easy Midi · " + std::to_string(inserted) + " notes / 120 true ■";
  std::printf("REAPER plays: %d, repeat %d, loop %g..%g s\n", mock::state.plays, mock::state.repeat, mock::state.loopStart, mock::state.loopEnd);
  if (inserted == 0 || report != want || !hidden || mock::state.plays != 1 || mock::state.repeat != 1 || mock::state.loopEnd != 2) { std::puts("editor test FAILED"); return 1; }
  std::puts("editor test passed");
}
