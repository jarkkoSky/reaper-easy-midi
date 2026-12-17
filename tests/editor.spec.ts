import { test, expect, type Page } from '@playwright/test';
import { loadStarter } from './starter';

type Note = { start: number; n: number; lanes: number[] };

// Globals defined by the editor's inline script (dist/index.html).
declare function notes(): { start: number; n: number; b: bigint }[];
declare function which(b: bigint): number[];
declare const meters: [number, number][];
declare const idx: number;
declare const master: GainNode;

// The editor keeps its state in top-level script variables. This reads the
// current bar's notes as plain numbers: { start, n (ticks), lanes: [ids] }.
const barNotes = (page: Page): Promise<Note[]> =>
  page.evaluate(() =>
    notes().map(v => ({ start: v.start, n: v.n, lanes: which(v.b) }))
  );

const tracks = (page: Page) => page.locator('.track[data-lane]');
const track = (page: Page, lane: number) => page.locator(`.track[data-lane="${lane}"]`);

test.beforeEach(async ({ page }) => {
  await page.goto('/');
  await expect(page).toHaveTitle(/Easy Midi/);
  await loadStarter(page);
});

test('loads the default kit and starter groove', async ({ page }) => {
  await expect(tracks(page)).toHaveCount(16);
  await expect(page.locator('.laneName').first()).toContainText(/\S/);
  // The starter bar is six eighth notes (beat = 3360 ticks per quarter).
  const lanes = [[3, 7], [3], [3, 6], [3], [3, 7], [3]];
  expect(await barNotes(page)).toEqual(lanes.map((l, i) => ({ start: i * 1680, n: 1680, lanes: l })));
});

test('Enter inserts the selected lane, Backspace undoes it', async ({ page }) => {
  await page.getByRole('button', { name: 'Clear bar' }).click();
  expect(await barNotes(page)).toEqual([]);

  // Lane 4 is selected by default; select lane 1 as well.
  await page.keyboard.press('1');
  await page.keyboard.press('Enter');
  expect(await barNotes(page)).toEqual([{ start: 0, n: 1680, lanes: [0, 3] }]);

  // R writes a rest and advances, the next insert lands after it.
  await page.keyboard.press('r');
  await page.keyboard.press('Enter');
  expect(await barNotes(page)).toEqual([
    { start: 0, n: 1680, lanes: [0, 3] },
    { start: 3360, n: 1680, lanes: [0, 3] },
  ]);
  await expect(track(page, 0).locator('.note:not(.ghost)')).toHaveCount(2);

  await page.keyboard.press('Backspace');
  expect(await barNotes(page)).toEqual([{ start: 0, n: 1680, lanes: [0, 3] }]);
});

test('duration buttons change the inserted length', async ({ page }) => {
  await page.getByRole('button', { name: 'Clear bar' }).click();
  await page.getByTitle('Quarter', { exact: true }).click();
  await page.keyboard.press('Enter');
  expect(await barNotes(page)).toEqual([{ start: 0, n: 3360, lanes: [3] }]);
});

test('clicking a note removes it', async ({ page }) => {
  const before = await barNotes(page);
  const note = page.locator('.note:not(.ghost)').first();
  await note.click({ position: { x: 4, y: 10 } });
  const after = await barNotes(page);
  const count = (list: Note[]) => list.reduce((s, v) => s + v.lanes.length, 0);
  expect(count(after)).toBe(count(before) - 1);
});

test('dragging a note moves it to another lane and time', async ({ page }) => {
  await page.getByRole('button', { name: 'Clear bar' }).click();
  await page.keyboard.press('Enter'); // lane 4 at tick 0
  const note = track(page, 3).locator('.note:not(.ghost)');
  await expect(note).toHaveCount(1);

  const from = await note.boundingBox();
  const target = await track(page, 4).boundingBox();
  if (!from || !target) throw new Error('missing layout');
  const quarter = target.width / 4; // 4/4 bar
  await page.mouse.move(from.x + 6, from.y + from.height / 2);
  await page.mouse.down();
  await page.mouse.move(from.x + 6 + quarter / 2, target.y + target.height / 2, { steps: 5 });
  await page.mouse.move(from.x + 6 + quarter, target.y + target.height / 2, { steps: 5 });
  await page.mouse.up();

  expect(await barNotes(page)).toEqual([{ start: 3360, n: 1680, lanes: [4] }]);
});

test('dragging a note edge stretches it', async ({ page }) => {
  await page.getByRole('button', { name: 'Clear bar' }).click();
  await page.keyboard.press('Enter'); // eighth note on lane 4
  const grip = track(page, 3).locator('.note:not(.ghost) .grip');
  const box = await grip.boundingBox();
  const row = await track(page, 3).boundingBox();
  if (!box || !row) throw new Error('missing layout');
  const eighth = row.width / 8;
  const y = box.y + box.height / 2;
  await page.mouse.move(box.x + box.width / 2, y);
  await page.mouse.down();
  await page.mouse.move(box.x + box.width / 2 + eighth / 2, y, { steps: 5 });
  await page.mouse.move(box.x + box.width / 2 + eighth, y, { steps: 5 });
  await page.mouse.up();

  expect(await barNotes(page)).toEqual([{ start: 0, n: 3360, lanes: [3] }]);
});

test('adds a pitched lane through the dialog', async ({ page }) => {
  await page.getByRole('button', { name: '＋ Add lane' }).click();
  const dialog = page.locator('#laneDialog');
  await expect(dialog).toBeVisible();
  await dialog.getByLabel('Sound').selectOption('1');
  await dialog.getByLabel('MIDI note').selectOption('74');
  await dialog.getByLabel('Lane name').fill('Lead');
  await dialog.getByRole('button', { name: 'Add lane' }).click();
  await expect(dialog).toBeHidden();
  await expect(tracks(page)).toHaveCount(17);
  await expect(page.locator('.laneName', { hasText: 'Lead' })).toHaveAttribute('aria-pressed', 'true');
});

test('rejects a lane that reuses a MIDI note on the same channel', async ({ page }) => {
  await page.getByRole('button', { name: '＋ Add lane' }).click();
  const dialog = page.locator('#laneDialog');
  await dialog.getByLabel('Sound').selectOption('1');
  await dialog.getByLabel('MIDI note').selectOption('60');
  await dialog.getByRole('button', { name: 'Add lane' }).click();
  await expect(dialog.locator('#problem')).toContainText('MIDI 60 is already assigned');
  await expect(tracks(page)).toHaveCount(16);
});

test('changes the time signature', async ({ page }) => {
  await page.getByLabel('Time signature numerator').selectOption('3');
  await expect(page.locator('.ruler .beat')).toHaveCount(3);
  expect(await page.evaluate(() => meters[idx])).toEqual([3, 4]);
});

test('exports a valid MIDI file', async ({ page }) => {
  const downloadPromise = page.waitForEvent('download');
  await page.getByRole('button', { name: 'Export MIDI' }).click();
  const download = await downloadPromise;
  expect(download.suggestedFilename()).toBe('Easy-Midi.mid');

  const stream = await download.createReadStream();
  const chunks: Buffer[] = [];
  for await (const chunk of stream) chunks.push(chunk);
  const bytes = Buffer.concat(chunks);

  expect(bytes.subarray(0, 4).toString('ascii')).toBe('MThd');
  expect(bytes.readUInt32BE(4)).toBe(6); // header length
  expect(bytes.readUInt16BE(8)).toBe(0); // format 0
  expect(bytes.readUInt16BE(10)).toBe(1); // one track
  expect(bytes.readUInt16BE(12)).toBe(3360); // ticks per quarter
  expect(bytes.subarray(14, 18).toString('ascii')).toBe('MTrk');
  expect(bytes.readUInt32BE(18)).toBe(bytes.length - 22);
  // Ends with the end-of-track meta event.
  expect([...bytes.subarray(-3)]).toEqual([0xff, 0x2f, 0x00]);
  // The starter hi-hat (lane 4, MIDI 42) as a full note-on on the drum channel.
  expect(bytes.indexOf(Buffer.from([0x99, 42, 100]))).toBeGreaterThan(0);
});

test('rhythm icon buttons switch between straight, dotted and tuplets', async ({ page }) => {
  const rhythm = page.getByRole('group', { name: 'Rhythm' });
  const straight = rhythm.getByRole('button', { name: 'Straight' });
  const dotted = rhythm.getByRole('button', { name: 'Dotted', exact: true });
  const triplet = rhythm.getByRole('button', { name: 'Triplet' });
  await expect(rhythm.getByRole('button')).toHaveCount(6);
  await expect(straight).toHaveAttribute('aria-pressed', 'true');

  // Default note value is an eighth (1680 ticks); dotted makes it 2520.
  await page.getByRole('button', { name: 'Clear bar' }).click();
  await dotted.click();
  await expect(dotted).toHaveAttribute('aria-pressed', 'true');
  await expect(page.locator('#lengths .on circle.dot')).toHaveCount(1);
  await page.keyboard.press('Enter');
  expect((await barNotes(page))[0].n).toBe(2520);

  // Triplet eighth is 1120 ticks, and the duration buttons show the tuplet number.
  await triplet.click();
  await expect(page.locator('#lengths .on sup')).toHaveText('3');
  await page.keyboard.press('Enter');
  expect((await barNotes(page))[1].n).toBe(1120);

  // Clicking the active rhythm returns to straight, like its shortcut.
  await triplet.click();
  await expect(straight).toHaveAttribute('aria-pressed', 'true');
});

test('a focused rhythm button responds to Enter and keeps focus', async ({ page }) => {
  const dotted = page.getByRole('group', { name: 'Rhythm' }).getByRole('button', { name: 'Dotted', exact: true });
  const before = (await barNotes(page)).length;
  await dotted.focus();
  await page.keyboard.press('Enter');
  await expect(dotted).toHaveAttribute('aria-pressed', 'true');
  await expect(dotted).toBeFocused();
  expect((await barNotes(page)).length).toBe(before);
});

test('volume slider and mute set playback level without touching velocity', async ({ page }) => {
  const slider = page.getByRole('slider', { name: 'Playback volume' });
  const mute = page.locator('#mute');
  await expect(slider).toHaveValue('80');
  await expect(mute).toHaveAttribute('aria-pressed', 'false');

  // Start playback so the master gain node exists.
  await page.keyboard.press(' ');
  const level = () => page.evaluate(() => master.gain.value);

  await slider.fill('50');
  await slider.blur();
  await expect.poll(level).toBeCloseTo(0.25, 2);

  await page.keyboard.press('v');
  await expect(mute).toHaveAttribute('aria-pressed', 'true');
  await expect(slider).toHaveAttribute('aria-valuetext', 'Muted');
  await expect.poll(level).toBeLessThan(0.001);

  await mute.click();
  await expect(mute).toHaveAttribute('aria-pressed', 'false');
  await expect.poll(level).toBeCloseTo(0.25, 2);

  // Moving the slider while muted unmutes.
  await page.keyboard.press('v');
  await slider.fill('100');
  await slider.blur();
  await expect(mute).toHaveAttribute('aria-pressed', 'false');
  await expect.poll(level).toBeCloseTo(1, 2);

  // Focused, the mute button answers Space and Enter instead of the editor shortcuts.
  await mute.focus();
  await page.keyboard.press(' ');
  await expect(mute).toHaveAttribute('aria-pressed', 'true');
  await page.keyboard.press('Enter');
  await expect(mute).toHaveAttribute('aria-pressed', 'false');

  // The volume survives a reload; mute starts off again.
  await slider.fill('30');
  await page.keyboard.press('v');
  await page.reload();
  await expect(slider).toHaveValue('30');
  await expect(mute).toHaveAttribute('aria-pressed', 'false');
});

// Per-note dynamics: velocities of the current song as sent to REAPER and MIDI export.
declare function seek(t: number): void;
declare function reaperPayload(): string;
declare function song(): { notes: { at: number; p: number; vel: number }[] };
const velocities = (page: Page) =>
  page.evaluate(() => song().notes.map(v => ({ at: v.at, p: v.p, vel: v.vel })));

test.describe('layout', () => {
  // Elements that would show a vertical scroll bar: they overflow vertically and don't hide the bar.
  // (Headless Chromium never draws scroll bars, so their width can't be measured.)
  const verticalBars = (page: Page) =>
    page.evaluate(() => {
      const out: string[] = [];
      const root = document.documentElement;
      const shows = (e: Element) => getComputedStyle(e).scrollbarWidth !== 'none';
      if (root.scrollHeight > innerHeight && shows(root)) out.push('page');
      for (const e of document.querySelectorAll<HTMLElement>('body *')) {
        const style = getComputedStyle(e);
        if (/auto|scroll/.test(style.overflowY) && e.scrollHeight > e.clientHeight + 1 && shows(e)) out.push(e.id || e.className);
      }
      return out;
    });

  for (const [width, height, panel] of [[1280, 800, 'Notation'], [1000, 500, 'Event list'], [800, 400, 'Velocity']] as const) {
    test(`no vertical scroll bars at ${width}x${height} with ${panel}`, async ({ page }) => {
      await page.setViewportSize({ width, height });
      await page.getByRole('button', { name: panel }).click();
      await page.getByRole('button', { name: '＋ Add lane' }).click();
      await page.locator('#apply').click(); // a 17th lane: more than fit at the smaller sizes
      await expect(tracks(page)).toHaveCount(17);
      expect(await verticalBars(page)).toEqual([]);
      // The last lane can still be reached (with the wheel; the bar is only hidden).
      await track(page, 16).scrollIntoViewIfNeeded();
      await expect(track(page, 16)).toBeInViewport();
      // The transport stays in the window.
      const transport = await page.locator('.transport').boundingBox();
      expect(transport!.y + transport!.height).toBeLessThanOrEqual(height + 1);
    });
  }

  test('the lanes fill the room above the panel', async ({ page }) => {
    await page.setViewportSize({ width: 1400, height: 1000 });
    const box = (q: string) => page.locator(q).first().boundingBox();
    const [lanes, dock, row] = [await box('#tracks'), await box('.dock'), await box('.track')];
    expect(Math.abs(lanes!.y + lanes!.height - dock!.y)).toBeLessThan(1);
    expect(row!.height).toBeGreaterThan(28); // 16 lanes share the room, so rows grow past --minrow (22px) to --row (32px)
    // The page fits the window: no page scrolling.
    expect(await page.evaluate(() => document.documentElement.scrollHeight)).toBeLessThanOrEqual(1000);
  });
});

test.describe('velocity and accents', () => {
  test.beforeEach(async ({ page }) => {
    await page.getByRole('button', { name: 'Clear bar' }).click();
  });

  test('A and G write accents and ghost notes, pressing again returns to normal', async ({ page }) => {
    const dynamics = page.getByRole('group', { name: 'Dynamics' });
    await page.keyboard.press('a');
    await expect(dynamics.getByRole('button', { name: 'Accent' })).toHaveAttribute('aria-pressed', 'true');
    await page.keyboard.press('Enter');
    await page.keyboard.press('g');
    await expect(dynamics.getByRole('button', { name: 'Ghost note' })).toHaveAttribute('aria-pressed', 'true');
    await page.keyboard.press('Enter');
    await page.keyboard.press('g');
    await expect(dynamics.getByRole('button', { name: 'Normal' })).toHaveAttribute('aria-pressed', 'true');
    await page.keyboard.press('Enter');

    // Hi-hat lane (4, MIDI 42): accent 127, ghost 45, normal 100.
    expect(await velocities(page)).toEqual([
      { at: 0, p: 42, vel: 127 },
      { at: 1680, p: 42, vel: 45 },
      { at: 3360, p: 42, vel: 100 },
    ]);
    const blocks = track(page, 3).locator('.note:not(.ghost)');
    await expect(blocks.nth(0)).toHaveAttribute('data-level', 'accent');
    await expect(blocks.nth(1)).toHaveAttribute('data-level', 'ghost');
    await expect(blocks.nth(2)).toHaveAttribute('data-level', 'normal');
    // The staff marks them too.
    await expect(page.locator('#staff0 path.accent')).toHaveCount(1);
    await expect(page.locator('#staff0 text.paren')).toHaveCount(2);
    await expect(page.locator('#staff0')).toHaveAttribute('aria-label', /Closed hat accent.*Closed hat ghost/);
  });

  test('Shift+A accents what was just written, again makes it normal; undo restores', async ({ page }) => {
    await page.keyboard.press('1'); // lanes 1 and 4
    await page.keyboard.press('Enter');
    await page.keyboard.press('Shift+A');
    expect((await velocities(page)).map(v => v.vel)).toEqual([127, 127]);
    await page.keyboard.press('Shift+A');
    expect((await velocities(page)).map(v => v.vel)).toEqual([100, 100]);
    await page.keyboard.press('Backspace');
    expect((await velocities(page)).map(v => v.vel)).toEqual([127, 127]);

    // At the cursor, only the selected lanes change.
    await page.keyboard.press('Home');
    await page.keyboard.press('1'); // deselect lane 1
    await page.keyboard.press('Shift+G');
    expect(await velocities(page)).toEqual([
      { at: 0, p: 49, vel: 127 },
      { at: 0, p: 42, vel: 45 },
    ]);
  });

  test('Shift+click cycles a note through accent, ghost and normal; moving keeps it', async ({ page }) => {
    await page.keyboard.press('Enter');
    const note = track(page, 3).locator('.note:not(.ghost)');
    for (const level of ['accent', 'ghost', 'normal', 'accent']) {
      await note.click({ modifiers: ['Shift'], position: { x: 4, y: 10 } });
      await expect(note).toHaveAttribute('data-level', level);
    }

    const from = await note.boundingBox();
    const target = await track(page, 4).boundingBox();
    if (!from || !target) throw new Error('missing layout');
    await page.mouse.move(from.x + 6, from.y + from.height / 2);
    await page.mouse.down();
    await page.mouse.move(from.x + 6, target.y + target.height / 2, { steps: 5 });
    await page.mouse.up();
    await expect(track(page, 4).locator('.note:not(.ghost)')).toHaveAttribute('data-level', 'accent');
  });

  test('the Velocity tab sets accent and ghost velocities, used in the MIDI file', async ({ page }) => {
    await page.keyboard.press('a');
    await page.keyboard.press('Enter');
    await page.getByRole('button', { name: 'Velocity' }).click();
    await page.getByLabel('Accents velocity').fill('120');
    expect((await velocities(page))[0].vel).toBe(120);

    const downloadPromise = page.waitForEvent('download');
    await page.getByRole('button', { name: 'Export MIDI' }).click();
    const stream = await (await downloadPromise).createReadStream();
    const chunks: Buffer[] = [];
    for await (const chunk of stream) chunks.push(chunk);
    expect(Buffer.concat(chunks).indexOf(Buffer.from([0x99, 42, 120]))).toBeGreaterThan(0);
  });

  test('Shift+A after a write mid-bar accents the new note, not the next one', async ({ page }) => {
    await page.keyboard.press('Enter'); // hat at 0
    await page.evaluate(() => seek(5040));
    await page.keyboard.press('Enter'); // hat at 5040
    await page.evaluate(() => seek(3360));
    await page.keyboard.press('Enter'); // hat at 3360; the cursor ends at 5040, where the next hat starts
    await page.keyboard.press('Shift+A');
    expect(await velocities(page)).toEqual([
      { at: 0, p: 42, vel: 100 },
      { at: 3360, p: 42, vel: 127 },
      { at: 5040, p: 42, vel: 100 },
    ]);
    // Pressing again returns it to normal; elsewhere the notes at the cursor change.
    await page.keyboard.press('Shift+A');
    expect((await velocities(page))[1].vel).toBe(100);
    await page.evaluate(() => seek(0));
    await page.keyboard.press('Shift+G');
    expect((await velocities(page))[0].vel).toBe(45);
  });

  test('a removed accent does not come back on a new note in its place', async ({ page }) => {
    await page.keyboard.press('a');
    await page.keyboard.press('Enter');
    await page.keyboard.press('a');
    await track(page, 3).locator('.note:not(.ghost)').click({ position: { x: 4, y: 10 } });
    expect(await velocities(page)).toEqual([]);
    await page.keyboard.press('Home');
    await page.keyboard.press('Enter');
    expect(await velocities(page)).toEqual([{ at: 0, p: 42, vel: 100 }]);
  });

  test('off-grid notes keep their own levels', async ({ page }) => {
    await page.keyboard.press('Enter'); // hat at 0, an eighth
    await page.getByTitle('16th', { exact: true }).click();
    await page.keyboard.press('g');
    await page.evaluate(() => seek(840 * 3)); // a ghost sixteenth beside the grid steps
    await page.keyboard.press('8');
    await page.keyboard.press('Enter');
    expect(await velocities(page)).toEqual([
      { at: 0, p: 42, vel: 100 },
      { at: 2520, p: 42, vel: 45 },
      { at: 2520, p: 36, vel: 45 },
    ]);
    await track(page, 7).locator('.note:not(.ghost)').click({ modifiers: ['Shift'], position: { x: 4, y: 10 } });
    expect((await velocities(page)).find(v => v.p === 36)!.vel).toBe(100);
  });

  test('the REAPER payload carries the level velocities', async ({ page }) => {
    await page.keyboard.press('g');
    await page.keyboard.press('Enter');
    expect(await page.evaluate(() => reaperPayload())).toContain('note 0 1680 9 42 45');
  });

  test('deleting a lane keeps the levels of the other lanes', async ({ page }) => {
    await page.keyboard.press('1');
    await page.keyboard.press('g');
    await page.keyboard.press('Enter');
    await page.getByRole('button', { name: /^Edit Crash/ }).click();
    await page.locator('#laneDialog').getByRole('button', { name: 'Delete' }).click();
    await page.getByRole('button', { name: 'Delete lane' }).click();
    expect(await velocities(page)).toEqual([{ at: 0, p: 42, vel: 45 }]);
  });
});

test.describe('a new editor', () => {
  test.beforeEach(async ({ page }) => {
    // Undo the starter set up by the file's beforeEach: start from a fresh page.
    await page.goto('/');
  });

  test('starts with no lanes and offers presets', async ({ page }) => {
    await expect(tracks(page)).toHaveCount(0);
    const start = page.getByRole('group', { name: 'Start with' });
    await expect(start.getByRole('button')).toHaveText(['Drums', 'Keyboard', 'Empty · add lanes yourself']);
    await start.getByRole('button', { name: 'Drums' }).click();
    await expect(tracks(page)).toHaveCount(8);
    await expect(page.locator('.laneName').first()).toContainText('Crash');
    await expect(start).toHaveCount(0);
  });

  test('Empty opens the Add lane dialog', async ({ page }) => {
    await page.getByRole('button', { name: 'Empty · add lanes yourself' }).click();
    await expect(page.locator('#laneDialog')).toBeVisible();
  });

  test('the presets can be picked again; lanes with notes stay', async ({ page }) => {
    await page.getByRole('button', { name: 'Drums' }).click();
    await page.keyboard.press('Enter'); // a note on the first lane, Crash
    await page.getByRole('button', { name: 'Presets' }).click();
    await page.locator('#presetDialog').getByRole('button', { name: 'Keyboard' }).click();
    await expect(page.locator('#presetDialog')).toBeHidden();
    await expect(tracks(page)).toHaveCount(9);
    await expect(page.locator('.laneName').last()).toContainText('Crash');
    expect(await barNotes(page)).toEqual([{ start: 0, n: 1680, lanes: [8] }]);

    await page.getByRole('button', { name: 'Presets' }).click();
    await page.locator('#presetDialog').getByRole('button', { name: 'Empty' }).click();
    await expect(tracks(page)).toHaveCount(1);
    await page.keyboard.press('Backspace');
    await expect(tracks(page)).toHaveCount(9);
  });
});

test.describe('chords from a note', () => {
  const laneNames = (page: Page) => page.locator('.laneName span').allTextContents();

  test.beforeEach(async ({ page }) => {
    await page.goto('/');
    await page.getByRole('button', { name: 'Keyboard' }).click(); // C5 B4 A4 G4 F4 E4 D4 C4
    // Select only C4 (lane 8) and write an eighth note at the start.
    await page.keyboard.press('8');
    await page.keyboard.press('1');
    await page.keyboard.press('Enter');
    expect(await barNotes(page)).toEqual([{ start: 0, n: 1680, lanes: [7] }]);
  });

  test('Chord > Minor adds the chord notes and a lane for the missing pitch', async ({ page }) => {
    await track(page, 7).locator('.note:not(.ghost)').click({ button: 'right' });
    const menu = page.getByRole('menu', { name: 'Note' });
    await expect(menu).toBeVisible();
    await expect(menu).toContainText('Root C4');
    await menu.getByRole('menuitem', { name: 'Chord' }).hover();
    const chords = page.getByRole('menu', { name: 'Chord' });
    await chords.getByRole('menuitem', { name: 'Minor C D♯ G', exact: true }).click();
    await expect(menu).toBeHidden();

    expect(await laneNames(page)).toEqual(['C5', 'B4', 'A4', 'G4', 'F4', 'E4', 'D♯4', 'D4', 'C4']);
    expect(await barNotes(page)).toEqual([{ start: 0, n: 1680, lanes: [3, 6, 8] }]);

    // One undo takes back the notes and the new lane.
    await page.keyboard.press('Backspace');
    expect(await laneNames(page)).toEqual(['C5', 'B4', 'A4', 'G4', 'F4', 'E4', 'D4', 'C4']);
    expect(await barNotes(page)).toEqual([{ start: 0, n: 1680, lanes: [7] }]);
  });

  test('chord notes keep the root note\'s accent', async ({ page }) => {
    await track(page, 7).locator('.note:not(.ghost)').click({ modifiers: ['Shift'] });
    await track(page, 7).locator('.note:not(.ghost)').click({ button: 'right' });
    await page.getByRole('menuitem', { name: 'Chord' }).click();
    await page.getByRole('menuitem', { name: 'Major 7 C E G B' }).click();
    // C E G B are all lanes already.
    expect(await laneNames(page)).toHaveLength(8);
    expect(await barNotes(page)).toEqual([{ start: 0, n: 1680, lanes: [1, 3, 5, 7] }]);
    await expect(page.locator('.note.acc')).toHaveCount(4);
  });

  test('works from the keyboard; a blocked chord note is left out', async ({ page }) => {
    // A quarter-note G4 at the start overlaps the eighth-note chord.
    await page.getByTitle('Quarter', { exact: true }).click();
    await track(page, 3).click({ position: { x: 5, y: 10 } });
    await track(page, 7).locator('.note:not(.ghost)').click({ button: 'right' });
    await expect(page.getByRole('menuitem', { name: 'Chord' })).toBeFocused();
    await page.keyboard.press('ArrowRight');
    await expect(page.getByRole('menuitem', { name: 'Major C E G', exact: true })).toBeFocused();
    await page.keyboard.press('Escape');
    await expect(page.getByRole('menu', { name: 'Chord' })).toBeHidden();
    await page.keyboard.press('ArrowRight');
    await page.keyboard.press('Enter'); // Major
    expect(await barNotes(page)).toEqual([
      { start: 0, n: 1680, lanes: [5, 7] },
      { start: 0, n: 3360, lanes: [3] },
    ]);
    await expect(page.locator('#guide')).toHaveText('Left out G4: another note is in the way.');
  });

  test('Escape and clicking elsewhere close the menu without changes', async ({ page }) => {
    const note = track(page, 7).locator('.note:not(.ghost)');
    await note.click({ button: 'right' });
    await page.keyboard.press('Escape');
    await expect(page.getByRole('menu', { name: 'Note' })).toBeHidden();
    await note.click({ button: 'right' });
    await page.locator('.brand').click();
    await expect(page.getByRole('menu', { name: 'Note' })).toBeHidden();
    // A click on the grid only closes the menu: it writes no note.
    await note.click({ button: 'right' });
    await track(page, 2).click({ position: { x: 5, y: 10 } });
    await expect(page.getByRole('menu', { name: 'Note' })).toBeHidden();
    expect(await barNotes(page)).toEqual([{ start: 0, n: 1680, lanes: [7] }]);
  });

  test('drum notes have no chord menu', async ({ page }) => {
    await loadStarter(page);
    const note = page.locator('.note:not(.ghost)').first();
    await note.click({ button: 'right' });
    await expect(page.getByRole('menu', { name: 'Note' })).toBeHidden();
  });
});
