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
declare function pitchName(p: number): string;
declare function draw(): void;
declare let historyList: unknown[];
declare let lanesChanged: boolean;

export async function loadStarter(page: Page) {
  await page.evaluate(() => {
    const before = synced === null ? null : syncKey();
    usePreset(0);
    lanes = [...lanes, ...[72, 71, 69, 67, 65, 64, 62, 60].map(p => ({ kind: 1, p, name: pitchName(p), carried: false }))];
    const beat = 3360;
    bars = [[[beat / 2, 136n], [beat / 2, 8n], [beat / 2, 72n], [beat / 2, 8n], [beat / 2, 136n], [beat / 2, 8n]]];
    mask = 8n;
    historyList = [];
    lanesChanged = false;
    if (before !== null && synced === before) synced = syncKey();
    draw();
  });
}

// Eight keyboard lanes, C5 down to C4 (the Keyboard preset is now the full 88 keys), C5 selected.
export async function loadKeys(page: Page) {
  await page.evaluate(() => {
    lanes = [72, 71, 69, 67, 65, 64, 62, 60].map(p => ({ kind: 1, p, name: pitchName(p), carried: false }));
    mask = 1n;
    historyList = [];
    draw();
  });
}
