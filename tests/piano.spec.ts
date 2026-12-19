import { test, expect, type Page } from '@playwright/test';

// The Keyboard preset (the full piano) and notes held past the barline.
declare let lanes: { kind: number; p: number; name: string }[];
declare function barEvents(j: number): { start: number; n: number; b: bigint; tie?: number }[];
declare let mask: bigint;
declare let idx: number;
declare function which(b: bigint): number[];
declare function song(): { notes: { at: number; n: number; p: number }[] };
declare function reaperPayload(): string;
declare function loadItem(text: string): unknown;

const whole = 13440;
const selected = (page: Page) => page.evaluate(() => which(mask).map(i => lanes[i].name));
const key = (page: Page, name: string) => page.locator('#tracks .lane', { has: page.locator('.laneName span', { hasText: new RegExp(`^${name}$`) }) });
const row = (page: Page, p: number) => page.evaluate(p => lanes.findIndex(v => v.kind === 1 && v.p === p), p);
const track = async (page: Page, p: number) => page.locator(`.track[data-lane="${await row(page, p)}"]`);
const hits = (page: Page, bar = 0) =>
  page.evaluate(j => barEvents(j).filter(v => v.b).map(v => ({ start: v.start, n: v.n, lanes: which(v.b).map(i => lanes[i].name), tie: v.tie ?? 0 })), bar);

test.beforeEach(async ({ page }) => {
  await page.setViewportSize({ width: 1280, height: 800 });
  await page.goto('/');
  await page.getByRole('button', { name: 'Keyboard' }).click();
});

test('Keyboard is the full 88-key piano, starting at middle C', async ({ page }) => {
  const names = await page.locator('.laneName span').allTextContents();
  expect(names).toHaveLength(88);
  expect(names[0]).toBe('C8');
  expect(names.at(-1)).toBe('A0');
  expect(await selected(page)).toEqual(['C4']);
  // Piano keys: black and white, with compact rows that scroll, and middle C in view.
  await expect(page.locator('#tracks')).toHaveClass(/piano/);
  await expect(key(page, 'C♯4')).toHaveClass(/black/);
  await expect(key(page, 'C4')).toHaveClass(/white/);
  await expect(page.locator('.lane.black')).toHaveCount(36);
  await expect(key(page, 'C4')).toBeInViewport();
  await expect(key(page, 'C8')).not.toBeInViewport();
  const height = await key(page, 'C4').evaluate(e => e.getBoundingClientRect().height);
  expect(height).toBeLessThan(24);
});

test('up and down arrows move the selected key; Shift moves an octave', async ({ page }) => {
  await page.keyboard.press('ArrowUp');
  expect(await selected(page)).toEqual(['C♯4']);
  await page.keyboard.press('ArrowDown');
  await page.keyboard.press('ArrowDown');
  expect(await selected(page)).toEqual(['B3']);
  await page.keyboard.press('Shift+ArrowUp');
  expect(await selected(page)).toEqual(['B4']);
  for (let i = 0; i < 5; i++) await page.keyboard.press('Shift+ArrowDown');
  expect(await selected(page)).toEqual(['B0']);
  await expect(key(page, 'B0')).toBeInViewport();
  // No octave lower than B0: nothing moves.
  await page.keyboard.press('Shift+ArrowDown');
  expect(await selected(page)).toEqual(['B0']);
});

test('a note held over the barline sounds into the next bar, and its held part can be changed', async ({ page }) => {
  await page.getByTitle('Half', { exact: true }).click();
  // A half note on C4 at beat 3: it reaches the barline.
  const c4 = await track(page, 60);
  const box = (await c4.boundingBox())!;
  await c4.click({ position: { x: box.width * 0.6, y: box.height / 2 } });
  expect(await hits(page)).toEqual([{ start: 6720, n: 6720, lanes: ['C4'], tie: 0 }]);

  await c4.locator('.note:not(.ghost)').click({ button: 'right' });
  await page.getByRole('menuitem', { name: 'Hold to the end of bar 2' }).click();
  expect(await hits(page)).toEqual([{ start: 6720, n: 6720, lanes: ['C4'], tie: whole }]);
  await expect(c4.locator('.note.tied')).toHaveCount(1);
  expect(await page.evaluate(() => song().notes)).toMatchObject([{ at: 6720, n: 6720 + whole, p: 60 }]);
  expect(await page.evaluate(() => reaperPayload())).toContain('note 6720 20160 0 60 ');

  // Bar 2 shows the held part, and no note can be written over it.
  await page.getByRole('button', { name: 'Next bar' }).click();
  expect(await page.evaluate(() => idx)).toBe(1);
  const held = (await track(page, 60)).locator('.note.held');
  await expect(held).toHaveCount(1);
  const heldBox = (await held.boundingBox())!;
  // Drag the held part's end back to the middle of bar 2.
  await page.mouse.move(heldBox.x + heldBox.width - 3, heldBox.y + heldBox.height / 2);
  await page.mouse.down();
  await page.mouse.move(heldBox.x + heldBox.width * 0.75, heldBox.y + heldBox.height / 2, { steps: 4 });
  await page.mouse.move(heldBox.x + heldBox.width * 0.5, heldBox.y + heldBox.height / 2, { steps: 4 });
  await page.mouse.up();
  expect(await hits(page, 0)).toEqual([{ start: 6720, n: 6720, lanes: ['C4'], tie: 6720 }]);
  await expect(held).toHaveCount(1);
  await page.keyboard.press('Enter'); // C4 at the start of bar 2 is held: no note
  await expect(page.locator('#guide')).toContainText('already occupies');

  // Clicking the held part ends the note at the barline; undo brings the hold back.
  await held.click({ position: { x: 10, y: 5 } });
  await expect(held).toHaveCount(0);
  expect(await hits(page, 0)).toEqual([{ start: 6720, n: 6720, lanes: ['C4'], tie: 0 }]);
  await page.keyboard.press('Backspace');
  await expect(held).toHaveCount(1);
});

test('dragging a note past the barline holds it; moving it in time ends the hold', async ({ page }) => {
  await page.getByTitle('Half', { exact: true }).click();
  const c4 = await track(page, 60);
  const box = (await c4.boundingBox())!;
  await c4.click({ position: { x: box.width * 0.6, y: box.height / 2 } });
  const grip = (await c4.locator('.note:not(.ghost) .grip').boundingBox())!;
  const y = grip.y + grip.height / 2;
  await page.mouse.move(grip.x + grip.width / 2, y);
  await page.mouse.down();
  await page.mouse.move(grip.x + box.width / 16, y, { steps: 4 });
  await page.mouse.move(grip.x + box.width / 8, y, { steps: 4 }); // a half beat past the barline
  await page.mouse.up();
  const [hit] = await hits(page);
  expect(hit).toMatchObject({ start: 6720, n: 6720, lanes: ['C4'] });
  expect(hit.tie).toBeGreaterThan(0);
  // Stop at the barline from the menu.
  await c4.locator('.note:not(.ghost)').click({ button: 'right' });
  await page.getByRole('menuitem', { name: 'Stop at the barline' }).click();
  expect(await hits(page)).toEqual([{ start: 6720, n: 6720, lanes: ['C4'], tie: 0 }]);
});

test('a long note from REAPER comes back held over the barline, and is written back the same', async ({ page }) => {
  await page.evaluate(() => loadItem('length 26880|meter 0 4 4|meter 13440 4 4|note 6720 13440 0 60 100'));
  expect(await hits(page)).toEqual([{ start: 6720, n: 6720, lanes: ['C4'], tie: 6720 }]);
  expect(await page.evaluate(() => reaperPayload())).toContain('note 6720 13440 0 60 100');
  // A note that starts off the note values (a 16th before beat 3) still holds: the part in its own
  // bar is drawn as the values that make it up.
  await page.evaluate(() => loadItem('length 26880|meter 0 4 4|meter 13440 4 4|note 5880 13440 0 62 100'));
  expect(await hits(page)).toEqual([{ start: 5880, n: 7560, lanes: ['D4'], tie: 5880 }]);
  await expect(page.locator('#staff1')).toBeVisible();
  expect(await page.evaluate(() => reaperPayload())).toContain('note 5880 13440 0 62 100');
});

declare let groove: Record<string, number>;
declare function setMeter(top: number, bottom: number): void;
declare function placeHit(start: number, n: number, b: bigint, d?: number, tie?: number, j?: number): void;
declare function barsTo(end: number): void;
declare function flag(i: number): bigint;
declare function draw(): void;

test('held notes come back the same from REAPER with humanize and swing, also when held to the item end', async ({ page }) => {
  const back = await page.evaluate(() => {
    const c4 = lanes.findIndex(v => v.p === 60), e4 = lanes.findIndex(v => v.p === 64);
    placeHit(6720, 6720, flag(c4), 0, 10080); // to beat 4 of bar 2
    placeHit(10080, 3360, flag(e4), 0, 13440); // to the end of bar 2, the item's end
    barsTo(26880);
    groove = { ...groove, timing: 60, velocity: 40, swing: 60 };
    draw();
    const sent = reaperPayload();
    const result = loadItem(sent) as { unmatched: number };
    return { unmatched: result.unmatched, again: reaperPayload() === sent };
  });
  expect(back).toEqual({ unmatched: 0, again: true });
  expect(await hits(page)).toEqual([
    { start: 6720, n: 6720, lanes: ['C4'], tie: 10080 },
    { start: 10080, n: 3360, lanes: ['E4'], tie: 13440 },
  ]);
});

test('a bar a note holds over keeps its time signature', async ({ page }) => {
  await page.evaluate(() => {
    placeHit(6720, 6720, flag(lanes.findIndex(v => v.p === 60)), 0, 3360);
    barsTo(16800);
    setMeter(5, 4);
  });
  await expect(page.locator('#meterError')).toContainText('holds over this bar');
  expect(await page.evaluate(() => song().notes)).toMatchObject([{ at: 6720, n: 10080 }]);
});
