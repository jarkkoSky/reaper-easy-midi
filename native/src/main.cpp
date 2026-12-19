// Easy Midi REAPER extension entry point. Registers the "Easy Midi: Show/hide step editor" and
// "Easy Midi: Edit selected MIDI item" actions, and an "Easy Midi" item in the Extensions menu.
#define REAPERAPI_IMPLEMENT
#include "reaper_api.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <string>

#include "editor.h"
#include "preview.h"
#include "transport.h"

namespace {

int g_command = 0, g_openCommand = 0;
int (*g_register)(const char *, void *) = nullptr;
void onTimer() {
  easymidi::transport::onTimer();
  easymidi::editor::followSelection();
  easymidi::preview::onTimer();
}

// file:// URL of the page that ReaPack or the zip installs into REAPER's resource folder.
std::string pagePath() { return std::string(GetResourcePath()) + "/Data/easy_midi/index.html"; }

std::string fileUrl(std::string path) {
  std::string url = "file://";
  for (char &c : path) if (c == '\\') c = '/';
  if (!path.empty() && path[0] != '/') url += '/'; // C:/Users/... on Windows
  for (unsigned char c : path) {
    if (isalnum(c) || c == '/' || c == '.' || c == '_' || c == '-' || c == '~' || c == ':') url += (char)c;
    else { char hex[4]; snprintf(hex, sizeof(hex), "%%%02X", c); url += hex; }
  }
  return url;
}

bool onCommand(KbdSectionInfo *, int command, int, int, int, HWND) {
  if (command != g_command && command != g_openCommand) return false;
  const std::string path = pagePath();
  std::error_code ignored;
  if (!std::filesystem::exists(std::filesystem::u8path(path), ignored)) { // UTF-8 path, also on Windows
    ShowConsoleMsg(("Easy Midi: the editor page is missing. Reinstall Easy Midi so that this file exists:\n" + path + "\n").c_str());
    return true;
  }
  try {
    if (command == g_openCommand) easymidi::editor::openSelected(fileUrl(path));
    else easymidi::editor::toggle(fileUrl(path));
  } catch (const std::exception &error) {
    ShowConsoleMsg((std::string("Easy Midi could not open its window: ") + error.what() +
#ifdef _WIN32
                    "\nInstall the Microsoft Edge WebView2 Runtime and try again.\n"
#else
                    "\nInstall WebKitGTK (libwebkit2gtk-4.1) and try again.\n"
#endif
                    ).c_str());
  }
  return true;
}

int toggleState(int command) { return command == g_command ? (easymidi::editor::isVisible() ? 1 : 0) : -1; }

// Puts "Easy Midi" in REAPER's Extensions menu, so the editor opens without the action list.
// Added once, when REAPER first builds the menu; REAPER then shows its check mark from toggleState.
void menuHook(const char *menuId, HMENU menu, int flag) {
  if (flag != 0 || !menu || !menuId || strcmp(menuId, "Main extensions") != 0) return;
#ifdef _WIN32
  MENUITEMINFOA item{}; // the narrow version, whether or not UNICODE is defined
#else
  MENUITEMINFO item{};
#endif
  item.cbSize = sizeof(item);
  item.fMask = MIIM_TYPE | MIIM_ID;
  item.fType = MFT_STRING;
  item.wID = g_command;
  item.dwTypeData = (char *)"Easy Midi";
#ifdef _WIN32
  InsertMenuItemA(menu, GetMenuItemCount(menu), TRUE, &item);
#else
  InsertMenuItem(menu, GetMenuItemCount(menu), TRUE, &item);
#endif
}

} // namespace

extern "C" REAPER_PLUGIN_DLL_EXPORT int REAPER_PLUGIN_ENTRYPOINT(REAPER_PLUGIN_HINSTANCE, reaper_plugin_info_t *rec) {
  if (!rec) {
    if (g_register) g_register("-timer", (void *)onTimer);
    easymidi::transport::restoreNow();
    easymidi::preview::stopAll();
    easymidi::editor::destroy();
    return 0;
  }
  if (rec->caller_version != REAPER_PLUGIN_VERSION || REAPERAPI_LoadAPI(rec->GetFunc) != 0) return 0;
  easymidi::preview::init(rec->GetFunc);
#ifndef _WIN32
  // REAPER's SWELL only forwards window events to GTK widgets once GTK is loaded.
  // Without it, opening a GTK window would take over REAPER's event handling, so leave the action out.
  if (!SWELL_ExtendedAPI || !SWELL_ExtendedAPI("LOAD_GTK", nullptr)) {
    ShowConsoleMsg("Easy Midi: this REAPER build cannot show GTK windows, so the editor is unavailable.\n");
    return 0;
  }
#endif
  custom_action_register_t action{0, "EASYMIDI_SHOW_EDITOR", "Easy Midi: Show/hide step editor", nullptr};
  g_command = rec->Register("custom_action", &action);
  if (!g_command) return 0;
  custom_action_register_t open{0, "EASYMIDI_OPEN_SELECTED", "Easy Midi: Edit selected MIDI item", nullptr};
  g_openCommand = rec->Register("custom_action", &open);
  rec->Register("hookcommand2", (void *)onCommand);
  rec->Register("toggleaction", (void *)toggleState);
  g_register = rec->Register;
  rec->Register("timer", (void *)onTimer);
  // Optional, so that a REAPER without it still loads the action. Another extension may already
  // have added the Extensions menu, so its answer doesn't matter: the hook adds our item either way.
  rec->Register("hookcustommenu", (void *)menuHook);
  if (auto addExtensionsMenu = (bool (*)())rec->GetFunc("AddExtensionsMainMenu")) addExtensionsMenu();
  return 1;
}
