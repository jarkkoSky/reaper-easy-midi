import { test, expect, type Page } from '@playwright/test';
import { spawn, type ChildProcess } from 'node:child_process';
import { loadStarter } from './starter';

// Live sync to REAPER: every change is written to one linked MIDI item, both ways the page
// can reach REAPER:
// - inside the native extension, which defines window.easyMidiSync / easyMidiNewItem;
// - in REAPER's web interface, against tests/mock_reaper_server.py, which runs the real
//   Lua script (reaper/Easy Midi.lua) on a mock REAPER API. Needs lua5.4 or lua on PATH.

declare function song(): { notes: unknown[] };
declare function reaperPayload(): string;
declare function change(x: number): void;
declare function duration(i: number): void;
declare function add(rest: boolean): void;
declare let mask: bigint;
declare let lanes: unknown;

type Call = { kind: 'sync' | 'new'; payload: string };
const status = (page: Page) => page.locator('#reaperStatus');
const noteCount = (page: Page) => page.evaluate(() => song().notes.length);

test('the REAPER controls stay hidden outside REAPER', async ({ page }) => {
  // Wait for the page's probe of REAPER's web interface to fail before checking.
  const probe = page.waitForResponse(r => r.url().includes('/_/GET/EXTSTATE/EasyMidi/bridge'));
  await page.goto('/');
  expect((await probe).status()).toBe(404);
  await expect(page.locator('#reaper')).toBeHidden();
});

test.describe('native extension', () => {
  const fakeExtension = (fail = false, delay = 0) => async ({ page }: { page: Page }) => {
    await page.addInitScript(([fail, delay]) => {
      const w = window as unknown as Record<string, unknown> & { calls: Call[] };
      w.calls = [];
      const answer = (kind: Call['kind']) => async (payload: string) => {
        w.calls.push({ kind, payload });
        await new Promise(r => setTimeout(r, delay as number));
        if (fail) throw 'A note is out of range.';
        return `Drums · ${payload.split('|').filter(l => l.startsWith('note ')).length} notes`;
      };
      w.easyMidiSync = answer('sync');
      w.easyMidiNewItem = answer('new');
    }, [fail, delay] as const);
    await page.goto('/');
    await expect(status(page)).toHaveText('Changes go to REAPER');
    await loadStarter(page);
  };
  const calls = (page: Page) => page.evaluate(() => (window as unknown as { calls: Call[] }).calls);

  test.describe('working', () => {
    test.beforeEach(fakeExtension());

    test('writes nothing until something changes', async ({ page }) => {
      await expect(status(page)).toHaveText('Changes go to REAPER');
      await page.waitForTimeout(400);
      expect(await calls(page)).toEqual([]);
    });

    test('every change goes straight to REAPER, quick changes together', async ({ page }) => {
      await expect(status(page)).toHaveText('Changes go to REAPER');
      await page.keyboard.press('Enter');
      await page.keyboard.press('Enter');
      await page.keyboard.press('Enter');
      const want = await noteCount(page);
      await expect(status(page)).toHaveText(`In REAPER: Drums · ${want} notes`);
      const sent = await calls(page);
      expect(sent.length).toBeLessThan(3);
      // The first write of a page session always starts a new item.
      expect(sent[0].kind).toBe('new');
      expect(sent.at(-1)!.payload).toBe(await page.evaluate(() => reaperPayload()));

      // Undo is a change too.
      await page.keyboard.press('Backspace');
      await expect(status(page)).toHaveText(`In REAPER: Drums · ${await noteCount(page)} notes`);
      expect((await calls(page)).at(-1)).toEqual({ kind: 'sync', payload: await page.evaluate(() => reaperPayload()) });
    });

    test('New item writes the current bars into a new item', async ({ page }) => {
      await page.getByRole('button', { name: 'New item' }).click();
      await expect(status(page)).toHaveText(`In REAPER: Drums · ${await noteCount(page)} notes`);
      expect(await calls(page)).toEqual([{ kind: 'new', payload: await page.evaluate(() => reaperPayload()) }]);
    });
  });

  test('looking at an empty bar or changing the tempo writes nothing', async ({ page }) => {
    await fakeExtension()({ page });
    await expect(status(page)).toHaveText('Changes go to REAPER');
    await page.getByRole('button', { name: 'Next bar' }).click();
    await page.locator('#bpm').fill('120');
    await page.locator('#bpm').press('Tab');
    await page.getByRole('button', { name: 'Previous bar' }).click();
    await page.waitForTimeout(400);
    expect(await calls(page)).toEqual([]);
  });

  test('nothing is created while the song has no notes', async ({ page }) => {
    await fakeExtension()({ page });
    await page.getByRole('button', { name: 'Clear bar' }).click();
    await page.waitForTimeout(400);
    expect(await calls(page)).toEqual([]);
    await page.keyboard.press('Enter');
    await expect(status(page)).toHaveText('In REAPER: Drums · 1 notes');
    expect((await calls(page)).map(c => c.kind)).toEqual(['new']);
  });

  test('New item during a slow write still makes a new item', async ({ page }) => {
    await fakeExtension(false, 300)({ page });
    await page.keyboard.press('Enter');
    await expect.poll(async () => (await calls(page)).length).toBe(1);
    await page.getByRole('button', { name: 'New item' }).click();
    await expect.poll(async () => (await calls(page)).map(c => c.kind)).toEqual(['new', 'new']);
    await expect(status(page)).toHaveText(`In REAPER: Drums · ${await noteCount(page)} notes`);
  });

  test('an error from REAPER is shown', async ({ page }) => {
    await fakeExtension(true)({ page });
    await page.keyboard.press('Enter');
    await expect(status(page)).toHaveText('REAPER: A note is out of range.');
    await expect(status(page)).toHaveClass(/warn/);
  });

  test.describe('drum maps per track', () => {
    type Lane = { kind: number; p: number; name: string };
    type Fake = { selected: string; tracks: Record<string, { name: string; lanes: string }>; linked: string; asked: number; saves: number };
    const encode = (lanes: Lane[]) => encodeURIComponent(JSON.stringify(lanes));
    const kit: Lane[] = [{ kind: 0, p: 36, name: 'Big kick' }, { kind: 0, p: 40, name: 'Rim snare' }];
    const bass: Lane[] = [{ kind: 1, p: 40, name: 'Low E' }];
    // A REAPER with three tracks, two with a saved map.
    const fakeTracks = async ({ page }: { page: Page }) => {
      await page.addInitScript(([kit, bass]) => {
        const w = window as unknown as Record<string, unknown> & { calls: Call[]; fake: Fake };
        w.calls = [];
        w.fake = { selected: (w.startSelected as string | undefined) ?? '{drums}', linked: '', asked: 0, saves: 0, tracks: { '{drums}': { name: 'Drums', lanes: kit }, '{bass}': { name: 'Bass', lanes: bass }, '{keys}': { name: 'Keys', lanes: '' } } };
        const write = (kind: Call['kind']) => async (payload: string) => {
          w.calls.push({ kind, payload });
          if (kind === 'new' || !w.fake.linked) w.fake.linked = w.fake.selected;
          return `${w.fake.tracks[w.fake.linked].name} · ${payload.split('|').filter(l => l.startsWith('note ')).length} notes`;
        };
        w.easyMidiSync = write('sync');
        w.easyMidiNewItem = write('new');
        w.easyMidiTrack = async () => {
          w.fake.asked++;
          const t = w.fake.tracks[w.fake.selected];
          return t ? `${w.fake.selected}\n${t.name}\n${t.lanes}` : '';
        };
        w.easyMidiSaveLanes = async (request: string) => {
          const [guid, lanes] = request.split(' ');
          w.fake.saves++;
          w.fake.tracks[guid].lanes = lanes;
          return null;
        };
      }, [encode(kit), encode(bass)] as const);
      await page.goto('/');
    };
    const laneNames = (page: Page) => page.evaluate(() => (lanes as Lane[]).map(l => l.name));
    const pitches = (page: Page) => page.evaluate(() => (song().notes as { p: number; ch: number }[]).map(n => n.ch + ':' + n.p).sort());
    const select = (page: Page, guid: string) => page.evaluate(g => { (window as unknown as { fake: Fake }).fake.selected = g; }, guid);
    const fake = (page: Page) => page.evaluate(() => (window as unknown as { fake: Fake }).fake);
    const savedFor = async (page: Page, guid: string) => {
      const text = (await fake(page)).tracks[guid].lanes;
      return text ? (JSON.parse(decodeURIComponent(text)) as Lane[]).map(l => l.name) : [];
    };
    const polls = async (page: Page, n: number) => {
      const asked = (await fake(page)).asked;
      await expect.poll(async () => (await fake(page)).asked).toBeGreaterThanOrEqual(asked + n);
    };
    const rename = async (page: Page, lane: number, name: string) => {
      await page.locator('.lane .mapping').nth(lane).click();
      await page.locator('#laneName').fill(name);
      await page.getByRole('button', { name: 'Save' }).click();
    };

    test('the selected track\'s lanes come back, without writing or losing notes', async ({ page }) => {
      await fakeTracks({ page });
      await expect(status(page)).toHaveText('Lanes of Drums');
      expect(await laneNames(page)).toEqual(['Big kick', 'Rim snare']);
      await page.waitForTimeout(300);
      expect(await calls(page)).toEqual([]);
      await page.keyboard.press('Enter'); // Big kick
      await expect(status(page)).toHaveText('In REAPER: Drums · 1 notes');
      // A lane with notes that the next map lacks stays after it, so the note keeps its sound.
      await select(page, '{bass}');
      await expect.poll(() => laneNames(page)).toEqual(['Low E', 'Big kick']);
      expect(await pitches(page)).toEqual(['9:36']);
      await polls(page, 2);
      expect((await calls(page)).length).toBe(1);
      expect((await fake(page)).saves).toBe(0);
    });

    test('the lanes follow the selected track, also after writing', async ({ page }) => {
      await fakeTracks({ page });
      await expect(status(page)).toHaveText('Lanes of Drums');
      await page.keyboard.press('Enter');
      await expect(status(page)).toHaveText(/^In REAPER: Drums · /);
      await select(page, '{bass}');
      await expect.poll(async () => (await laneNames(page))[0]).toBe('Low E');
      // A track with no map keeps what is on screen, and selecting it saves nothing.
      await select(page, '{keys}');
      await polls(page, 2);
      expect((await laneNames(page))[0]).toBe('Low E');
      expect((await fake(page)).saves).toBe(0);
      await select(page, '{drums}');
      await expect.poll(async () => (await laneNames(page))[0]).toBe('Big kick');
      expect(await savedFor(page, '{drums}')).toEqual(['Big kick', 'Rim snare']);
    });

    test('a renamed lane is saved with its track only, without writing the item', async ({ page }) => {
      await fakeTracks({ page });
      await expect(status(page)).toHaveText('Lanes of Drums');
      await page.keyboard.press('Enter');
      await expect(status(page)).toHaveText(/^In REAPER: Drums · /);
      const written = (await calls(page)).length;
      await rename(page, 0, 'Kick in');
      await expect.poll(() => savedFor(page, '{drums}')).toContain('Kick in');
      // Leaving the track right after an edit still saves it there first.
      await rename(page, 1, 'Rim');
      await select(page, '{bass}');
      await expect.poll(async () => (await laneNames(page))[0]).toBe('Low E');
      expect((await savedFor(page, '{drums}')).slice(0, 2)).toEqual(['Kick in', 'Rim']);
      expect(await savedFor(page, '{bass}')).toEqual(['Low E']);
      await page.waitForTimeout(300);
      expect((await calls(page)).length).toBe(written);
    });

    test('the first write shows the selected track\'s lanes; writing notes saves no map', async ({ page }) => {
      await fakeTracks({ page });
      await expect(status(page)).toHaveText('Lanes of Drums');
      // Select the bass track and edit at once, before the next poll.
      await select(page, '{bass}');
      await page.keyboard.press('Enter');
      await expect(status(page)).toHaveText(/^In REAPER: Bass · /);
      expect((await laneNames(page))[0]).toBe('Low E');
      await select(page, '{keys}');
      await polls(page, 1);
      await page.getByRole('button', { name: 'New item' }).click();
      await expect(status(page)).toHaveText(/^In REAPER: Keys · /);
      await polls(page, 2);
      expect((await fake(page)).saves).toBe(0);
      // Changing a lane on it does.
      await rename(page, 0, 'E string');
      await expect.poll(() => savedFor(page, '{keys}')).toContain('E string');
    });

    test('undoing a note edit after switching tracks saves nothing', async ({ page }) => {
      await fakeTracks({ page });
      await expect(status(page)).toHaveText('Lanes of Drums');
      // A Crash note on the drums, then the bar cleared: an undo step has a lane Bass lacks.
      await page.evaluate(() => { (lanes as Lane[]).push({ kind: 0, p: 49, name: 'Crash' }); mask = 1n << BigInt((lanes as Lane[]).length - 1); });
      await page.keyboard.press('Enter');
      await page.getByRole('button', { name: 'Clear bar' }).click();
      await select(page, '{bass}');
      await expect.poll(async () => (await laneNames(page))[0]).toBe('Low E');
      expect(await laneNames(page)).not.toContain('Crash');
      await page.keyboard.press('Backspace');
      await expect.poll(() => laneNames(page)).toContain('Crash');
      await polls(page, 2);
      expect((await fake(page)).saves).toBe(0);
      // Undoing a lane change does save.
      await rename(page, 0, 'Low E2');
      await expect.poll(async () => (await savedFor(page, '{bass}'))[0]).toBe('Low E2');
      await page.keyboard.press('Backspace');
      await expect.poll(async () => (await savedFor(page, '{bass}'))[0]).toBe('Low E');
    });

    test('lanes set up with no track selected go to the first track; no lanes saves nothing', async ({ page }) => {
      await page.addInitScript(() => { (window as unknown as { startSelected: string }).startSelected = '{none}'; });
      await fakeTracks({ page });
      await page.getByRole('button', { name: 'Keyboard' }).click();
      await polls(page, 1);
      await select(page, '{drums}');
      await expect.poll(() => savedFor(page, '{drums}')).toEqual(['C5', 'B4', 'A4', 'G4', 'F4', 'E4', 'D4', 'C4']);
      expect((await laneNames(page))[0]).toBe('C5');
      // Removing every lane is not a map: the track keeps its lanes.
      await page.getByRole('button', { name: 'Presets' }).click();
      await page.locator('#presetDialog').getByRole('button', { name: 'Empty' }).click();
      await polls(page, 2);
      expect((await savedFor(page, '{drums}'))[0]).toBe('C5');
    });

    test('the same lanes from another track are marked as carried, so they stay out of this map', async ({ page }) => {
      await fakeTracks({ page });
      await expect(status(page)).toHaveText('Lanes of Drums');
      await page.evaluate(m => { (window as unknown as { fake: Fake }).fake.tracks['{kick}'] = { name: 'Kick', lanes: m }; }, encode([kit[0]]));
      await page.keyboard.press('1');
      await page.keyboard.press('2');
      await page.keyboard.press('Enter'); // Rim snare only
      await select(page, '{kick}');
      await polls(page, 2);
      expect(await laneNames(page)).toEqual(['Big kick', 'Rim snare']);
      await rename(page, 0, 'Kick2');
      await expect.poll(() => savedFor(page, '{kick}')).toEqual(['Kick2']);
    });

    test('switching tracks keeps accents and ghost notes', async ({ page }) => {
      await fakeTracks({ page });
      await expect(status(page)).toHaveText('Lanes of Drums');
      await page.keyboard.press('a');
      await page.keyboard.press('Enter'); // an accented Big kick
      await page.keyboard.press('g');
      await page.keyboard.press('2');
      await page.keyboard.press('1');
      await page.keyboard.press('Enter'); // a ghost Rim snare
      const vel = () => page.evaluate(() => (song().notes as { p: number; vel: number }[]).map(n => n.p + ':' + n.vel).sort());
      const before = await vel();
      expect(before).toEqual(['36:127', '40:45']);
      await select(page, '{bass}');
      await expect.poll(() => laneNames(page)).toEqual(['Low E', 'Big kick', 'Rim snare']);
      expect(await vel()).toEqual(before);
    });

    test('lanes kept only for their notes are not saved into the next track\'s map', async ({ page }) => {
      await fakeTracks({ page });
      await expect(status(page)).toHaveText('Lanes of Drums');
      await page.keyboard.press('Enter'); // Big kick
      await select(page, '{bass}');
      await expect.poll(() => laneNames(page)).toEqual(['Low E', 'Big kick']);
      await rename(page, 0, 'E1');
      await expect.poll(() => savedFor(page, '{bass}')).toEqual(['E1']);
      // Renaming a carried lane makes it part of this track's map.
      await rename(page, 1, 'Kick');
      await expect.poll(() => savedFor(page, '{bass}')).toEqual(['E1', 'Kick']);
    });

    test('undoing a lane change from the previous track saves nothing here', async ({ page }) => {
      await fakeTracks({ page });
      await expect(status(page)).toHaveText('Lanes of Drums');
      await rename(page, 0, 'Kick in');
      await expect.poll(async () => (await savedFor(page, '{drums}'))[0]).toBe('Kick in');
      const saves = (await fake(page)).saves;
      await select(page, '{bass}');
      await expect.poll(async () => (await laneNames(page))[0]).toBe('Low E');
      await page.keyboard.press('Backspace');
      await polls(page, 2);
      expect((await fake(page)).saves).toBe(saves);
      expect(await savedFor(page, '{bass}')).toEqual(['Low E']);
    });

    test('undo after switching tracks keeps the new track\'s lanes', async ({ page }) => {
      await fakeTracks({ page });
      await expect(status(page)).toHaveText('Lanes of Drums');
      await page.keyboard.press('Enter');
      await page.keyboard.press('Enter');
      await select(page, '{bass}');
      await expect.poll(async () => (await laneNames(page))[0]).toBe('Low E');
      const notes = await noteCount(page);
      await page.keyboard.press('Backspace');
      await expect.poll(() => noteCount(page)).toBe(notes - 1);
      expect((await laneNames(page))[0]).toBe('Low E');
      await polls(page, 2);
      expect(await savedFor(page, '{bass}')).toEqual(['Low E']);
      expect(await savedFor(page, '{drums}')).toEqual(['Big kick', 'Rim snare']);
    });
  });
});

test.describe('REAPER web interface', () => {
  test.describe.configure({ mode: 'serial' });
  let port = 0;
  let server: ChildProcess;
  test.beforeAll(async () => {
    port = 8731 + test.info().parallelIndex; // one server per worker, so repeats can run in parallel
    // Wait for the server to say it listens: polling a closed port with fetch has made Node's
    // HTTP client throw an uncaught "assert(!this.paused)" here.
    server = spawn('python3', ['tests/mock_reaper_server.py', String(port)], { stdio: ['ignore', 'pipe', 'inherit'] });
    const ready = await new Promise<boolean>(done => {
      server.stdout!.on('data', (chunk: Buffer) => { if (chunk.toString().includes('ready')) done(true); });
      server.on('exit', () => done(false));
      setTimeout(() => done(false), 5000);
    });
    if (ready) return;
    throw new Error(`mock REAPER server did not start on port ${port}`);
  });
  test.afterAll(async () => {
    if (server.exitCode !== null) return;
    const gone = new Promise(r => server.once('exit', r));
    server.kill();
    await gone;
  });
  const items = async () => (await (await fetch(`http://127.0.0.1:${port}/items`)).json()) as number[][][];

  test('changes update one item; New item starts another', async ({ page }) => {
    await page.goto(`http://127.0.0.1:${port}/easy_midi.html`);
    await loadStarter(page);
    // acousticKit is a top-level const of kit.js, loaded from the flat file name.
    expect(await page.evaluate('typeof acousticKit')).toBe('object');
    await expect(status(page)).toHaveText('Changes go to REAPER');
    expect(await items()).toEqual([]);

    await page.keyboard.press('Enter');
    let want = await noteCount(page);
    await expect(status(page)).toHaveText(`In REAPER: Easy Midi · ${want} notes`);
    let all = await items();
    expect(all).toHaveLength(1);
    expect(all[0]).toHaveLength(want);
    // The starter bar's 3360-tick eighth notes become 480 ticks in the 960 PPQ take.
    expect(all[0][0][0]).toBe(0);
    expect(all[0].some(n => n[0] === 480)).toBe(true);

    await page.keyboard.press('Backspace');
    want = await noteCount(page);
    await expect(status(page)).toHaveText(`In REAPER: Easy Midi · ${want} notes`);
    all = await items();
    expect(all).toHaveLength(1);
    expect(all[0]).toHaveLength(want);

    await page.getByRole('button', { name: 'New item' }).click();
    await expect.poll(async () => (await items()).length).toBe(2);
    expect((await items())[1]).toHaveLength(want);
  });

  test('a long pattern goes over in several parts', async ({ page }) => {
    await page.goto(`http://127.0.0.1:${port}/easy_midi.html`);
    await loadStarter(page);
    await expect(status(page)).toHaveText('Changes go to REAPER');
    await page.evaluate(() => {
      for (let b = 0; b < 8; b++) {
        if (b) change(1);
        for (let s = 0; s < 16; s++) { mask = 7n; duration(4); add(false); }
      }
    });
    const want = await noteCount(page);
    expect(await page.evaluate(() => reaperPayload().match(/.{1,900}/g)!.length)).toBeGreaterThan(1);
    await expect(status(page)).toHaveText(`In REAPER: Easy Midi · ${want} notes`, { timeout: 10000 });
    // A new page session wrote a new item rather than over the last test's item.
    expect(await items()).toHaveLength(3);
    expect((await items())[2]).toHaveLength(want);
  });

  test('after a request went unanswered, the next one makes a new item only if needed', async ({ page }) => {
    await page.goto(`http://127.0.0.1:${port}/easy_midi.html`);
    await loadStarter(page);
    await page.keyboard.press('Enter');
    await expect(status(page)).toHaveText(/^In REAPER: /);
    expect(await items()).toHaveLength(4);
    // Pretend the first request timed out and was replaced before the script read it.
    await page.evaluate('lateIds = ["lost"]');
    await page.keyboard.press('Backspace');
    await expect.poll(async () => (await items()).length).toBe(5);
    expect(await page.evaluate('lateIds.length')).toBe(0);
    await page.keyboard.press('Enter');
    await expect.poll(async () => (await items())[4].length).toBe(await noteCount(page));
    expect(await items()).toHaveLength(5);
  });
});
