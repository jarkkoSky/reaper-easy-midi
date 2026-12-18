# Easy Midi

A MIDI step editor for composing drum and pitched parts on one timeline. It runs inside REAPER as a native extension for Windows and Linux, and every change you make goes straight into a MIDI item. The extension shows the same page that runs in a plain browser for development.

## Install in REAPER

The extension needs the Microsoft Edge WebView2 Runtime on Windows, which Windows 10 and 11 already include. On Linux it needs WebKitGTK, e.g. `sudo apt install libwebkit2gtk-4.1-0`, and glibc 2.35 or newer (Ubuntu 22.04, Debian 12 or later).

- **With [ReaPack](https://reapack.com):** Extensions › ReaPack › Import repositories, paste `https://github.com/jarkkoSky/reaper-easy-midi/raw/main/index.xml`, install **Easy Midi (native extension)** and restart REAPER.
- **By hand:** download `easy-midi-extension-windows-x64.zip` or `easy-midi-extension-linux-x86_64.zip` from the latest release or the Build workflow's artifacts. Unzip it into the folder that Options › Show REAPER resource path opens, then restart REAPER. It adds `UserPlugins/reaper_easymidi-*` and `Data/easy_midi/`.

Open **Extensions › Easy Midi** in REAPER's menu bar. It runs the action **Easy Midi: Show/hide step editor**, which you can also put on a toolbar button (right-click a toolbar › Customize toolbar › Add) or a shortcut. There is one window for the whole project, and it follows what you select in REAPER:

- **Click a MIDI item** and the editor shows its notes, in bars counted from the item's start in REAPER's time signatures. Every change you make then rewrites that item within a moment, including undo.
- **Select a track** (with no item selected) and the editor shows that track's MIDI item under the edit cursor. If there isn't one, you get empty bars, and your first note creates an item at the start of that bar.
- Selecting nothing, or clicking the edited item's own track, keeps what the editor shows.

If the item changes in REAPER, for example in REAPER's MIDI editor, by moving its edges, or by a REAPER undo, the editor shows it again. **Easy Midi: Edit selected MIDI item** shows the window and loads the selection. Closing the window only hides it, and while it is hidden it doesn't follow the selection.

Each change is also a step in REAPER's own undo, and the header shows where the notes went. Loading an item clears the editor's undo history, so its undo never writes other bars into the item. **New item** writes the current bars into a new item at the edit cursor's bar, and later changes go to that one. If an item is already in the way on that track, the new item goes on the first bar line at or after the end of the track's last item, so it never covers earlier work. If you delete the item being edited, your next change creates a new one. With no track selected, Easy Midi adds a track. Drums go on channel 10 and pitched notes on channel 1. Notes follow the project's tempo map, so the editor's BPM only affects its own playback. An item keeps at least the length it had, and grows to the last bar with notes. Stepping onto an empty bar or changing the editor's tempo writes nothing.

The editor can't hold everything a MIDI item can, and it tells you when an item it loads is affected. Muted notes, and notes hidden beyond the item's edges, are left as they are. Note lengths are rounded to the nearest note value the editor shows, a note too close to the end of a bar moves to the next bar's first beat, two notes of the same pitch at the same moment become one, and notes on channels other than 10 become pitched notes on channel 1. Velocities at or above the accent velocity become accents, those at or below the ghost velocity become ghost notes, and each lane takes the most common velocity of its other notes. Those changes reach the item with your next edit. Easy Midi can't edit a looped item that repeats its MIDI.

A new editor has no lanes: start with the **Drums** or **Keyboard** preset, or add your own lanes. **Presets** above the lanes lets you pick again later; lanes that already have notes stay after the preset's. There is nothing to set up per track: the lanes (names, MIDI notes, drum or pitched) follow the track you select in REAPER. Select a track and Easy Midi shows the lanes saved for it, or for its instrument on a track that has none of its own. Lanes that already have notes stay below them, so no note changes sound. When you add, edit or remove a lane (or undo that), the lanes are saved with the selected track in the project, and under its instrument for other projects, without touching any item. Selecting a track or writing notes saves no map. A MIDI item you open adds lanes for any pitches it uses that the lanes lack.

Inside REAPER the editor follows REAPER's transport. The BPM shows the project tempo where the item starts (or at the edit cursor before there is an item), and each bar takes REAPER's time signature at that point. If a bar's notes run past REAPER's time signature, the bar keeps its own and the editor says so. While REAPER plays, a needle shows the play cursor, and the editor moves to the bar it enters. You can still step to another bar while it plays. **Play** (Space) loops the current bar in REAPER, so you hear the track's own instrument: it sets REAPER's loop points to the bar, turns repeat on and starts playback there. When playback stops, by either stop button, Easy Midi puts the loop points, time selection, repeat and edit cursor back as they were. Lane previews while you write still use the built-in sounds, and the volume control only sets their level. Inside REAPER the tempo and time signature controls are read-only, since REAPER owns them. The online copy keeps its own tempo and playback.

### Without the extension

The page can also run in REAPER's built-in web interface, in your browser, with a Lua script doing the work in REAPER. It needs no compiled code, so Windows Smart App Control can't block it (it blocks unsigned DLLs such as the extension, with a "Bad Image" error 0xc0e90002 at REAPER's start), and it also works on macOS. It does everything the extension does: live sync, following the selected item or track and REAPER's transport, Play in REAPER and lanes per track. The editor shows in a browser tab instead of a REAPER window, and it doesn't fit the window's height.

1. In Preferences › Control/OSC/web, click **Add**, choose **Web browser interface**, keep port 8080 and click OK.
2. Install **Easy Midi (web interface script)** from ReaPack, or unzip the output of `python3 tools/package_reaper.py` into the resource folder and load `Scripts/Easy Midi/Easy Midi.lua` as a ReaScript. If the native extension's DLL is blocked, uninstall **Easy Midi (native extension)** in ReaPack (or delete `UserPlugins/reaper_easymidi-x64.dll`) so REAPER stops reporting it.
3. Run the action **Script: Easy Midi.lua**. It opens the editor in your browser at `http://localhost:8080/easy_midi.html` and keeps running in REAPER; run it again to stop it. Put it on a toolbar button or a shortcut to start it quickly. You can keep the browser tab open: it reconnects whenever the script runs.

## Try it online

The editor is published to GitHub Pages at [jarkkosky.github.io/reaper-easy-midi](https://jarkkosky.github.io/reaper-easy-midi/) on every push to `main`. The online copy is for trying the editor in a browser. It doesn't write to REAPER, because an https page can't reach REAPER. Use the extension inside REAPER.

## Develop

### Run the page locally

From the repository root, run `python3 -m http.server 8000 --bind 127.0.0.1 --directory dist` and open [Easy Midi](http://127.0.0.1:8000/). No build step is required.

Click a lane name to select it, choose a note value and rhythm, then press Enter to insert. Drag a note block to move it, or drag its right edge to stretch it to another length. Use R for a rest, the arrow keys to move and Space to loop the bar. Press A or G to write accents or ghost notes, Shift+A or Shift+G to change the notes at the cursor (or the ones you just wrote), or Shift+click a note to cycle it. Their velocities are set in the Velocity tab and go into the MIDI export and into REAPER. Click a lane's MIDI number to edit its mapping.

Export your work before reloading. The editor keeps the composition in memory.

### Tests

End-to-end tests use [Playwright](https://playwright.dev/) with TypeScript and live in `tests/`. They start the same local server automatically.

```sh
npm install
sudo apt install lua5.4   # for the REAPER bridge tests
npx playwright install chromium
npm test            # run the tests headless
npm run test:ui     # open the Playwright UI
npm run typecheck   # type-check the specs and config
```

GitHub Actions runs the type check and tests on every pull request.

### The REAPER side

`native/` is the extension in C++, built with CMake. It uses the [REAPER SDK](https://github.com/justinfrankel/reaper-sdk) and [webview](https://github.com/webview/webview), which shows the page with WebView2 on Windows and WebKitGTK on Linux. After each change the page calls `window.easyMidiSync(payload)` (or `easyMidiNewItem`), and the extension parses the payload and rewrites the linked item through the REAPER API. The page also polls `window.easyMidiTransport(...barLengths)` for REAPER's tempo, time signatures and play position, and its Play button calls `window.easyMidiPlay(start, length)`. On Linux, install `libgtk-3-dev` and `libwebkit2gtk-4.1-dev`, then run `cmake -S native -B build/native && cmake --build build/native`. The tests are `build/native/song_test` and `build/native/transport_test`, and also `xvfb-run build/native/plugin_test` and `xvfb-run build/native/editor_test`, which load the built extension and the real page against a mock REAPER API. `python3 tools/package_reaper.py --extension build/native/reaper_easymidi-x86_64.so` makes the zip. The Build workflow builds and tests both platforms on every pull request. To release, run the Release workflow from the Actions tab and pick `patch`, `minor` or `major`. It bumps the latest `vX.Y.Z` tag by that step (with no tag yet it counts from 0.1.0, so the first `minor` is 0.2.0), sets the version in `index.xml`, the Lua script and CMake, and tags that commit. It then builds and tests both platforms on the tag and publishes the release, and only after that moves main to the release commit, so ReaPack never sees a version whose files aren't published yet. If the build fails on a flaky runner, re-run the failed jobs of that run. If the code needs a fix, delete the tag the run made, fix main, and run Release again with the same step. You can add a note for ReaPack's changelog. Pushing a `v*` tag yourself also publishes a release, but then update the versions first.

`reaper/Easy Midi.lua` is the web interface variant, a port of the extension's REAPER code (`native/src/song.cpp`, `lanes.cpp`, `transport.cpp`) to Lua. In the browser the page defines the same `window.easyMidi*` functions that the extension provides, and each one is a call to the script through REAPER's ExtState, which the web interface exposes at `/_/GET`, `SET` and `DEL/EXTSTATE`: the page writes the argument to `arg1..N` and `call` = `<id> <name> <N>`, and the script answers in `answer`. Instead of the extension calling the page when REAPER's selection changes, the script says so in its transport answer (`"open"`). While it runs the script sets `bridge` to `v2`. The REAPER controls in the header appear only inside the extension or when REAPER serves the page. Inside REAPER the page is installed as `easy_midi.html` with the drum kit beside it as `easy_midi_kit.js`.

`lua tests/bridge_test.lua` checks the script against a mock REAPER API. `tests/reaper-bridge.spec.ts` (see Tests) drives the live sync against a fake extension and against a mock web interface that runs the same script, so it needs Lua 5.4 too.

When you change the extension, the script or the page, bump the versions in `index.xml`, `native/CMakeLists.txt` and `reaper/Easy Midi.lua`, then tag the release, so ReaPack offers the update.

## Assets

See the [drum kit credits](dist/kit/credits.txt), [GPL-2 license](dist/kit/COPYING.txt), [sample rendering script](dist/kit/render.py) and [Noto Music license](dist/NotoMusic-license.txt).
