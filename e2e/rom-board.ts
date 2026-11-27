import { expect, type APIRequestContext, type Page } from '@playwright/test';
import { eq } from 'drizzle-orm';
import { getDb } from '@/db';
import { devices } from '@/db/schema/devices';
import type { RomState } from '@/lib/rom/state';
import { crc32 } from '@/lib/rom/recognise';
import { makeTestRom } from '@/lib/rom/test-rom';
import { synthDrop } from './drag-drop-helpers';
import { authHeader, pairDevice } from './device-helpers';

// A simulated ROM board over its own routes (register with kind 'rom', status with the `rom` object, poll with romAck,
// the WROM download): what the main-board firmware does, as far as the web side can tell. e2e/rom-boards.spec.ts.

export const FW = '1.0.0+gabc1234';

/** A synthetic Kickstart image (canonical, big-endian) and its crc, as the board reports it. */
export function rom(ver: number, rev: number, size: 262144 | 524288 = 262144) {
  const bytes = makeTestRom({ ver, rev, size });
  return { bytes, ver, rev, size, crc: crc32(bytes) };
}
export type TestRom = ReturnType<typeof rom>;

/** What the board reports for one image. */
export const imageOf = (r: TestRom) => ({ size: r.size, crc: r.crc, ver: r.ver, rev: r.rev });

/** Pair a board of kind 'rom' against the signed-in page's org. */
export const pairRomBoard = (page: Page, request: APIRequestContext, name = 'ROM board') => pairDevice(page, request, name, 'rom');

/** A status report as the firmware sends one: everything of a plain report plus the `rom` object. */
export function romReport(images: TestRom[], over: Partial<RomState> = {}): RomState {
  return {
    bus: 16, adapters: ['ok'], free: 1024 * 1024, running: 0, default: 0,
    images: images.map(imageOf), jobAck: 0, job: null, ...over,
  };
}

export async function reportRom(request: APIRequestContext, token: string, state: RomState) {
  const res = await request.post('/api/device/status', {
    headers: authHeader(token), data: { mountedSha256: null, firmwareVersion: FW, rom: state },
  });
  expect(res.status()).toBe(204);
}

/** One poll with the board's job cursor; `since` 0. A held poll (no job) answers 204 after up to 25 s. */
export async function pollRomJob(request: APIRequestContext, token: string, romAck: number) {
  const res = await request.get(`/api/device/poll?since=0&romAck=${romAck}`, { headers: authHeader(token), timeout: 40_000 });
  if (res.status() === 204) return null;
  expect(res.status()).toBe(200);
  const body = await res.json() as { romJob?: { seq: number; kind: string; args: Record<string, unknown> } };
  return body.romJob ?? null;
}

/** The board downloads a ROM as a WROM container. */
export async function fetchRom(request: APIRequestContext, token: string, sha256: string) {
  return request.get(`/api/device/rom/${sha256}`, { headers: authHeader(token) });
}

/** Drop ROM files from the computer on the ROM: pane of the open Files page (`side` is the pane showing ROM:). */
export async function dropRomFiles(page: Page, files: Array<{ name: string; bytes: Uint8Array }>, side: 'left' | 'right' = 'left') {
  // The pane must have its listing (its meta line): a drop before that is read as a drop on nothing.
  await expect(page.getByTestId(`pane-${side}-meta`)).toContainText('ROM', { timeout: 20_000 });
  await synthDrop(page, files.map((f) => ({ kind: 'file' as const, name: f.name, bytes: Array.from(f.bytes) })), `[data-testid="pane-${side}"]`);
}

/** Make the board's last contact look old (offline in the web's eyes). */
export async function ageBoard(deviceId: string, ms: number) {
  await getDb().update(devices).set({ lastSeenAt: new Date(Date.now() - ms) }).where(eq(devices.id, deviceId));
}
