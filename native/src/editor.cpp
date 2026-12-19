#include "editor.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <vector>
#include <stdexcept>

#include "lanes.h"
#include "preview.h"
#include "song.h"
#include "transport.h"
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

// The page calls window.easyMidiSync(payload) after every change, and
// window.easyMidiNewItem(payload) to start a new item. Both resolve with e.g.
// "Drums · 9 notes" or reject with a message for the user.
void bindFunction(const char *name, bool newItem) {
  g_view->bind(
      name,
      [](const std::string &id, const std::string &request, void *arg) {
        if (!g_view) return;
        try {
          const std::string payload = webview::detail::json_parse(request, "", 0);
          const Song song = parseSong(payload);
          if (arg) unlink();
          g_view->resolve(id, 0, webview::detail::json_escape(syncSong(song)));
        } catch (const std::exception &error) {
          g_view->resolve(id, 1, webview::detail::json_escape(error.what()));
        }
      },
      newItem ? g_view : nullptr);
}

// The numbers of a call's JSON argument list, e.g. "[4,3.5,4]". Anything else (null) is NaN,
// so the arguments keep their places. Independent of the process locale.
std::vector<double> numbers(const std::string &request) {
  std::vector<double> found;
  const char *p = request.c_str(), *end = p + request.size();
  if (p < end && *p == '[') p++;
  while (p < end && *p != ']') {
    while (p < end && *p == ' ') p++;
    double v = NAN;
    auto result = std::from_chars(p, end, v);
    if (result.ec != std::errc()) v = NAN;
    found.push_back(v);
    while (p < end && *p != ',' && *p != ']') p++;
    if (p < end && *p == ',') p++;
  }
  return found;
}

// The page polls window.easyMidiTransport(...barLengthsQN) to follow REAPER's tempo, time
// signatures and play cursor, and calls window.easyMidiPlay(startQN, lengthQN) for its play button.
void bindTransport() {
  g_view->bind("easyMidiTransport", [](const std::string &id, const std::string &request, void *) {
    if (!g_view) return;
    g_view->resolve(id, 0, transport::state(numbers(request)));
  }, nullptr);
  g_view->bind("easyMidiPlay", [](const std::string &id, const std::string &request, void *) {
    if (!g_view) return;
    const std::vector<double> args = numbers(request);
    const std::string result = args.size() >= 2 ? transport::toggleLoop(args[0], args[1]) : transport::toggleLoop(0, 0);
    g_view->resolve(id, 0, webview::detail::json_escape(result));
  }, nullptr);
}

// window.easyMidiPreview(channel, pitch, velocity, seconds, volume) plays a note you write through
// the edited track's instrument. "track" when it does, "none" when the page should play it itself.
void bindPreview() {
  g_view->bind("easyMidiPreview", [](const std::string &id, const std::string &request, void *) {
    if (!g_view) return;
    const std::vector<double> a = numbers(request);
    const bool played = a.size() >= 5 && std::isfinite(a[0]) && std::isfinite(a[1]) && std::isfinite(a[2]) &&
                        preview::play((int)a[0], (int)a[1], (int)a[2], a[3], std::isfinite(a[4]) ? a[4] : 1);
    g_view->resolve(id, 0, played ? "\"track\"" : "\"none\"");
  }, nullptr);
}

// Set when "Edit selected MIDI item" runs before the page has loaded: the page asks on start-up.
bool g_openPending = false, g_pageReady = false;

int fitHeight(int css); // per platform, below

void bindBridge() {
  bindFunction("easyMidiSync", false);
  bindFunction("easyMidiNewItem", true);
  bindTransport();
  bindPreview();
  // Drum maps per track, see lanes.h. easyMidiTrack() answers "guid\nname\nlanes\ninstrument" for the
  // selected track; easyMidiSaveLanes("guid lanes") saves the lanes with that track.
  g_view->bind(
      "easyMidiTrack",
      [](const std::string &id, const std::string &, void *) {
        if (!g_view) return;
        try {
          g_view->resolve(id, 0, webview::detail::json_escape(selectedTrackLanes()));
        } catch (const std::exception &error) {
          g_view->resolve(id, 1, webview::detail::json_escape(error.what()));
        }
      },
      nullptr);
  // Resolves with what is selected in REAPER (see openSelection) and links the editor to it.
  g_view->bind(
      "easyMidiOpenItem",
      [](const std::string &id, const std::string &, void *) {
        if (!g_view) return;
        try {
          g_view->resolve(id, 0, webview::detail::json_escape(openSelection()));
        } catch (const std::exception &error) {
          g_view->resolve(id, 1, webview::detail::json_escape(error.what()));
        }
      },
      nullptr);
  g_view->bind(
      "easyMidiSaveLanes",
      [](const std::string &id, const std::string &request, void *) {
        if (!g_view) return;
        try {
          saveLanes(webview::detail::json_parse(request, "", 0));
          g_view->resolve(id, 0, "null");
        } catch (const std::exception &error) {
          g_view->resolve(id, 1, webview::detail::json_escape(error.what()));
        }
      },
      nullptr);
  // easyMidiFitHeight(px): the page asks for a window height that shows it without empty space.
  g_view->bind(
      "easyMidiFitHeight",
      [](const std::string &id, const std::string &request, void *) {
        if (!g_view) return;
        const std::vector<double> args = numbers(request);
        const double css = args.empty() ? NAN : args[0];
        const int fitted = std::isfinite(css) && css >= 1 && css < 100000 ? fitHeight(static_cast<int>(std::ceil(css))) : 0;
        g_view->resolve(id, 0, std::to_string(fitted));
      },
      nullptr);
  // The page calls this once it has loaded. "open" asks it to open the selected item.
  g_view->bind(
      "easyMidiReady",
      [](const std::string &id, const std::string &, void *) {
        if (!g_view) return;
        g_pageReady = true;
        if (g_openPending) selectionSeen();
        g_view->resolve(id, 0, webview::detail::json_escape(g_openPending ? "open" : ""));
        g_openPending = false;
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

void showWindow(bool show) {
  if (!show) { ShowWindow(g_window, SW_HIDE); return; }
  ShowWindow(g_window, IsIconic(g_window) ? SW_RESTORE : SW_SHOW);
  fitWidget();
  SetForegroundWindow(g_window);
}
bool windowVisible() { return g_window && IsWindowVisible(g_window) && !IsIconic(g_window); }

// Gives the window's page area the height of `css` CSS pixels, as far as the screen's work area
// allows, moving the window up if its bottom would go off screen. Keeps the width. Answers the
// height the page got, in CSS pixels, 0 when the window is maximized (the user's choice), or -1
// when it can't be fitted now (minimized).
int fitHeight(int css) {
  if (!g_window || IsIconic(g_window)) return -1;
  if (IsZoomed(g_window)) return 0;
  const int dpi = webview::detail::get_window_dpi(g_window);
  RECT frame, client;
  if (!GetWindowRect(g_window, &frame) || !GetClientRect(g_window, &client)) return 0;
  const int chrome = (frame.bottom - frame.top) - (client.bottom - client.top);
  MONITORINFO monitor{sizeof(monitor)};
  if (!GetMonitorInfoW(MonitorFromWindow(g_window, MONITOR_DEFAULTTONEAREST), &monitor)) return 0;
  const RECT &work = monitor.rcWork;
  const int height = std::min<int>(MulDiv(css, dpi, 96), (work.bottom - work.top) - chrome);
  const int top = std::max<int>(work.top, std::min<int>(frame.top, work.bottom - height - chrome));
  SetWindowPos(g_window, nullptr, frame.left, top, frame.right - frame.left, height + chrome,
               SWP_NOZORDER | SWP_NOACTIVATE);
  return MulDiv(height, 96, dpi);
}
void destroyWindow() { if (g_window) DestroyWindow(g_window); g_window = nullptr; }

// Message-only windows of the webview library on this thread, so a failed start removes only its own.
std::vector<HWND> webviewMessageWindows() {
  std::vector<HWND> found;
  for (HWND w = nullptr; (w = FindWindowExW(HWND_MESSAGE, w, L"webview_message", nullptr));)
    if (GetWindowThreadProcessId(w, nullptr) == GetCurrentThreadId()) found.push_back(w);
  return found;
}
std::vector<HWND> g_messageWindowsBefore;

void detach(HWND hwnd) {
  SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
  SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)DefWindowProcW);
}

// After the web view's constructor throws, its widget and message windows still point at the
// freed engine. Detach them before destroying anything, so no window message reaches freed memory.
void destroyAfterFailedWebview() {
  if (g_window) {
    wchar_t name[32];
    for (HWND child = GetWindow(g_window, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
      if (GetClassNameW(child, name, 32) && !wcscmp(name, L"webview_widget")) detach(child);
  }
  for (HWND w : webviewMessageWindows()) {
    if (std::find(g_messageWindowsBefore.begin(), g_messageWindowsBefore.end(), w) != g_messageWindowsBefore.end()) continue;
    detach(w);
    DestroyWindow(w);
  }
  destroyWindow();
}
#else
void createWindow() {
  // In REAPER, SWELL has already initialized GTK (LOAD_GTK in main.cpp); this is a no-op then.
  // Keep GTK from changing the process locale, which REAPER relies on for number formatting.
  if (!gdk_display_get_default()) {
    gtk_disable_setlocale();
    if (!gtk_init_check(nullptr, nullptr)) throw std::runtime_error("GTK is not available.");
  }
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
bool windowVisible() {
  if (!g_window || !gtk_widget_get_visible(g_window)) return false;
  GdkWindow *w = gtk_widget_get_window(g_window);
  return !w || !(gdk_window_get_state(w) & GDK_WINDOW_STATE_ICONIFIED);
}
void destroyWindow() { if (g_window) gtk_widget_destroy(g_window); g_window = nullptr; }
void destroyAfterFailedWebview() { destroyWindow(); }

// As on Windows above. GTK sizes are in the same logical pixels as the page's CSS pixels.
int fitHeight(int css) {
  GdkWindow *w = g_window ? gtk_widget_get_window(g_window) : nullptr;
  if (!w || (gdk_window_get_state(w) & GDK_WINDOW_STATE_ICONIFIED)) return -1;
  if (gdk_window_get_state(w) & (GDK_WINDOW_STATE_MAXIMIZED | GDK_WINDOW_STATE_FULLSCREEN | GDK_WINDOW_STATE_TILED))
    return 0;
  int width = 0, height = 0;
  gtk_window_get_size(GTK_WINDOW(g_window), &width, &height);
  GdkRectangle frame, work;
  gdk_window_get_frame_extents(w, &frame);
  gdk_monitor_get_workarea(gdk_display_get_monitor_at_window(gdk_window_get_display(w), w), &work);
  const int chrome = std::max(0, frame.height - height);
  const int fitted = std::max(1, std::min(css, work.height - chrome));
  const int top = std::max(work.y, std::min(frame.y, work.y + work.height - fitted - chrome));
  if (top != frame.y) gtk_window_move(GTK_WINDOW(g_window), frame.x, top);
  gtk_window_resize(GTK_WINDOW(g_window), width, fitted);
  return fitted;
}
#endif

} // namespace

// Creating the web view pumps messages (WebView2 start-up), so an action can run again meanwhile.
static bool creating = false;

void toggle(const std::string &url) {
  if (creating) return;
  if (!g_view) {
    creating = true;
    try {
      createWindow();
#ifdef _WIN32
      g_messageWindowsBefore = webviewMessageWindows();
#endif
      g_view = new webview::webview(std::getenv("EASY_MIDI_DEBUG") != nullptr, g_window);
    } catch (const webview::exception &error) {
      creating = false;
      destroyAfterFailedWebview();
#ifdef _WIN32
      // WebView2's start-up loop swallowed REAPER's quit message: post it again.
      if (error.error().code() == WEBVIEW_ERROR_CANCELED) { PostQuitMessage(0); return; }
#endif
      throw std::runtime_error(error.error().message().empty() ? "The web view could not start." : error.error().message());
    } catch (...) {
      creating = false;
      destroyAfterFailedWebview();
      throw;
    }
    creating = false;
    g_pageReady = false;
    bindBridge();
    g_view->set_size(1280, 820, WEBVIEW_HINT_NONE);
    g_view->navigate(url);
    showWindow(true);
    return;
  }
  showWindow(!windowVisible());
}

void openSelected(const std::string &url) {
  if (!g_view) {
    g_openPending = true;
    if (creating) return; // the page asks once it has loaded
    try {
      toggle(url);
    } catch (...) {
      g_openPending = false;
      throw;
    }
    return;
  }
  if (!windowVisible()) showWindow(true);
  selectionSeen(); // the timer mustn't open it a second time
  if (g_pageReady) g_view->eval("openReaperItem()");
  else g_openPending = true;
}

void followSelection() {
  if (!g_view || !g_pageReady || !windowVisible()) return;
  if (const int change = selectionChanged()) g_view->eval(change == LinkedItemChanged ? "openReaperItem(true)" : "openReaperItem()");
}

bool isVisible() { return windowVisible(); }

void destroy() {
  g_openPending = g_pageReady = false;
  delete g_view;
  g_view = nullptr;
  destroyWindow();
}

void *view() { return g_view; }

} // namespace easymidi::editor
