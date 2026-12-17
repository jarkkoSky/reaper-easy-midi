#include "editor.h"

#include <cstdlib>
#include <stdexcept>

#include "song.h"
#include "webview/webview.h"

#ifdef _WIN32
#include "reaper_api.h"
#else
#include <gtk/gtk.h>
#endif

namespace easymidi::editor {
namespace {

webview::webview *g_view = nullptr;
#ifdef _WIN32
HWND g_window = nullptr;
#else
GtkWidget *g_window = nullptr;
#endif

// window.easyMidiInsert(payload) in the page resolves with e.g. "9 notes on Drums"
// or rejects with a message for the user.
void bindBridge() {
  g_view->bind(
      "easyMidiInsert",
      [](const std::string &id, const std::string &request, void *) {
        try {
          const std::string payload = webview::detail::json_parse(request, "", 0);
          g_view->resolve(id, 0, webview::detail::json_escape(insertSong(parseSong(payload))));
        } catch (const std::exception &error) {
          g_view->resolve(id, 1, webview::detail::json_escape(error.what()));
        }
      },
      nullptr);
}

#ifdef _WIN32
void fitWidget() {
  RECT r;
  auto widget = g_view ? g_view->widget() : webview::result<void *>{nullptr};
  if (g_window && widget.ok() && widget.value() && GetClientRect(g_window, &r))
    MoveWindow(static_cast<HWND>(widget.value()), 0, 0, r.right - r.left, r.bottom - r.top, TRUE);
}

LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
  case WM_SIZE: fitWidget(); return 0;
  case WM_CLOSE: ShowWindow(hwnd, SW_HIDE); return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

void createWindow() {
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); // REAPER's UI thread; ignore "already initialized"
  HINSTANCE instance = GetModuleHandleW(nullptr);
  WNDCLASSEXW wc{sizeof(wc)};
  wc.lpfnWndProc = windowProc;
  wc.hInstance = instance;
  wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  wc.lpszClassName = L"EasyMidiEditor";
  RegisterClassExW(&wc);
  g_window = CreateWindowExW(0, wc.lpszClassName, L"Easy Midi", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                             CW_USEDEFAULT, CW_USEDEFAULT, 1280, 820, GetMainHwnd(), nullptr, instance, nullptr);
  if (!g_window) throw std::runtime_error("Could not create the Easy Midi window.");
}

void showWindow(bool show) { ShowWindow(g_window, show ? SW_SHOW : SW_HIDE); if (show) { fitWidget(); SetForegroundWindow(g_window); } }
bool windowVisible() { return g_window && IsWindowVisible(g_window); }
void destroyWindow() { if (g_window) DestroyWindow(g_window); g_window = nullptr; }
#else
void createWindow() {
  if (!gtk_init_check(nullptr, nullptr)) throw std::runtime_error("GTK is not available.");
  g_window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
  gtk_window_set_title(GTK_WINDOW(g_window), "Easy Midi");
  gtk_window_set_default_size(GTK_WINDOW(g_window), 1280, 820);
  g_signal_connect(g_window, "delete-event", G_CALLBACK(+[](GtkWidget *w, GdkEvent *, gpointer) -> gboolean {
                     gtk_widget_hide(w);
                     return TRUE;
                   }), nullptr);
}

void showWindow(bool show) {
  if (show) gtk_window_present(GTK_WINDOW(g_window));
  else gtk_widget_hide(g_window);
}
bool windowVisible() { return g_window && gtk_widget_get_visible(g_window); }
void destroyWindow() { if (g_window) gtk_widget_destroy(g_window); g_window = nullptr; }
#endif

} // namespace

void toggle(const std::string &url) {
  if (!g_view) {
    createWindow();
    g_view = new webview::webview(std::getenv("EASY_MIDI_DEBUG") != nullptr, g_window);
    bindBridge();
    g_view->set_size(1280, 820, WEBVIEW_HINT_NONE);
    g_view->navigate(url);
    showWindow(true);
    return;
  }
  showWindow(!windowVisible());
}

bool isVisible() { return windowVisible(); }

void destroy() {
  delete g_view;
  g_view = nullptr;
  destroyWindow();
}

void *view() { return g_view; }

} // namespace easymidi::editor
