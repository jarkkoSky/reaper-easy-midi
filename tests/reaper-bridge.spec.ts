import { test, expect, type Page } from '@playwright/test';
import { spawn, type ChildProcess } from 'node:child_process';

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
