import { test, expect, type Page } from '@playwright/test';
import { loadStarter } from './starter';

// Inside the native extension the editor follows REAPER's transport: tempo, time signatures and
// the play cursor come from window.easyMidiTransport(...barLengthsQN), and Play calls
// window.easyMidiPlay(startQN, lengthQN) instead of the built-in sounds. A fake REAPER stands in.

declare function change(x: number): void;
declare const meters: [number, number][];
declare const idx: number;
declare let followCursor: number | null;
declare const bars: unknown[];
declare const timer: unknown;

type Fake = {
  state: number; pos: number | null; cursor: number | null; at: number; bpm: number;
  sigs: [number, number, number][]; // [quarter note, num, den], sorted, the first at 0
  plays: number[][];
  writes: number;
};

const fake = (page: Page) => ({
  set: (values: Partial<Fake>) => page.evaluate(v => Object.assign((window as unknown as { reaper: Fake }).reaper, v), values),
  plays: () => page.evaluate(() => (window as unknown as { reaper: Fake }).reaper.plays),
  writes: () => page.evaluate(() => (window as unknown as { reaper: Fake }).reaper.writes),
});

// Moves REAPER's edit cursor to quarter note qn from bar 1 (120 BPM: half a second each).
const moveCursor = (page: Page, qn: number) => fake(page).set({ cursor: qn, at: qn / 2 });

test.beforeEach(async ({ page }) => {
  await page.addInitScript(() => {
    const w = window as unknown as Record<string, unknown> & { reaper: Fake };
    // A test can set REAPER's time signatures for the next load in sessionStorage.fakeSigs.
    w.reaper = { state: 0, pos: null, cursor: 0, at: 0, bpm: 120, sigs: JSON.parse(sessionStorage.fakeSigs ?? '[[0,4,4]]'), plays: [], writes: 0 };
    w.easyMidiSync = w.easyMidiNewItem = async () => { w.reaper.writes++; return 'Drums · 1 notes'; };
    w.easyMidiTransport = async (...lengths: number[]) => {
      const r = w.reaper, meters: [number, number][] = [];
      let qn = 0;
      for (const length of lengths) {
        const [, num, den] = r.sigs.filter(s => s[0] <= qn + 1e-6).at(-1)!;
        meters.push([num, den]);
        qn += length;
      }
      return { state: r.state, pos: r.state & 3 ? r.pos : null, cursor: r.cursor, at: r.at, bpm: r.bpm, meters };
    };
    w.easyMidiPlay = async (start: number, length: number) => {
      const r = w.reaper;
      r.plays.push([start, length]);
      r.state = r.state & 1 ? 0 : 1;
      r.pos = start;
      return r.state ? 'playing' : 'stopped';
    };
  });
  await page.goto('/');
  await expect(page.locator('#reaperStatus')).toHaveText('Changes go to REAPER');
  await loadStarter(page);
});

test('tempo and time signature come from REAPER', async ({ page }) => {
  await fake(page).set({ bpm: 87.5, sigs: [[0, 3, 4]] });
  await expect(page.locator('#bpm')).toHaveValue('87.5');
  await expect(page.locator('#bpm')).toHaveJSProperty('readOnly', true);
  await expect(page.locator('#tap')).toBeHidden();
  await expect(page.locator('#top')).toBeDisabled();
  await expect(page.locator('#top')).toHaveValue('3');
  // A new bar takes REAPER's time signature where it starts: 6/8 from quarter note 3.
  await fake(page).set({ sigs: [[0, 3, 4], [3, 6, 8]] });
  await page.evaluate(() => change(1));
  await expect.poll(() => page.evaluate(() => meters)).toEqual([[3, 4], [6, 8]]);
  await expect(page.locator('#bottom')).toHaveValue('8');
});

test('a bar whose notes don\'t fit REAPER\'s time signature keeps its own and says so', async ({ page }) => {
  // The starter bar has three quarter notes' worth of notes.
  await fake(page).set({ sigs: [[0, 2, 4]] });
  await expect(page.locator('#meterError')).toHaveText('Bar 1 is 2/4 in REAPER, but its notes run past that. Shorten them to fit.');
  expect(await page.evaluate(() => meters)).toEqual([[4, 4]]);
  await fake(page).set({ sigs: [[0, 4, 4]] });
  await expect(page.locator('#meterError')).toHaveText('');
});

test('the play cursor is followed into its bar, without pulling you back', async ({ page }) => {
  await page.evaluate(() => { change(1); change(-1); });
  // Playing at quarter note 5.5: bar 2, beat 2, halfway.
  await fake(page).set({ state: 1, pos: 5.5 });
  await expect(page.locator('#title')).toHaveText('Bar 02');
  await expect(page.locator('#clock')).toContainText('2.2.50');
  await expect(page.locator('#status')).toHaveText('[Playing]');
  await expect(page.locator('#play')).toHaveText('■');
  await expect(page.locator('.needle').first()).toBeVisible();
  // Looking at bar 1 while REAPER keeps playing bar 2: stays on bar 1, no needle there.
  await page.evaluate(() => change(-1));
  await page.waitForTimeout(300);
  await expect(page.locator('#title')).toHaveText('Bar 01');
  await expect(page.locator('.needle').first()).toBeHidden();
  // Stopped: no needle, play button back.
  await fake(page).set({ state: 0 });
  await expect(page.locator('#play')).toHaveText('▶');
  await expect(page.locator('#status')).not.toHaveText('[Playing]');
});

test('Play loops the current bar in REAPER, not with the built-in sounds', async ({ page }) => {
  await page.evaluate(() => change(1));
  await fake(page).set({ sigs: [[0, 4, 4], [4, 3, 4]] });
  await expect(page.locator('#top')).toHaveValue('3');
  await page.locator('#play').click();
  await expect.poll(() => fake(page).plays()).toEqual([[4, 3]]);
  await expect(page.locator('#play')).toHaveText('■');
  expect(await page.evaluate(() => !!timer)).toBe(false);
  await page.keyboard.press(' ');
  await expect.poll(() => fake(page).plays()).toEqual([[4, 3], [4, 3]]);
  await expect(page.locator('#play')).toHaveText('▶');
});

test('opening the editor in a project that isn\'t in 4/4 writes nothing to REAPER', async ({ page }) => {
  await page.evaluate(() => { sessionStorage.fakeSigs = '[[0,3,4]]'; });
  await page.reload();
  await expect(page.locator('#reaperStatus')).toHaveText('Changes go to REAPER');
  await loadStarter(page);
  await expect(page.locator('#top')).toHaveValue('3');
  await page.waitForTimeout(500);
  expect(await fake(page).writes()).toBe(0);
  // A real change still goes (on bar 2: the starter bar fills 3/4).
  await page.evaluate(() => change(1));
  await page.keyboard.press('Enter');
  await expect.poll(() => fake(page).writes()).toBe(1);
  // Once written, REAPER changing the time signature rewrites the item to the new length.
  await fake(page).set({ sigs: [[0, 2, 4], [2, 4, 4]] }); // bar 1 can't shrink, bar 2 can grow
  await expect.poll(() => fake(page).writes()).toBe(2);
  await expect(page.locator('#meterError')).toContainText('Bar 1 is 2/4 in REAPER');
});

test('bars after a changed one wait for REAPER\'s next answer, so each gets the meter at its own start', async ({ page }) => {
  // Editor: three bars of 3/4. REAPER: 4/4, 3/4 from quarter note 4, 6/8 from quarter note 7.
  await fake(page).set({ sigs: [[0, 3, 4]] });
  await page.evaluate(() => { change(1); change(1); change(-2); });
  await expect.poll(() => page.evaluate(() => meters)).toEqual([[3, 4], [3, 4], [3, 4]]);
  await fake(page).set({ sigs: [[0, 4, 4], [4, 3, 4], [7, 6, 8]] });
  await expect.poll(() => page.evaluate(() => meters)).toEqual([[4, 4], [3, 4], [6, 8]]);
});

test('the clock counts the playing bar\'s own beats while you look at another bar', async ({ page }) => {
  // Bar 1 in 4/4, bar 2 in 6/8 (two dotted-quarter beats); REAPER plays bar 2 at 1.5 quarter notes in.
  await fake(page).set({ sigs: [[0, 4, 4], [4, 6, 8]] });
  await page.evaluate(() => change(1));
  await expect(page.locator('#bottom')).toHaveValue('8');
  await page.evaluate(() => change(-1));
  await fake(page).set({ state: 1, pos: 5.5 });
  await expect(page.locator('#title')).toHaveText('Bar 02');
  await page.evaluate(() => change(-1));
  await page.waitForTimeout(200);
  await expect(page.locator('#title')).toHaveText('Bar 01');
  await expect(page.locator('#clock')).toContainText('2.2.00');
});

test('a looped bar\'s end rounding up doesn\'t flick the view to the next bar', async ({ page }) => {
  await page.evaluate(() => { change(1); change(-1); });
  await fake(page).set({ state: 1, pos: 2 });
  await expect(page.locator('#play')).toHaveText('■');
  await fake(page).set({ pos: 4 }); // the loop's last moment, rounded to bar 2's start
  await page.waitForTimeout(200);
  await expect(page.locator('#title')).toHaveText('Bar 01');
  await fake(page).set({ pos: 4.01 }); // really in bar 2
  await expect(page.locator('#title')).toHaveText('Bar 02');
});

test('moving REAPER\'s edit cursor shows its bar; the editor\'s own bar buttons are hidden', async ({ page }) => {
  await page.evaluate(() => { change(1); change(1); change(-1); change(-1); });
  await expect(page.locator('#title')).toHaveText('Bar 01');
  await expect(page.getByRole('button', { name: 'Next bar' })).toBeHidden();
  await expect(page.getByRole('button', { name: 'Previous bar' })).toBeHidden();
  // Into bar 3 (quarter notes 8..12), then bar 2, also onto a bar line rounded just below it.
  await moveCursor(page, 9);
  await expect(page.locator('#title')).toHaveText('Bar 03');
  await moveCursor(page, 3.9999999);
  await expect(page.locator('#title')).toHaveText('Bar 02');
  // Looking at another bar here: the cursor, unmoved, doesn't pull the view back.
  await page.evaluate(() => change(-1));
  await page.waitForTimeout(200);
  await expect(page.locator('#title')).toHaveText('Bar 01');
  // A move within the same bar shows that bar again.
  await moveCursor(page, 5);
  await expect(page.locator('#title')).toHaveText('Bar 02');
  // Past the last bar: empty bars up to the cursor's, which write nothing.
  await moveCursor(page, 21);
  await expect(page.locator('#title')).toHaveText('Bar 06');
  expect(await page.evaluate(() => bars.length)).toBe(6);
  await moveCursor(page, 1);
  await expect(page.locator('#title')).toHaveText('Bar 01');
  // The bar 1 position not known (no item or empty bars): nothing moves.
  await fake(page).set({ cursor: null, at: 20 });
  await page.waitForTimeout(200);
  await expect(page.locator('#title')).toHaveText('Bar 01');
  // Right after an item opens, a cursor past its bars adds none.
  await page.evaluate(() => { followCursor = null; });
  await moveCursor(page, 60);
  await page.waitForTimeout(200);
  await expect(page.locator('#title')).toHaveText('Bar 01');
  expect(await page.evaluate(() => bars.length)).toBe(6);
  expect(await fake(page).writes()).toBe(0);
});

test('the edit cursor moved during playback doesn\'t switch bars after it stops', async ({ page }) => {
  await page.evaluate(() => { change(1); change(-1); });
  await page.getByRole('button', { name: 'Play loop' }).click(); // loops bar 1 in REAPER
  await expect(page.locator('#play')).toHaveText('■');
  await moveCursor(page, 5);
  await page.waitForTimeout(200);
  await expect(page.locator('#title')).toHaveText('Bar 01');
  await page.getByRole('button', { name: 'Play loop' }).click();
  await expect(page.locator('#play')).toHaveText('▶');
  await page.waitForTimeout(200);
  await expect(page.locator('#title')).toHaveText('Bar 01');
});

test('bars added for the cursor take REAPER\'s time signatures, and the view stays on the cursor\'s bar', async ({ page }) => {
  // One 4/4 bar, then 3/4 from quarter note 4. Quarter note 13 is in bar 4 (4..7, 7..10, 10..13, 13..16).
  await fake(page).set({ sigs: [[0, 4, 4], [4, 3, 4]] });
  await moveCursor(page, 13.5);
  await expect.poll(() => page.evaluate(() => meters)).toEqual([[4, 4], [3, 4], [3, 4], [3, 4], [3, 4]]);
  await expect(page.locator('#title')).toHaveText('Bar 05');
  expect(await fake(page).writes()).toBe(0);
});
