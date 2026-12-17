# Easy Midi

A MIDI step editor for composing drum and pitched parts on one timeline. It runs inside REAPER through REAPER's web interface and inserts what you write as a MIDI item. The same page also runs in a plain browser for development.

## Install in REAPER

Easy Midi has two parts. The `Easy Midi` action talks to REAPER, and the editor page is served by REAPER's built-in web interface.

1. In REAPER, open Preferences › Control/OSC/web, click Add, choose **Web browser interface** and keep port 8080. Use the same port if you already have one.
2. Install with [ReaPack](https://reapack.com): Extensions › ReaPack › Import repositories, paste `https://github.com/jarkkoSky/reaper-easy-midi/raw/main/index.xml`, then install **Easy Midi** from Browse packages.
   Without ReaPack, run `python3 tools/package_reaper.py` and unzip `build/easy-midi-reaper.zip` into the folder that Options › Show REAPER resource path opens. Then load `Scripts/Easy Midi/Easy Midi.lua` from the Actions list with New action › Load ReaScript.
3. Run the **Easy Midi** action. It opens the editor in your browser and keeps running until you run it again.

Select a track and place the edit cursor, then click **Send to REAPER**. All bars go in as one MIDI item, drums on channel 10 and pitched notes on channel 1. With no track selected, Easy Midi adds a track. Notes follow the project's tempo map, so the editor's BPM only affects its own playback.

## Develop

## Run locally

From the repository root, run `python3 -m http.server 8000 --bind 127.0.0.1 --directory dist` and open [Easy Midi](http://127.0.0.1:8000/). No build step is required.

Click a lane name to select it, choose a note value and rhythm, then press Enter to insert. Drag a note block to move it, or drag its right edge to stretch it to another length. Use R for a rest, the arrow keys to move and Space to loop the bar. Click a lane's MIDI number to edit its mapping.

Export your work before reloading. The editor keeps the composition in memory.

`reaper/Easy Midi.lua` is the REAPER side. The page and the script exchange the song through REAPER's ExtState, which the web interface exposes at `/_/GET/EXTSTATE` and `/_/SET/EXTSTATE`. The **Send to REAPER** button appears only when the page is served by REAPER. Inside REAPER the page is installed as `easy_midi.html` with the drum kit beside it as `easy_midi_kit.js`.

Tests need Lua 5.4, Python 3, Node and Playwright. `lua tests/bridge_test.lua` checks the script against a mock REAPER API. `node tests/e2e.js` drives the page against a mock web interface that runs the same script.

When you change the script or the page, bump the version in `reaper/Easy Midi.lua` and in `index.xml` so ReaPack offers the update.

## Assets

See the [drum kit credits](dist/kit/credits.txt), [GPL-2 license](dist/kit/COPYING.txt), [sample rendering script](dist/kit/render.py) and [Noto Music license](dist/NotoMusic-license.txt).
