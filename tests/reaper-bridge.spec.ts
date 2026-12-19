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
declare let lanes: { kind: number; p: number; name: string; velocity?: number }[];
declare let meters: number[][];
declare function showDrumMap(): void;
declare function chooseDrumMap(value: string): void;
declare function followTrack(now?: boolean): Promise<void>;
declare function storeLanes(): Promise<void>;
declare function readLanes(text: string): { name: string }[] | null;
declare function staffY(lane: { kind: number; p: number }): number;
declare function $(id: string): HTMLDialogElement;

type Call = { kind: 'sync' | 'new' | 'open'; payload: string };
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
      // A track with no map shows only the lanes its notes need, never the bass map, offers the
      // presets, and selecting it saves nothing.
      await select(page, '{keys}');
      await expect.poll(() => laneNames(page)).toEqual(['Big kick']);
      await expect(page.getByRole('group', { name: 'Start with' })).toBeVisible();
      await polls(page, 2);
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
      await expect.poll(async () => (await savedFor(page, '{drums}')).length).toBe(88);
      expect((await savedFor(page, '{drums}')).slice(0, 2)).toEqual(['C8', 'B7']);
      expect((await savedFor(page, '{drums}')).at(-1)).toBe('A0');
      expect((await laneNames(page))[0]).toBe('C8');
      // Removing every lane is not a map: the track keeps its lanes.
      await page.getByRole('button', { name: 'Presets' }).click();
      await page.locator('#presetDialog').getByRole('button', { name: 'Empty' }).click();
      await polls(page, 2);
      expect((await savedFor(page, '{drums}'))[0]).toBe('C8');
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

test.describe('following REAPER\'s selection', () => {
  // Two bars of 4/4 and one of 3/4, as the extension's openSelection() sends them.
  const item = ['easymidi 1', 'ppq 3360', 'length 36960', 'meter 0 4 4', 'meter 13440 4 4', 'meter 26880 3 4',
    'note 0 840 9 36 100', 'note 3360 840 9 38 70', 'note 6720 840 9 36 40', 'note 10080 840 9 36 127',
    'note 13440 1000 9 51 100', 'note 26880 1680 9 45 90', 'note 30240 3360 1 64 80', 'skipped 2', 'track {t1}', 'where Drums'].join('|');
  const extension = (opened: string | null, { ready = '', delay = 0 } = {}) => async ({ page }: { page: Page }) => {
    await page.addInitScript(([opened, ready, delay]) => {
      const w = window as unknown as Record<string, unknown> & { calls: Call[]; opened: string | null };
      w.calls = [];
      w.opened = opened as string | null;
      const answer = (kind: Call['kind']) => async (payload: string) => {
        w.calls.push({ kind, payload });
        return `Drums · ${payload.split('|').filter(l => l.startsWith('note ')).length} notes`;
      };
      w.easyMidiSync = answer('sync');
      w.easyMidiNewItem = answer('new');
      w.easyMidiReady = async () => ready;
      w.easyMidiOpenItem = async () => {
        w.calls.push({ kind: 'open', payload: '' });
        await new Promise(r => setTimeout(r, delay as number));
        if (w.opened === null) throw 'Select a MIDI item or a track in REAPER first.';
        return w.opened;
      };
    }, [opened, ready, delay] as const);
    await page.goto('/');
    await expect(status(page)).not.toHaveText('');
  };
  const calls = (page: Page) => page.evaluate(() => (window as unknown as { calls: Call[] }).calls);
  const open = (page: Page) => page.evaluate(() => (window as unknown as { openReaperItem: () => Promise<void> }).openReaperItem());
  // A new editor has no lanes: take the Drums preset before writing with Enter.
  const drumLanes = (page: Page) => page.evaluate('usePreset(0)');
  const payloadNotes = async (page: Page) => (await page.evaluate(() => reaperPayload())).split('|').filter(l => l.startsWith('note '));

  test('loads the bars, meters, lanes and velocities, and edits go to that item', async ({ page }) => {
    await extension(item)({ page });
    await open(page);
    await expect(status(page)).toHaveText('Editing in REAPER: Drums · 7 notes');
    await expect(page.locator('#guide')).toHaveText('From REAPER: 2 notes muted (left as they are), ' +
      '1 note rounded to the nearest note value, 1 note moved to channel 1, 1 note set to the lane, accent or ghost velocity. ' +
      'Your next change writes this into the item.');
    expect(await page.evaluate(() => meters)).toEqual([[4, 4], [4, 4], [3, 4]]);
    const lane = (p: number, kind = 0) => page.evaluate(([p, kind]) => lanes.find(v => v.p === p && v.kind === kind), [p, kind]);
    expect(await lane(45)).toMatchObject({ name: 'Low tom', velocity: 90 });
    expect((await lane(38))!.velocity).toBe(70);
    expect((await lane(36))!.velocity).toBe(100);
    // Bar 1 shows its notes (kick, snare, kick, loud kick).
    await expect(page.locator('.note:not(.ghost)')).toHaveCount(4);
    // Opening writes nothing.
    await page.waitForTimeout(400);
    expect((await calls(page)).map(c => c.kind)).toEqual(['open']);

    // The payload keeps the item's length, its own velocities, and rounded lengths.
    const payload = (await page.evaluate(() => reaperPayload())).split('|');
    for (const want of ['length 36960', 'meter 26880 3 4', 'note 10080 840 9 36 127', 'note 6720 840 9 36 45', 'note 3360 840 9 38 70',
      'note 13440 960 9 51 100', 'note 26880 1680 9 45 90', 'note 30240 3360 0 64 80'])
      expect(payload).toContain(want);

    // An edit rewrites the opened item: a sync, never a new item.
    await page.keyboard.press('ArrowRight');
    await page.keyboard.press('Enter');
    await expect(status(page)).toHaveText('In REAPER: Drums · 8 notes');
    expect((await calls(page)).map(c => c.kind)).toEqual(['open', 'sync']);
    // Undo can't go back past the open, so it never writes the old bars into this item.
    await page.keyboard.press('Backspace');
    await page.keyboard.press('Backspace');
    await expect(status(page)).toHaveText('In REAPER: Drums · 7 notes');
    expect(await noteCount(page)).toBe(7);
  });

  test('a loud note becomes an accent, and keeps it when moved', async ({ page }) => {
    await extension(item)({ page });
    await open(page);
    await page.evaluate(() => (window as unknown as { moveNote: (...a: number[]) => void }).moveNote(
      lanes.findIndex(v => v.p === 36 && !v.kind), 10080, lanes.findIndex(v => v.p === 36 && !v.kind), 11760, 840));
    expect(await payloadNotes(page)).toContain('note 11760 840 9 36 127');
  });

  test('changes not yet written go to the old item first', async ({ page }) => {
    await extension(item)({ page });
    await drumLanes(page);
    await page.keyboard.press('Enter');
    await open(page);
    await expect(status(page)).toHaveText('Editing in REAPER: Drums · 7 notes');
    expect((await calls(page)).map(c => c.kind)).toEqual(['new', 'open']);
  });

  test('an edit while an item opens is never written into it', async ({ page }) => {
    await extension(item, { delay: 400 })({ page });
    const opening = open(page);
    await page.waitForTimeout(50);
    await page.keyboard.press('Enter');
    await opening;
    await page.waitForTimeout(400);
    expect((await calls(page)).map(c => c.kind)).toEqual(['open']);
    await expect(status(page)).toHaveText('Editing in REAPER: Drums · 7 notes');
  });

  test('says when nothing is selected and keeps the bars', async ({ page }) => {
    await extension(null)({ page });
    const before = await page.evaluate(() => reaperPayload());
    await open(page);
    await expect(status(page)).toHaveText('REAPER: Select a MIDI item or a track in REAPER first.');
    await expect(status(page)).toHaveClass(/warn/);
    expect(await page.evaluate(() => reaperPayload())).toBe(before);
  });

  test('opens what is selected when the page starts', async ({ page }) => {
    await extension(item, { ready: 'open' })({ page });
    await expect(status(page)).toHaveText('Editing in REAPER: Drums · 7 notes');
  });

  test('a track without an item gives empty bars, and the first note makes the item', async ({ page }) => {
    await extension(['easymidi 1', 'ppq 3360', 'length 0', 'meter 0 3 4', 'new', 'track {t2}', 'where Bass'].join('|'))({ page });
    await open(page);
    await expect(status(page)).toHaveText('In REAPER: Bass · your first note makes a new item');
    expect(await noteCount(page)).toBe(0);
    expect(await page.evaluate(() => meters)).toEqual([[3, 4]]);
    await drumLanes(page);
    await page.keyboard.press('Enter');
    await expect(status(page)).toHaveText('In REAPER: Drums · 1 notes');
    const sent = await calls(page);
    expect(sent.map(c => c.kind)).toEqual(['open', 'sync']);
    expect(sent[1].payload).toContain('length 10080');
  });

  test('leaving empty bars for a track without writing creates nothing', async ({ page }) => {
    await extension(['easymidi 1', 'ppq 3360', 'length 0', 'meter 0 4 4', 'new', 'track {t2}', 'where Bass'].join('|'))({ page });
    await open(page);
    await page.evaluate(() => { (window as unknown as { opened: string }).opened = 'easymidi 1|ppq 3360|length 13440|meter 0 4 4|note 0 840 9 36 100|skipped 0|where Drums'; });
    await open(page);
    await expect(status(page)).toHaveText('Editing in REAPER: Drums · 1 note');
    expect((await calls(page)).map(c => c.kind)).toEqual(['open', 'open']);
  });

  test('New item after opening an item has its own length', async ({ page }) => {
    await extension('easymidi 1|ppq 3360|length 26880|meter 0 4 4|meter 13440 4 4|note 0 840 9 36 100|skipped 0|where Drums')({ page });
    await open(page);
    expect(await page.evaluate(() => reaperPayload())).toContain('|length 26880|');
    await page.getByRole('button', { name: 'New item' }).click();
    await expect.poll(async () => (await calls(page)).map(c => c.kind)).toEqual(['open', 'new']);
    expect((await calls(page))[1].payload).toContain('|length 13440|'); // its one bar with notes, not the opened two
  });

  test('an item\'s extra pitches are carried lanes, not part of the track\'s lanes', async ({ page }) => {
    await extension(item)({ page });
    await drumLanes(page);
    await open(page);
    const carried = await page.evaluate(() => (lanes as { p: number; kind: number; carried?: boolean }[]).filter(v => v.carried).map(v => v.p));
    expect(carried.sort()).toEqual([45, 64]);
  });

  test('switching between items on two tracks never mixes their lanes', async ({ page }) => {
    // Drums has a saved map; Keys has none. REAPER answers for the track of the item opened.
    const drums = encodeURIComponent(JSON.stringify([{ kind: 0, p: 36, name: 'Kick' }, { kind: 0, p: 38, name: 'Snare' }, { kind: 0, p: 42, name: 'Hat' }]));
    await page.addInitScript(drums => {
      const w = window as unknown as Record<string, unknown>;
      w.trackAnswer = `{drums}\nDrums\n${drums}`;
      w.easyMidiTrack = async () => w.trackAnswer;
    }, drums);
    await extension('easymidi 1|ppq 3360|length 13440|meter 0 4 4|note 0 840 9 36 100|note 3360 840 9 38 100|skipped 0|track {drums}|where Drums')({ page });
    const names = () => page.evaluate(() => (lanes as { name: string }[]).map(l => l.name));
    const openTrack = async (answer: string, item: string) => {
      await page.evaluate(([answer, item]) => { const w = window as unknown as Record<string, unknown>; w.trackAnswer = answer; w.opened = item; }, [answer, item]);
      await open(page);
    };
    const keysItem = 'easymidi 1|ppq 3360|length 13440|meter 0 4 4|note 0 3360 0 60 100|note 3360 3360 0 64 100|skipped 0|track {keys}|where Keys';
    const drumsItem = 'easymidi 1|ppq 3360|length 13440|meter 0 4 4|note 0 840 9 36 100|note 3360 840 9 38 100|skipped 0|track {drums}|where Drums';
    await open(page);
    expect(await names()).toEqual(['Kick', 'Snare', 'Hat']);
    // Keys has no map: only the lanes its notes need, none of the drums', and the presets.
    await openTrack('{keys}\nKeys\n', keysItem);
    expect(await names()).toEqual(['C4', 'E4']);
    await expect(page.getByRole('group', { name: 'Start with' })).toBeVisible();
    await openTrack(`{drums}\nDrums\n${drums}`, drumsItem);
    expect(await names()).toEqual(['Kick', 'Snare', 'Hat']);
    await expect(page.getByRole('group', { name: 'Start with' })).toHaveCount(0);
    await openTrack('{keys}\nKeys\n', keysItem);
    expect(await names()).toEqual(['C4', 'E4']);
    expect(await page.evaluate(() => (song().notes as { p: number }[]).map(n => n.p).sort())).toEqual([60, 64]);
    // Another item on the same track leaves the first item's empty lanes behind.
    await openTrack('{keys}\nKeys\n', keysItem.replace('note 0 3360 0 60 100|note 3360 3360 0 64 100', 'note 0 3360 0 67 100'));
    expect(await names()).toEqual(['G4']);
  });

  test('an item that ends mid-bar keeps its length', async ({ page }) => {
    await extension('easymidi 1|ppq 3360|length 20160|meter 0 4 4|meter 13440 4 4|note 0 840 9 36 100|skipped 0|where Drums')({ page });
    await open(page);
    expect(await page.evaluate(() => reaperPayload())).toContain('|length 20160|');
    await page.keyboard.press('ArrowRight');
    await page.keyboard.press('Enter');
    await expect(status(page)).toHaveText('In REAPER: Drums · 2 notes');
    expect((await calls(page)).at(-1)!.payload).toContain('|length 20160|');
  });

  test('notes are fitted to the bars without overlaps', async ({ page }) => {
    await extension(['easymidi 1', 'ppq 3360', 'length 26880', 'meter 0 4 4', 'meter 13440 4 4',
      'note 13400 300 9 36 100', // 40 ticks early for bar 2: on its first beat
      'note 0 50 0 60 100', 'note 0 900 1 60 100', // the same pitch twice at once: one is left out
      'note 3360 1000 9 42 100', 'note 4200 1000 9 42 100', // too long for the gap to the next hat
      'note 26800 300 9 38 100', // in the last bar, near its end: as late as it fits
      'skipped 0', 'track {t2}', 'where Track 2'].join('|'))({ page });
    await open(page);
    await expect(status(page)).toHaveText('Editing in REAPER: Track 2 · 5 notes');
    await expect(page.locator('#guide')).toContainText('1 note on top of another of the same pitch left out');
    expect((await payloadNotes(page)).sort()).toEqual(['note 0 240 0 60 100', 'note 13440 280 9 36 100',
      'note 26640 240 9 38 100', 'note 3360 840 9 42 100', 'note 4200 960 9 42 100'].sort());
  });

  test('a lane whose notes are all loud takes that velocity, without accents', async ({ page }) => {
    await extension(['easymidi 1', 'ppq 3360', 'length 13440', 'meter 0 4 4', 'note 0 840 9 36 127', 'note 3360 840 9 36 127',
      'skipped 0', 'track {t2}', 'where Track 2'].join('|'))({ page });
    await open(page);
    await expect(status(page)).toHaveText('Editing in REAPER: Track 2 · 2 notes');
    expect(await page.evaluate(() => lanes.find(v => v.p === 36 && !v.kind)!.velocity)).toBe(127);
    expect(await page.evaluate('layers[0].some(h => h.a)')).toBe(false);
    await expect(page.locator('#guide')).toHaveText('');
  });

  test('a change made in REAPER wins over an edit not yet written', async ({ page }) => {
    await extension(item)({ page });
    await open(page);
    // The write fails, so the edit stays unwritten.
    await page.evaluate(() => { (window as unknown as Record<string, unknown>).easyMidiSync = async () => { throw 'busy'; }; });
    await page.keyboard.press('ArrowRight');
    await page.keyboard.press('Enter');
    await expect(status(page)).toHaveText('REAPER: busy');
    await page.evaluate(() => { const w = window as unknown as Record<string, unknown>; w.easyMidiSync = async () => { w.wroteOver = true; throw 'no'; }; });
    await page.evaluate(() => (window as unknown as { openReaperItem: (changed: boolean) => Promise<void> }).openReaperItem(true));
    await expect(status(page)).toHaveText('Editing in REAPER: Drums · 7 notes');
    await expect(page.locator('#guide')).toContainText('the item was changed there, so your last change was not written');
    expect(await page.evaluate('window.wroteOver')).toBeUndefined();
  });

  test('the lanes of the opened item\'s track come with it', async ({ page }) => {
    await page.addInitScript(() => {
      const lanes = encodeURIComponent(JSON.stringify([{ kind: 0, p: 36, name: 'Big kick' }]));
      (window as unknown as Record<string, unknown>).easyMidiTrack = async () => `{t1}\nDrums\n${lanes}`;
    });
    await extension(item)({ page });
    await open(page);
    expect(await page.evaluate('laneTrack')).toBe('{t1}');
    expect(await page.evaluate(() => lanes[0].name)).toBe('Big kick');
  });

  test('a track playing EZdrummer names its notes after EZdrummer\'s map', async ({ page }) => {
    // Saved with General MIDI names; 70 is maracas in General MIDI but a snare in EZdrummer.
    const saved = encodeURIComponent(JSON.stringify([{ kind: 0, p: 36, name: 'Kick' }, { kind: 0, p: 50, name: 'High tom' }, { kind: 0, p: 38, name: 'My snare' }]));
    await page.addInitScript(saved => {
      const w = window as unknown as Record<string, unknown>;
      w.trackAnswer = `{t1}\nDrums\n${saved}\nVSTi: EZdrummer 3 (Toontrack)`;
      w.easyMidiTrack = async () => w.trackAnswer;
    }, saved);
    await extension('easymidi 1|ppq 3360|length 13440|meter 0 4 4|note 0 840 9 36 100|note 840 840 9 70 100|skipped 0|track {t1}|where Drums')({ page });
    await open(page);
    const names = () => page.evaluate(() => (lanes as { p: number; name: string }[]).map(l => l.p + ' ' + l.name));
    // Names you gave stay; the notes' own names follow EZdrummer, on screen only.
    expect(await names()).toEqual(['36 Kick', '50 Crash 1 mute', '38 My snare', '70 Snare']);
    expect(await page.evaluate('lanesChanged')).toBe(false);
    // Its preview plays a snare, and it is drawn where a snare goes on the staff.
    expect(await page.evaluate('gmOf(70)')).toBe(38);
    expect(await page.evaluate(() => staffY({ kind: 0, p: 70 }))).toBe(63);
    // The Drums preset uses EZdrummer's notes: no muted crash where General MIDI has its high tom.
    await page.evaluate(() => { showDrumMap(); $('presetDialog').showModal(); });
    await expect(page.locator('#drumMapInfo')).toHaveText('This track plays EZdrummer 3 (Toontrack), so its drums follow the EZdrummer notes.');
    await page.locator('#presetDialog').getByRole('button', { name: 'Drums · EZdrummer' }).click();
    expect((await names()).slice(0, 8)).toEqual(['49 Crash 1', '51 Ride', '46 Open hat 2', '42 Closed hat', '48 Tom 1', '41 Floor tom 2', '38 Snare', '36 Kick']);
    // Another instrument: General MIDI for new lanes, but names already given stay.
    await page.evaluate(() => { const w = window as unknown as Record<string, unknown>; w.trackAnswer = String(w.trackAnswer).replace('VSTi: EZdrummer 3 (Toontrack)', 'VSTi: ReaSynth (Cockos)'); });
    await page.evaluate(() => followTrack(true));
    expect((await names()).slice(0, 2)).toEqual(['49 Crash 1', '51 Ride']);
    expect(await page.evaluate('gmOf(70)')).toBe(70);
    expect(await page.evaluate('defaultName(0, 50)')).toBe('High tom');
    // The note-only lane named while the EZdrummer track was shown takes the General MIDI name.
    expect((await names()).at(-1)).toBe('70 Maracas');
  });

  test('choosing the drum notes renames the lanes still named after the old map, also in the undo history', async ({ page }) => {
    await page.addInitScript(() => {
      const saved = encodeURIComponent(JSON.stringify([{ kind: 0, p: 70, name: 'Maracas' }, { kind: 0, p: 36, name: 'Boom' }]));
      (window as unknown as Record<string, unknown>).easyMidiTrack = async () => `{t1}\nDrums\n${saved}\nVSTi: Some Drums`;
      (window as unknown as Record<string, unknown>).saved = [];
      (window as unknown as Record<string, unknown>).easyMidiSaveLanes = async (v: string) => { ((window as unknown as Record<string, unknown>).saved as string[]).push(v); };
    });
    await extension(item)({ page });
    await open(page);
    const names = () => page.evaluate(() => (lanes as { name: string; carried?: boolean }[]).filter(v => !v.carried).map(l => l.name));
    expect(await names()).toEqual(['Maracas', 'Boom']);
    await page.getByRole('button', { name: 'Presets' }).click();
    await page.locator('#drumMap').selectOption('ezd');
    expect(await names()).toEqual(['Snare', 'Boom']);
    expect(await page.evaluate('localStorage.getItem("easyMidiDrumMap")')).toBe('ezd');
    await page.locator('#presetDialog').getByRole('button', { name: 'Cancel' }).click();
    await page.evaluate(() => storeLanes());
    expect(decodeURIComponent((await page.evaluate('saved.at(-1)') as string).split(' ')[1])).toContain('"name":"Snare"');
    // An undo of an edit from before keeps the new names.
    await page.keyboard.press('ArrowRight');
    await page.keyboard.press('Enter');
    await page.keyboard.press('Backspace');
    expect(await names()).toEqual(['Snare', 'Boom']);
    // Auto on a track that doesn't play EZdrummer: General MIDI names again, but only by choice.
    await page.evaluate(() => chooseDrumMap('auto'));
    expect(await page.evaluate('localStorage.getItem("easyMidiDrumMap")')).toBe('auto');
    expect(await names()).toEqual(['Maracas', 'Boom']);
    // A saved map with EZdrummer's names keeps them on a track Auto reads as General MIDI.
    expect(await page.evaluate(() => readLanes(encodeURIComponent(JSON.stringify([{ kind: 0, p: 70, name: 'Snare' }])))![0].name)).toBe('Snare');
  });

  test('if the item can\'t be shown, the next change makes a new item instead of overwriting it', async ({ page }) => {
    await extension('easymidi 1|ppq 3360|length 100|where Broken')({ page });
    await open(page);
    await expect(status(page)).toHaveText('Easy Midi could not show that item: REAPER sent no bars.');
    await drumLanes(page);
    await page.keyboard.press('Enter');
    await expect.poll(async () => (await calls(page)).map(c => c.kind)).toEqual(['open', 'new']);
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
