// Loads reaper_easymidi.so the way REAPER does, with the mock API behind GetFunc,
// and runs its action against a resource folder laid out like an install.
#include <dlfcn.h>
#include <gtk/gtk.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "mock_reaper.h"
#include "reaper_api.h"

namespace fs = std::filesystem;
static std::map<std::string, void *> registered;
static std::map<std::string, void *> api;
static std::map<std::string, int> actions; // command ids by action id

// The Extensions menu, as SWELL's InsertMenuItem builds it.
struct MenuEntry { int pos, id; std::string label; };
static std::vector<MenuEntry> menuEntries;

int main() {
  mock::install();
#define API(name) api[#name] = (void *)name
  API(CountTracks); API(CreateNewMIDIItemInProj); API(GetActiveTake); API(GetCursorPosition); API(GetMainHwnd);
  API(GetMediaTrackInfo_Value); API(GetResourcePath); API(GetSelectedTrack); API(GetSetMediaItemTakeInfo_String);
  API(GetSetMediaTrackInfo_String); API(GetTrack); API(InsertTrackAtIndex); API(MIDI_GetPPQPosFromProjQN);
  API(MIDI_InsertNote); API(MIDI_Sort); API(SetOnlyTrackSelected); API(ShowConsoleMsg); API(TimeMap2_timeToQN);
  API(Undo_BeginBlock2); API(Undo_EndBlock2); API(UpdateArrange); API(ValidatePtr2); API(TakeIsMIDI);
  API(GetMediaItemInfo_Value); API(MIDI_SetItemExtents); API(MIDI_CountEvts); API(MIDI_DeleteNote);
  API(Undo_OnStateChange_Item); API(GetMediaItem_Track); API(EnumProjects); API(GetSetMediaItemInfo_String);
  API(GetPlayStateEx); API(GetPlayPositionEx); API(TimeMap2_QNToTime); API(TimeMap_GetTimeSigAtTime);
  API(GetSet_LoopTimeRange2); API(GetSetRepeatEx); API(SetEditCurPos2); API(OnPlayButtonEx); API(OnStopButtonEx);
  api["AddExtensionsMainMenu"] = (void *)+[]() { mock::state.extensionsMenu = true; return false; }; // false: already there
  API(CountTrackMediaItems); API(GetTrackMediaItem); API(TimeMap_QNToMeasures);
  API(GetExtState); API(SetExtState); API(TrackFX_GetInstrument); API(TrackFX_GetFXName); API(MarkProjectDirty);
    API(CountSelectedMediaItems); API(GetSelectedMediaItem); API(MIDI_GetNote); API(MIDI_GetProjQNFromPPQPos);
  API(TimeMap_GetTimeSigAtTime); API(TimeMap2_QNToTime); 
  API(GetMediaItemTake_Source); API(GetMediaSourceLength); API(GetMediaItemTakeInfo_Value); API(MIDI_GetHash);

  // A resource folder with a space in its path, like "REAPER Media".
  fs::path root = fs::temp_directory_path() / "easy midi resource";
  fs::remove_all(root);
  mock::state.resourcePath = root.string();

  void *plugin = dlopen(EASYMIDI_PLUGIN, RTLD_NOW | RTLD_LOCAL);
  if (!plugin) { std::printf("dlopen: %s\n", dlerror()); return 1; }
  // REAPER hands SWELL's functions to the extension first: LOAD_GTK and the menu functions matter here.
  auto swellMain = (int (*)(void *, unsigned int, void *))dlsym(plugin, "SWELL_dllMain");
  if (!swellMain) { std::puts("SWELL_dllMain is not exported"); return 1; }
  swellMain(nullptr, 1 /* DLL_PROCESS_ATTACH */, (void *)+[](const char *name) -> void * {
    if (!strcmp(name, "SWELL_ExtendedAPI"))
      return (void *)+[](const char *key, void *) -> void * { return strcmp(key, "LOAD_GTK") ? nullptr : (void *)"OK"; };
    if (!strcmp(name, "GetMenuItemCount")) return (void *)+[](HMENU) { return (int)menuEntries.size() + 3; };
    if (!strcmp(name, "InsertMenuItem"))
      return (void *)+[](HMENU, int pos, BOOL byPos, MENUITEMINFO *mi) {
        if (byPos && (mi->fMask & MIIM_ID) && (mi->fMask & MIIM_TYPE) && mi->fType == MFT_STRING)
          menuEntries.push_back({pos, (int)mi->wID, mi->dwTypeData});
      };
    return nullptr;
  });
  auto entry = (int (*)(void *, reaper_plugin_info_t *))dlsym(plugin, "ReaperPluginEntry");
  reaper_plugin_info_t rec{};
  rec.caller_version = REAPER_PLUGIN_VERSION;
  rec.Register = [](const char *name, void *info) -> int {
    registered[name] = info;
    if (!strcmp(name, "custom_action")) {
      auto *a = (custom_action_register_t *)info;
      std::printf("action %s: %s\n", a->idStr, a->name);
      return actions[a->idStr] = 40000 + (int)actions.size();
    }
    return 1;
  };
  rec.GetFunc = [](const char *name) -> void * { auto i = api.find(name); return i == api.end() ? nullptr : i->second; };
  if (entry(nullptr, &rec) != 1) { std::puts("entry point refused to load"); return 1; }

  auto command = (bool (*)(KbdSectionInfo *, int, int, int, int, HWND))registered["hookcommand2"];
  auto toggle = (int (*)(int))registered["toggleaction"];
  if (command(nullptr, 1, 0, 0, 0, nullptr)) { std::puts("handled another command"); return 1; }

  // Extensions menu: one "Easy Midi" item for the action, added when REAPER first builds that menu only.
  auto menuHook = (void (*)(const char *, HMENU, int))registered["hookcustommenu"];
  if (!mock::state.extensionsMenu || !menuHook) { std::puts("no Extensions menu hook"); return 1; }
  HMENU fakeMenu = (HMENU)&menuEntries;
  menuHook("Main extensions", fakeMenu, 1); // shown again: nothing new
  menuHook("Main toolbar", fakeMenu, 0);    // another menu
  menuHook("Main extensions", nullptr, 0);
  menuHook("Main extensions", fakeMenu, 0);
  for (auto &e : menuEntries) std::printf("menu item at %d: %s (command %d)\n", e.pos, e.label.c_str(), e.id);
  if (menuEntries.size() != 1 || menuEntries[0].id != 40000 || menuEntries[0].label != "Easy Midi" || menuEntries[0].pos != 3) {
    std::puts("Extensions menu item is wrong");
    return 1;
  }

  // Before the page is installed: a console message, no window.
  command(nullptr, 40000, 0, 0, 0, nullptr);
  std::printf("console: %s", mock::state.console.c_str());
  if (mock::state.console.find("page is missing") == std::string::npos || toggle(40000) != 0) return 1;

  // Installed layout: Data/easy_midi/index.html + kit/kit.js.
  fs::create_directories(root / "Data/easy_midi/kit");
  fs::copy_file(EASYMIDI_PAGE_DIR "/index.html", root / "Data/easy_midi/index.html");
  fs::copy_file(EASYMIDI_PAGE_DIR "/kit/kit.js", root / "Data/easy_midi/kit/kit.js");
  gtk_init(nullptr, nullptr);
  command(nullptr, 40000, 0, 0, 0, nullptr);
  auto end = std::chrono::steady_clock::now() + std::chrono::seconds(4);
  while (std::chrono::steady_clock::now() < end) g_main_context_iteration(nullptr, FALSE);
  const int shown = toggle(40000);
  command(nullptr, 40000, 0, 0, 0, nullptr);
  const int hidden = toggle(40000);
  command(nullptr, 40000, 0, 0, 0, nullptr);
  const int again = toggle(40000);
  std::printf("toggle state: %d, %d, %d\n", shown, hidden, again);
  // "Edit selected MIDI item" shows the window and loads the selected item into the page.
  auto *item = new mock::Item{nullptr, 0, 4};
  mock::state.tracks.push_back(new mock::Track{"Drums", 1});
  item->track = mock::state.tracks.back();
  item->guid = "{selected}", item->selected = true;
  item->notes = {{0, 240, 9, 36, 100}, {960, 1200, 9, 38, 100}, {1920, 2160, 9, 36, 100}};
  mock::state.items.push_back(item);
  const int open = actions["EASYMIDI_OPEN_SELECTED"];
  command(nullptr, 40000, 0, 0, 0, nullptr); // hide first: opening must show it again
  command(nullptr, open, 0, 0, 0, nullptr);
  const int openedVisible = toggle(40000);
  end = std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (std::chrono::steady_clock::now() < end) g_main_context_iteration(nullptr, FALSE);
  std::printf("open selected: visible %d, toggle state of open action %d\n", openedVisible, toggle(open));
  entry(nullptr, nullptr); // REAPER unloading
  fs::remove_all(root);
  if (shown != 1 || hidden != 0 || again != 1 || openedVisible != 1 || open != 40001 || toggle(open) != -1) { std::puts("plugin test FAILED"); return 1; }
  std::puts("plugin test passed");
}
