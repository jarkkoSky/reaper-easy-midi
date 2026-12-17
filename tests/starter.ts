import type { Page } from '@playwright/test';

// The editor starts with no lanes. Most tests use the old starting point instead: 8 drum
// lanes, 8 keyboard lanes and a one-bar groove (hi-hat eighths, kick and snare), lane 4
// selected. It doesn't count as a change, so nothing is written to REAPER for it.
declare let lanes: unknown[];
declare let bars: unknown[];
declare let mask: bigint;
declare let synced: string | null;
declare function syncKey(): string;
declare function usePreset(i: number): void;
declare function draw(): void;
declare let historyList: unknown[];
declare let lanesChanged: boolean;

export async function loadStarter(page: Page) {
  await page.evaluate(() => {
    const before = synced === null ? null : syncKey();
    usePreset(0);
    const drums = lanes;
    usePreset(1);
    lanes = [...drums, ...lanes];
    const beat = 3360;
    bars = [[[beat / 2, 136n], [beat / 2, 8n], [beat / 2, 72n], [beat / 2, 8n], [beat / 2, 136n], [beat / 2, 8n]]];
    mask = 8n;
    historyList = [];
    lanesChanged = false;
    if (before !== null && synced === before) synced = syncKey();
    draw();
  });
}
