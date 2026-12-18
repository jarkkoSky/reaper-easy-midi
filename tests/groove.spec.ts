import { test, expect, type Page } from '@playwright/test';
import { loadStarter } from './starter';

// Swing and humanize: the notes stay on the grid in the editor, and the groove moves them only
// as they play, in MIDI export and in what goes to REAPER. The groove is kept with the REAPER
// item, so opening the item again puts its notes back on the grid.

type Groove = { swing: number; unit: number; timing: number; velocity: number; seed: number };
declare function reaperPayload(): string;
declare function setGroove(changes: Partial<Groove>): void;
declare function undo(): void;
declare function midiFile(): Uint8Array;
declare function openReaperItem(): Promise<void>;
declare let groove: Groove;
declare let bars: unknown[];
declare let cursorTick: number | null;
declare let dyn: number;
declare let mask: bigint;
declare let reaperLink: string | null;
// The notes as the editor holds them, bar by bar: steps and layered notes, in time order.
declare function barEvents(j: number): { start: number; n: number; b: bigint; a: bigint; g: bigint }[];
const gridNotes = (page: Page) => page.evaluate(() => JSON.stringify(bars.map((_, j) =>
  barEvents(j).filter(v => v.b).map(v => [v.start, v.n, String(v.b), String(v.a ?? 0n), String(v.g ?? 0n)]))));

type Call = { kind: string; payload: string };
const notesOf = (payload: string) => payload.split('|').filter(l => l.startsWith('note '));
const payload = (page: Page) => page.evaluate(() => reaperPayload());
// The starter groove: six hi-hat (42) eighths, kick (36) on 1 and 3, snare (38) on 2.
const hats = async (page: Page) => notesOf(await payload(page)).filter(l => l.split(' ')[4] === '42').map(l => +l.split(' ')[1]);

test.beforeEach(async ({ page }) => {
  await page.goto('/');
  await loadStarter(page);
});

test('the groove dialog swings eighths, and the grid stays as it was', async ({ page }) => {
  const straight = await payload(page);
  expect(straight).not.toContain('groove');
  expect(await hats(page)).toEqual([0, 1680, 3360, 5040, 6720, 8400]);
  const blocks = await page.locator('.note:not(.ghost)').evaluateAll(els => els.map(e => (e as HTMLElement).style.left));

  await page.getByRole('button', { name: 'Groove' }).click();
  await expect(page.locator('#grooveDialog')).toBeVisible();
  await expect(page.locator('#swingOut')).toHaveText('Off');
  await page.locator('#swingUnit').selectOption('8');
  await page.locator('#swing').fill('66');
  await expect(page.locator('#swingOut')).toHaveText('66%');
  await page.getByRole('button', { name: 'Done' }).click();
  await expect(page.locator('#grooveButton')).toHaveText('Groove · Swing 66%');

  // Every second eighth comes later: 66% of a quarter note into the beat.
  expect(await hats(page)).toEqual([0, 2218, 3360, 5578, 6720, 8938]);
  const swung = await payload(page);
  expect(swung).toContain('|groove 66 8 0 0 1|');
  // Swung lengths follow: the first eighth of a pair is longer, the second shorter.
  expect(notesOf(swung)).toContain('note 0 2218 9 42 100');
  expect(notesOf(swung)).toContain('note 2218 1142 9 42 100');
  // The editor's grid doesn't move.
  expect(await page.locator('.note:not(.ghost)').evaluateAll(els => els.map(e => (e as HTMLElement).style.left))).toEqual(blocks);
  // MIDI export plays it too.
  const exported = await page.evaluate(() => Array.from(midiFile()).join());
  await page.evaluate(() => undo());
  await page.evaluate(() => undo());
  expect(await payload(page)).toBe(straight);
  expect(await page.evaluate(() => Array.from(midiFile()).join())).not.toBe(exported);
});

test('humanize moves each note a little, and keeps its offsets when other notes change', async ({ page }) => {
  await page.evaluate(() => setGroove({ timing: 100, velocity: 100, seed: 42 }));
  const first = notesOf(await payload(page));
  expect(first.length).toBe(9);
  const starts = first.map(l => l.split(' ').map(Number));
  // Never more than 100 ticks off the grid (a 128th note), nor 24 velocity steps from the lane's.
  for (const [, at, , , , vel] of starts) {
    const grid = Math.round(at / 1680) * 1680;
    expect(Math.abs(at - grid)).toBeLessThanOrEqual(100);
    expect(Math.abs(vel - 100)).toBeLessThanOrEqual(24);
  }
  expect(new Set(starts.map(([, at]) => at % 1680)).size).toBeGreaterThan(3);
  await expect(page.locator('#grooveButton')).toHaveText('Groove · Humanize');

  // A new note elsewhere leaves the others' times and velocities as they were. (Lengths can change:
  // a note never runs into the next one of its pitch.)
  await page.evaluate(() => { cursorTick = 10080; });
  await page.keyboard.press('Enter');
  const second = notesOf(await payload(page));
  expect(second.length).toBe(10);
  const timeAndVelocity = (l: string) => l.split(' ').filter((_, i) => i !== 2).join(' ');
  for (const line of first) expect(second.map(timeAndVelocity)).toContain(timeAndVelocity(line));

  // New random draws other offsets.
  await page.getByRole('button', { name: /^Groove/ }).click();
  await page.getByRole('button', { name: 'New random' }).click();
  expect(notesOf(await payload(page))).not.toEqual(second);
  await page.getByRole('button', { name: 'Reset', exact: true }).click();
  await expect(page.locator('#grooveButton')).toHaveText('Groove');
  expect(await payload(page)).not.toContain('groove');
});

test('opening a grooved item from REAPER puts its notes back on the grid', async ({ page }) => {
  await page.evaluate(() => setGroove({ swing: 62, unit: 16, timing: 80, velocity: 60, seed: 9 }));
  // An accent and a ghost note too, off the eighth-note grid.
  await page.evaluate(() => { mask = 128n; dyn = 1; cursorTick = 2100; });
  await page.keyboard.press('Enter');
  await page.evaluate(() => { dyn = -1; cursorTick = 8820; });
  await page.keyboard.press('Enter');
  const written = await payload(page);
  const before = await gridNotes(page);

  // The extension sends the item back as it is in REAPER: the notes as played, with the groove.
  // REAPER keeps them at the take's 960 ticks per quarter note (dropping the fraction), so they come back a few ticks early.
  const ppq = (t: number) => Math.round(Math.floor(t / 3.5) * 3.5);
  const item = written.split('|').filter(l => !l.startsWith('bpm ')).map(l => {
    if (!l.startsWith('note ')) return l;
    const [, at, n, ...rest] = l.split(' ').map(Number);
    return ['note', ppq(at), ppq(at + n) - ppq(at), ...rest].join(' ');
  }).join('|') + '|skipped 0|track {t1}|where Drums';
  expect(item).not.toContain(written.split('|').filter(l => l.startsWith('note '))[2]);
  await page.evaluate(item => {
    const w = window as unknown as Record<string, unknown>;
    w.easyMidiSync = async () => 'Drums';
    w.easyMidiNewItem = async () => 'Drums';
    w.easyMidiOpenItem = async () => item;
  }, item);
  await page.evaluate(() => { reaperLink = 'native'; groove = { swing: 50, unit: 16, timing: 0, velocity: 0, seed: 1 }; });
  await page.evaluate(() => openReaperItem());
  // Nothing rounded or changed: every note is where it was written, with its own velocity.
  await expect(page.locator('#guide')).toHaveText('');
  expect(await page.evaluate(() => groove)).toEqual({ swing: 62, unit: 16, timing: 80, velocity: 60, seed: 9 });
  expect(await gridNotes(page)).toBe(before);
  expect(await payload(page)).toBe(written);

  // A note moved in REAPER since: either some position still plays it where it now is, so it stays
  // there, or it matches none, is only un-swung, and the editor says so.
  const edited = item.replace(/\|note (\d+) (\d+) 9 38 /, (_, at, n) => `|note ${+at + 7} ${n} 9 38 `);
  expect(edited).not.toBe(item);
  await page.evaluate(edited => { (window as unknown as Record<string, unknown>).easyMidiOpenItem = async () => edited; }, edited);
  await page.evaluate(() => openReaperItem());
  const snare = (text: string) => +notesOf(text).find(l => l.split(' ')[4] === '38')!.split(' ')[1];
  const kept = Math.abs(snare(await payload(page)) - snare(edited)) <= 4;
  if (!kept) await expect(page.locator('#guide')).toContainText('1 note changed there since Easy Midi wrote them');

  // An item without a groove plays straight.
  const plain = item.replace(/\|groove [^|]*/, '');
  await page.evaluate(plain => { (window as unknown as Record<string, unknown>).easyMidiOpenItem = async () => plain; }, plain);
  await page.evaluate(() => openReaperItem());
  expect(await page.evaluate(() => groove.swing)).toBe(50);
  // Empty bars for a track keep the groove set here.
  await page.evaluate(() => setGroove({ swing: 58 }));
  await page.evaluate(() => { (window as unknown as Record<string, unknown>).easyMidiOpenItem = async () => 'easymidi 1|ppq 3360|length 0|meter 0 4 4|new|track {t2}|where Bass'; });
  await page.evaluate(() => openReaperItem());
  expect(await page.evaluate(() => groove.swing)).toBe(58);
});


// The way back, straight through applyGroove and ungroove, with REAPER's rounding to 960 per quarter note.
declare function applyGroove(notes: object[], ms: number[][], length: number, g: Groove): { at: number; n: number; ch: number; p: number; vel: number }[];
declare function ungroove(found: number[][], ms: number[][], length: number, g: Groove, lane: () => number, resolution: number): (number | boolean)[][];
test('grooved notes come back on the grid after REAPER rounds them', async ({ page }) => {
  const misses = await page.evaluate(() => {
    const ms = [[4, 4], [4, 4]], length = 26880, q = (t: number) => Math.round(Math.floor(t / 3.5) * 3.5);
    const patterns = [
      // 16th hats back to back, the case hard swing squeezes most.
      Array.from({ length: 32 }, (_, k) => ({ at: k * 840, n: 840, ch: 9, p: 42, vel: 100 })),
      // Mixed tuplets: a quintuplet 16th, a triplet 16th, then a 16th at 1232, on no common grid.
      [{ at: 0, n: 672, ch: 9, p: 38, vel: 100 }, { at: 672, n: 560, ch: 9, p: 38, vel: 100 }, { at: 1232, n: 840, ch: 9, p: 38, vel: 100 },
        { at: 3360, n: 1680, ch: 0, p: 60, vel: 100 }, { at: 25200, n: 1680, ch: 0, p: 60, vel: 100 }],
    ];
    const misses: string[] = [];
    for (const notes of patterns) for (const swing of [50, 60, 66, 72, 75]) for (const seed of [1, 2, 3, 4, 5, 6]) {
      const g = { swing, unit: 16, timing: 60, velocity: 50, seed };
      const found = applyGroove(notes, ms, length, g).map(v => [q(v.at), q(v.at + v.n) - q(v.at), v.ch, v.p, v.vel]);
      const back = ungroove(found, ms, length, g, () => 100, 960);
      for (const v of notes) if (!back.some(([at, n, ch, p, vel]) => at === v.at && n === v.n && ch === v.ch && p === v.p && vel === v.vel))
        misses.push(JSON.stringify({ g, v }));
    }
    return misses;
  });
  expect(misses).toEqual([]);
});
