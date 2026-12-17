#pragma once
#include <string>

// The Easy Midi window: the page from dist/index.html in a native web view.
// Closing the window only hides it, so the composition stays in memory until REAPER exits.
namespace easymidi::editor {

// Shows the window, creating it and loading url the first time. Hides it if it is visible.
void toggle(const std::string &url);
bool isVisible();
void destroy();
void *view(); // the webview::webview, for tests

} // namespace easymidi::editor
