import { test, expect, type Page } from '@playwright/test';
import { spawn, type ChildProcess } from 'node:child_process';

// "Send to REAPER", both ways the page can reach REAPER:
// - inside the native extension, which defines window.easyMidiInsert(payload);
// - in REAPER's web interface, against tests/mock_reaper_server.py, which runs the real
//   Lua script (reaper/Easy Midi.lua) on a mock REAPER API. Needs lua5.4 or lua on PATH.

declare function song(): { notes: unknown[] };
declare function reaperPayload(): string;
declare function change(x: number): void;
declare function duration(i: number): void;
declare function add(rest: boolean): void;
declare let mask: bigint;

const confirmation = (page: Page) => page.locator('#confirmation');

test('the button stays hidden outside REAPER', async ({ page }) => {
  // Wait for the page's probe of REAPER's web interface to fail before checking.
  const probe = page.waitForResponse(r => r.url().includes('/_/GET/EXTSTATE/EasyMidi/bridge'));
  await page.goto('/');
  expect((await probe).status()).toBe(404);
  await expect(page.locator('#reaper')).toBeHidden();
});

test('the native extension receives the whole song', async ({ page }) => {
  await page.addInitScript(() => {
    const w = window as unknown as { easyMidiInsert: (p: string) => Promise<string>; sent: string[] };
    w.sent = [];
    w.easyMidiInsert = async payload => { w.sent.push(payload); return '9 notes on Drums'; };
  });
  await page.goto('/');
  await page.locator('#reaper').click();
  await expect(confirmation(page)).toHaveText('Inserted 9 notes on Drums in REAPER.');
  const sent = await page.evaluate(() => (window as unknown as { sent: string[] }).sent);
  expect(sent).toEqual([await page.evaluate(() => reaperPayload())]);
  expect(sent[0]).toMatch(/^easymidi 1\|ppq 3360\|bpm 100\|length 13440\|meter 0 4 4\|note 0 1680 9 /);
  expect(sent[0].split('|').filter(l => l.startsWith('note '))).toHaveLength(9);
});

test('an error from the native extension is shown', async ({ page }) => {
  await page.addInitScript(() => {
    (window as unknown as { easyMidiInsert: () => Promise<string> }).easyMidiInsert = () =>
      Promise.reject('A note is out of range.');
  });
  await page.goto('/');
  await page.locator('#reaper').click();
  await expect(confirmation(page)).toHaveText('REAPER: A note is out of range.');
});

test.describe('REAPER web interface', () => {
  let port = 0;
  let server: ChildProcess;
  test.beforeAll(async () => {
    port = 8731 + test.info().parallelIndex; // one server per worker, so repeats can run in parallel
    server = spawn('python3', ['tests/mock_reaper_server.py', String(port)], { stdio: 'inherit' });
    let exited = false;
    server.on('exit', () => { exited = true; });
    for (let i = 0; i < 50 && !exited; i++) {
      try { if ((await fetch(`http://127.0.0.1:${port}/easy_midi.html`)).ok) return; } catch {}
      await new Promise(r => setTimeout(r, 100));
    }
    throw new Error(`mock REAPER server did not start on port ${port}`);
  });
  test.afterAll(async () => {
    if (server.exitCode !== null) return;
    const gone = new Promise(r => server.once('exit', r));
    server.kill();
    await gone;
  });
  test.describe.configure({ mode: 'serial' });
  const inserted = async () => (await (await fetch(`http://127.0.0.1:${port}/inserted`)).json()) as number[][];

  test('loads the kit from the flat file name and inserts the default bar', async ({ page }) => {
    await page.goto(`http://127.0.0.1:${port}/easy_midi.html`);
    // acousticKit is a top-level const of kit.js, not a window property.
    expect(await page.evaluate('typeof acousticKit')).toBe('object');
    await page.locator('#reaper').click();
    await expect(confirmation(page)).toHaveText('Inserted 9 notes on Easy Midi in REAPER.');
    const notes = await inserted();
    expect(notes).toHaveLength(9);
    // 3360-tick eighth notes become 480 ticks in the 960 PPQ take.
    expect(notes[0][0]).toBe(0);
    expect(notes.some(n => n[0] === 480)).toBe(true);
  });

  test('sends a long pattern in several parts', async ({ page }) => {
    await page.goto(`http://127.0.0.1:${port}/easy_midi.html`);
    await page.evaluate(() => {
      for (let b = 0; b < 8; b++) {
        if (b) change(1);
        for (let s = 0; s < 16; s++) { mask = 7n; duration(4); add(false); }
      }
    });
    const before = (await inserted()).length;
    const want = await page.evaluate(() => song().notes.length);
    expect(await page.evaluate(() => reaperPayload().match(/.{1,900}/g)!.length)).toBeGreaterThan(1);
    await page.locator('#reaper').click();
    await expect(confirmation(page)).toHaveText(`Inserted ${want} notes on Easy Midi in REAPER.`);
    expect((await inserted()).length - before).toBe(want);
  });
});
