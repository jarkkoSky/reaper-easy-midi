import { test, expect, type Page } from '@playwright/test';
import { loadStarter } from './starter';

// In REAPER the lanes' M and S buttons silence notes in the item itself (written as muted notes,
// with the mix kept alongside), so REAPER's playback follows them. Notes you write or pick play
// through the track's instrument (window.easyMidiPreview) instead of the editor's own sounds.

declare function openReaperItem(changed?: boolean): Promise<void>;
declare function playPitch(...args: unknown[]): void;

type Fake = { writes: string[]; previews: number[][]; played: number; answer: string };
const fake = (page: Page) => page.evaluate(() => (window as unknown as { reaper: Fake }).reaper);
const lastWrite = async (page: Page) => (await fake(page)).writes.at(-1) ?? '';
const notesOf = (payload: string) => payload.split('|').filter(l => l.startsWith('note '));

test.beforeEach(async ({ page }) => {
  await page.addInitScript(() => {
    const w = window as unknown as Record<string, unknown> & { reaper: Fake };
    w.reaper = { writes: [], previews: [], played: 0, answer: 'track' };
    w.easyMidiSync = w.easyMidiNewItem = async (payload: string) => { w.reaper.writes.push(payload); return 'Drums · 1 notes'; };
    w.easyMidiPreview = async (...args: number[]) => { w.reaper.previews.push(args); return w.reaper.answer; };
  });
  await page.goto('/');
  await expect(page.locator('#reaperStatus')).toHaveText('Changes go to REAPER');
  await loadStarter(page);
  // Counts the editor's own sounds.
  await page.evaluate(() => {
    const own = playPitch;
    (window as unknown as { playPitch: typeof playPitch }).playPitch = (...args: unknown[]) => { (window as unknown as { reaper: Fake }).reaper.played++; own(...args); };
  });
});

test('muting or soloing a lane writes its notes muted into the REAPER item', async ({ page }) => {
  // A first change, so there is an item: one more kick.
  await page.evaluate(() => { (window as unknown as { mask: bigint }).mask = 128n; });
  await page.keyboard.press('Enter');
  await expect.poll(() => lastWrite(page)).toContain('note ');
  expect(await lastWrite(page)).not.toContain('|mix');

  await page.locator('button[title="mute Snare"]').click();
  await expect.poll(() => lastWrite(page)).toContain('|mix m9:38|');
  let notes = notesOf(await lastWrite(page));
  expect(notes.filter(l => l.split(' ')[4] === '38').every(l => l.split(' ').length === 7 && l.endsWith(' 1'))).toBe(true);
  expect(notes.filter(l => l.split(' ')[4] !== '38').every(l => l.split(' ').length === 6)).toBe(true);

  // Solo the kick as well: everything but the kick is silenced.
  await page.locator('button[title="solo Kick"]').click();
  await expect.poll(() => lastWrite(page)).toContain('|mix m9:38 s9:36|');
  notes = notesOf(await lastWrite(page));
  expect(notes.filter(l => l.split(' ')[4] === '36').every(l => l.split(' ').length === 6)).toBe(true);
  expect(notes.filter(l => l.split(' ')[4] !== '36').every(l => l.endsWith(' 1'))).toBe(true);

  // Off again: plain notes and no mix.
  await page.locator('button[title="solo Kick"]').click();
  await page.locator('button[title="mute Snare"]').click();
  await expect.poll(() => lastWrite(page)).not.toContain('|mix');
  expect(notesOf(await lastWrite(page)).every(l => l.split(' ').length === 6)).toBe(true);
});

test('an item opened from REAPER brings back its mute and solo, without writing', async ({ page }) => {
  const item = 'easymidi 1|ppq 3360|length 13440|meter 0 4 4|mix m9:38 s9:42 m9:41|note 0 1680 9 36 100 1|note 3360 1680 9 38 100 1|note 1680 1680 9 42 100|skipped 0|track {t1}|where Drums';
  await page.evaluate(item => { (window as unknown as Record<string, unknown>).easyMidiOpenItem = async () => item; }, item);
  await page.evaluate(() => openReaperItem());
  await expect(page.locator('#reaperStatus')).toContainText('Editing in REAPER: Drums · 3 notes');
  await expect(page.locator('button[title="mute Snare"]')).toHaveAttribute('aria-pressed', 'true');
  await expect(page.locator('button[title="solo Closed hat"]')).toHaveAttribute('aria-pressed', 'true');
  await expect(page.locator('button[title="mute Floor tom"]')).toHaveAttribute('aria-pressed', 'true');
  await expect(page.locator('button[title="mute Kick"]')).toHaveAttribute('aria-pressed', 'false');
  await expect(page.locator('button[title="solo Kick"]')).toHaveAttribute('aria-pressed', 'false');
  // The muted notes are the editor's own notes, not left out.
  await expect(page.locator('#guide')).toHaveText('');
  await page.waitForTimeout(300);
  expect((await fake(page)).writes).toEqual([]);

  // Another item without a mix: no lane stays muted from the one before.
  const plain = item.replace(/\|mix [^|]*/, '').replace(/ 1\|/g, '|');
  await page.evaluate(plain => { (window as unknown as Record<string, unknown>).easyMidiOpenItem = async () => plain; }, plain);
  await page.evaluate(() => openReaperItem());
  await expect(page.locator('button[title="mute Snare"]')).toHaveAttribute('aria-pressed', 'false');
  await expect(page.locator('button[title="solo Closed hat"]')).toHaveAttribute('aria-pressed', 'false');
});

test('notes you pick play through the track\'s instrument in REAPER', async ({ page }) => {
  await page.locator('.laneName', { hasText: /^\d*Snare$/ }).click();
  await expect.poll(async () => (await fake(page)).previews.length).toBe(1);
  const [chan, pitch, vel, seconds, volume] = (await fake(page)).previews[0];
  expect([chan, pitch, vel]).toEqual([9, 38, 100]);
  expect(seconds).toBeGreaterThan(0);
  expect(volume).toBeGreaterThan(0);
  expect((await fake(page)).played).toBe(0);

  // No instrument on the track: the editor plays its own sound.
  await page.evaluate(() => { (window as unknown as { reaper: Fake }).reaper.answer = 'none'; });
  await page.locator('.laneName', { hasText: /^\d*Kick$/ }).click();
  await expect.poll(async () => (await fake(page)).played).toBe(1);

  // A muted lane stays silent.
  await page.evaluate(() => { (window as unknown as { reaper: Fake }).reaper.answer = 'track'; });
  await page.locator('button[title="mute Ride"]').click();
  const before = (await fake(page)).previews.length;
  await page.locator('.laneName', { hasText: /^\d*Ride$/ }).click();
  await page.waitForTimeout(200);
  expect((await fake(page)).previews.length).toBe(before);
});

test('notes unmuted in REAPER turn mute and solo off, and the rest are unmuted too', async ({ page }) => {
  // Snare muted here, but one of its notes came back unmuted: changed in REAPER.
  const item = 'easymidi 1|ppq 3360|length 13440|meter 0 4 4|mix m9:38|note 0 1680 9 36 100|note 3360 1680 9 38 100|note 10080 1680 9 38 100 1|skipped 0|track {t1}|where Drums';
  await page.evaluate(item => { (window as unknown as Record<string, unknown>).easyMidiOpenItem = async () => item; }, item);
  await page.evaluate(() => openReaperItem());
  await expect(page.locator('#guide')).toContainText('mute and solo are off');
  await expect(page.locator('button[title="mute Snare"]')).toHaveAttribute('aria-pressed', 'false');
  await expect.poll(() => lastWrite(page)).toContain('note ');
  expect(await lastWrite(page)).not.toContain('|mix');
  expect(notesOf(await lastWrite(page)).every(l => l.split(' ').length === 6)).toBe(true);
});

test('undo leaves mute and solo as they are', async ({ page }) => {
  await page.evaluate(() => { (window as unknown as { mask: bigint }).mask = 128n; });
  await page.keyboard.press('Enter');
  await page.locator('button[title="mute Snare"]').click();
  await expect.poll(() => lastWrite(page)).toContain('|mix m9:38|');
  await page.keyboard.press('Backspace');
  await expect(page.locator('button[title="mute Snare"]')).toHaveAttribute('aria-pressed', 'true');
  await page.waitForTimeout(300);
  expect(await lastWrite(page)).toContain('|mix m9:38|');
});
