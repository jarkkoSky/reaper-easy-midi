#pragma once
#include <string>

// The Easy Midi window: the page from dist/index.html in a native web view.
// Closing the window only hides it, so the composition stays in memory until REAPER exits.
namespace easymidi::editor {

// Shows the window, creating it and loading url the first time. Hides it if it is visible.
void toggle(const std::string &url);
// Shows the window and loads the MIDI item selected in REAPER into it (the page's openReaperItem()).
void openSelected(const std::string &url);
// Called on REAPER's timer: while the window shows, opens the item or track the user selects.
void followSelection();
bool isVisible();
void destroy();
void *view(); // the webview::webview, for tests

} // namespace easymidi::editor
