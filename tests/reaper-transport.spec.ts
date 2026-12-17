import { test, expect, type Page } from '@playwright/test';
import { loadStarter } from './starter';

// Inside the native extension the editor follows REAPER's transport: tempo, time signatures and
// the play cursor come from window.easyMidiTransport(...barLengthsQN), and Play calls
// window.easyMidiPlay(startQN, lengthQN) instead of the built-in sounds. A fake REAPER stands in.

declare function change(x: number): void;
declare const meters: [number, number][];
declare const idx: number;
declare const timer: unknown;

type Fake = {
  state: number; pos: number | null; bpm: number;
  sigs: [number, number, number][]; // [quarter note, num, den], sorted, the first at 0
  plays: number[][];
  writes: number;
};

const fake = (page: Page) => ({
  set: (values: Partial<Fake>) => page.evaluate(v => Object.assign((window as unknown as { reaper: Fake }).reaper, v), values),
  plays: () => page.evaluate(() => (window as unknown as { reaper: Fake }).reaper.plays),
  writes: () => page.evaluate(() => (window as unknown as { reaper: Fake }).reaper.writes),
});

test.beforeEach(async ({ page }) => {
  await page.addInitScript(() => {
    const w = window as unknown as Record<string, unknown> & { reaper: Fake };
    // A test can set REAPER's time signatures for the next load in sessionStorage.fakeSigs.
    w.reaper = { state: 0, pos: null, bpm: 120, sigs: JSON.parse(sessionStorage.fakeSigs ?? '[[0,4,4]]'), plays: [], writes: 0 };
    w.easyMidiSync = w.easyMidiNewItem = async () => { w.reaper.writes++; return 'Drums · 1 notes'; };
    w.easyMidiTransport = async (...lengths: number[]) => {
      const r = w.reaper, meters: [number, number][] = [];
      let qn = 0;
      for (const length of lengths) {
        const [, num, den] = r.sigs.filter(s => s[0] <= qn + 1e-6).at(-1)!;
        meters.push([num, den]);
        qn += length;
      }
      return { state: r.state, pos: r.state & 3 ? r.pos : null, bpm: r.bpm, meters };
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
  await page.getByRole('button', { name: 'Previous bar' }).click();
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
  await page.getByRole('button', { name: 'Next bar' }).click();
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
  await page.getByRole('button', { name: 'Previous bar' }).click();
  await fake(page).set({ state: 1, pos: 5.5 });
  await expect(page.locator('#title')).toHaveText('Bar 02');
  await page.getByRole('button', { name: 'Previous bar' }).click();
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
