// Opens dist/index.html in the native window outside REAPER (mock API), clicks
// "Send to REAPER" and checks what the extension inserted. Run under xvfb-run.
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
  view->eval("(async()=>{try{await checkReaper();const button=$('reaper');if(button.hidden)return testReport('button hidden');"
             "button.click();for(let i=0;i<50&&!$('confirmation').textContent;i++)await new Promise(r=>setTimeout(r,100));"
             "testReport(song().notes.length+' / '+$('confirmation').textContent)}catch(e){testReport('error '+e)}})()");
  pump(15, [&] { return !report.empty(); });
  std::printf("page: %s\n", report.c_str());
  size_t inserted = mock::state.items.empty() ? 0 : mock::state.items[0]->notes.size();
  std::printf("inserted: %zu notes, visible: %d\n", inserted, (int)easymidi::editor::isVisible());
  easymidi::editor::toggle("");
  const bool hidden = !easymidi::editor::isVisible();
  easymidi::editor::destroy();
  const std::string want = std::to_string(inserted) + " / Inserted " + std::to_string(inserted) + " notes on Easy Midi in REAPER.";
  if (inserted == 0 || report != want || !hidden) { std::puts("editor test FAILED"); return 1; }
  std::puts("editor test passed");
}
