# Easy Midi

A browser-based MIDI step editor for composing drum and pitched parts on one timeline. Export a MIDI file to import into REAPER.

## Try it online

The editor is published to GitHub Pages at [jarkkosky.github.io/reaper-easy-midi](https://jarkkosky.github.io/reaper-easy-midi/) on every push to `main`. The online copy is for trying the editor in a browser. An https page can't talk to REAPER's local web interface, so inside REAPER the editor has to be loaded from REAPER itself.

## Run locally

From the repository root, run `python3 -m http.server 8000 --bind 127.0.0.1 --directory dist` and open [Easy Midi](http://127.0.0.1:8000/). No build step is required.

Click a lane name to select it, choose a note value and rhythm, then press Enter to insert. Drag a note block to move it, or drag its right edge to stretch it to another length. Use R for a rest, the arrow keys to move and Space to loop the bar. Click a lane's MIDI number to edit its mapping.

Export your work before reloading. The editor keeps the composition in memory.

## Tests

End-to-end tests use [Playwright](https://playwright.dev/) with TypeScript and live in `tests/`. They start the same local server automatically.

```sh
npm install
npx playwright install chromium
npm test            # run the tests headless
npm run test:ui     # open the Playwright UI
npm run typecheck   # type-check the specs and config
```

GitHub Actions runs the type check and tests on every pull request.

## Assets

See the [drum kit credits](dist/kit/credits.txt), [GPL-2 license](dist/kit/COPYING.txt), [sample rendering script](dist/kit/render.py) and [Noto Music license](dist/NotoMusic-license.txt).
