import { test, expect, type Page } from '@playwright/test';

// In REAPER the extension answers window.easyMidiFitHeight(px) by resizing its window. Here the
// viewport stands in for that window: like the extension, the mock answers at once and the
// window resizes a little later.
declare function usePreset(i: number): void;

const fitWindow = async (page: Page) => {
  const asked: number[] = [];
  await page.exposeFunction('easyMidiFitHeight', async (height: number) => {
    asked.push(height);
    setTimeout(() => page.setViewportSize({ width: 1280, height }).catch(() => {}), 60);
    return height;
  });
  await page.setViewportSize({ width: 1280, height: 820 });
  await page.goto('/');
  return asked;
};

// Room left under the transport bar: zero when the window fits the editor.
const emptyRoom = (page: Page) =>
  page.evaluate(() => innerHeight - document.querySelector('.transport')!.getBoundingClientRect().bottom);

test('in REAPER the window starts fitted to the editor, with no empty room', async ({ page }) => {
  const asked = await fitWindow(page);
  await expect.poll(() => asked.length).toBeGreaterThan(0);
  await expect(page.getByRole('group', { name: 'Start with' })).toBeVisible();
  await expect.poll(() => page.viewportSize()!.height).toBeLessThan(400);
  // Under the prompt, at most the lanes area's own minimum height (three short rows) is left.
  const { gap, room } = await page.evaluate(() => ({
    gap: document.querySelector('.dock')!.getBoundingClientRect().top - document.querySelector('#tracks')!.getBoundingClientRect().top,
    room: 3 * parseFloat(getComputedStyle(document.documentElement).getPropertyValue('--minrow')),
  }));
  expect(gap).toBeLessThanOrEqual(Math.max(room, await page.locator('#tracks .presets').evaluate(e => e.getBoundingClientRect().height)) + 2);
  expect(Math.abs(await emptyRoom(page))).toBeLessThanOrEqual(1);
});

test('the window grows for lanes and dialogs, and stops fitting once the user sizes it', async ({ page }) => {
  const asked = await fitWindow(page);
  await expect.poll(() => page.viewportSize()!.height).toBeLessThan(400);
  const empty = page.viewportSize()!.height;

  // Eight drum lanes, all at full height and none hidden.
  await page.evaluate(() => usePreset(0));
  await expect.poll(() => page.viewportSize()!.height).toBeGreaterThan(empty + 300);
  const lanes = page.locator('#tracks .lane');
  await expect(lanes).toHaveCount(8);
  const rows = await lanes.evaluateAll(els => els.map(e => Math.round(e.getBoundingClientRect().height)));
  const fullRow = await page.evaluate(() => parseFloat(getComputedStyle(document.documentElement).getPropertyValue('--row')));
  expect(Math.min(...rows)).toBeGreaterThanOrEqual(fullRow - 1);
  await expect(lanes.last()).toBeInViewport({ ratio: 1 });
  const fitted = page.viewportSize()!.height;
  expect(Math.abs(await emptyRoom(page))).toBeLessThanOrEqual(1);

  // Help is long: the window grows to at most 600 px for it (the rest scrolls), and shrinks back after.
  await page.getByRole('button', { name: 'Help' }).click();
  await expect.poll(() => page.viewportSize()!.height).toBe(Math.max(fitted, 600));
  await page.keyboard.press('Escape');
  await expect.poll(() => page.viewportSize()!.height).toBe(fitted);

  // Back to no lanes: the window shrinks, and grows again while the Add lane dialog is open.
  await page.evaluate(() => usePreset(-1));
  await expect.poll(() => page.viewportSize()!.height).toBeLessThan(400);
  const small = page.viewportSize()!.height;
  await page.getByRole('button', { name: 'Empty · add lanes yourself' }).click();
  await expect.poll(() => page.viewportSize()!.height).toBeGreaterThan(small + 100);
  const dialog = page.getByRole('dialog', { name: 'Add lane' });
  expect(await dialog.evaluate(d => d.scrollHeight <= d.clientHeight)).toBe(true); // nothing to scroll
  await page.keyboard.press('Escape');
  await expect.poll(() => page.viewportSize()!.height).toBe(small);
  await page.evaluate(() => usePreset(0));
  await expect.poll(() => page.viewportSize()!.height).toBe(fitted);

  // Two fits in a row (empty, then drums again): the late resize for the first isn't the user's.
  await page.evaluate(async () => {
    usePreset(-1);
    await new Promise(r => requestAnimationFrame(() => setTimeout(r, 20)));
    usePreset(0);
  });
  await page.waitForTimeout(400);
  expect(page.viewportSize()!.height).toBe(fitted);
  await page.evaluate(() => usePreset(-1));
  await expect.poll(() => page.viewportSize()!.height).toBe(small);
  await page.evaluate(() => usePreset(0));
  await expect.poll(() => page.viewportSize()!.height).toBe(fitted);

  // The user makes the window taller: the editor no longer resizes it, and the lanes take the room.
  const before = asked.length;
  await page.setViewportSize({ width: 1280, height: fitted + 200 });
  await page.evaluate(() => usePreset(1));
  await page.waitForTimeout(300);
  expect(asked.length).toBe(before);
  expect(page.viewportSize()!.height).toBe(fitted + 200);
});

test('the web page never asks for a window size', async ({ page }) => {
  await page.goto('/');
  await expect(page.getByRole('group', { name: 'Start with' })).toBeVisible();
  expect(await page.evaluate(() => typeof (window as any).easyMidiFitHeight)).toBe('undefined');
  expect(Math.abs(await emptyRoom(page))).toBeLessThanOrEqual(1); // the page still fills the browser
});
