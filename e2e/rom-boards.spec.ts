import { test, expect, type APIRequestContext, type Page } from '@playwright/test';
import { eq } from 'drizzle-orm';
import { getDb } from '@/db';
import { romJobs } from '@/db/schema/roms';
import { splitWords, swap16 } from '@/lib/rom/test-rom';
import { createHash } from 'node:crypto';
import { signUpFresh } from './helpers';
import { cleanupSeeded } from './device-helpers';
import { dropRomFiles, fetchRom, pairRomBoard, pollRomJob, reportRom, rom, romReport, type TestRom } from './rom-board';

/**
 * ROM boards end to end (spec 2026-11-27-rom-boards-design): the ROM: library fed from the computer, a fake board
 * speaking the device routes (register kind 'rom', status with `rom`, poll with romAck, the WROM download), the ROM
 * board card on /devices and the ROM:/WIFIROM: volumes in Files. Nothing here reads a real Kickstart: the images are
 * synthetic (makeTestRom).
 */

test.afterAll(cleanupSeeded);
test.setTimeout(90_000);

const LIVE = { timeout: 20_000 };
const sha = (b: Uint8Array) => createHash('sha256').update(b).digest('hex');

// Three images on the board; a fourth only in ROM:.
const A = rom(40, 63);
const B = rom(39, 106);
const C = rom(45, 57);
const D = rom(47, 111);

const rowsOf = (page: Page, side: 'left' | 'right') => page.getByTestId(`pane-${side}`).locator('[data-testid="pane-row"]');
const paneRow = (page: Page, side: 'left' | 'right', name: string) =>
  page.getByTestId(`pane-${side}`).locator(`[data-testid="pane-row"][data-name="${name}"]`);

async function openFiles(page: Page, left: string, right: string, active: 'left' | 'right' = 'left') {
  await page.goto(`/files?${new URLSearchParams({ left, right, active })}`);
  await page.waitForFunction(() => {
    const el = document.querySelector('[data-testid="files-manager"]');
    return !!el && Object.keys(el).some((k) => k.startsWith('__reactProps$'));
  });
}

/** Drop `roms` (as file names -> canonical bytes) on ROM: and wait for them to be listed. */
async function fillLibrary(page: Page, roms: Array<[string, TestRom]>) {
  await openFiles(page, 'ROM:', 'STASH:');
  await dropRomFiles(page, roms.map(([name, r]) => ({ name, bytes: r.bytes })));
  for (const [name] of roms) await expect(paneRow(page, 'left', name.replace(/\.rom$/, ''))).toBeVisible(LIVE);
  // Synthetic ROMs are no official Kickstarts: their machine is set (16-bit) before any can reach a board.
  const list = await (await page.request.get('/api/roms')).json() as { roms: Array<{ id: string; busConfirmed: boolean }> };
  for (const r of list.roms.filter((x) => !x.busConfirmed)) {
    expect((await page.request.patch(`/api/roms/${r.id}`, { data: { bus: 16 } })).status()).toBe(200);
  }
  await page.reload();
}

/** A fresh org with a ROM board that reports A (running, default), B and C, and ROM: holding A and D. */
async function world(page: Page, request: APIRequestContext, over: Parameters<typeof romReport>[1] = {}) {
  await signUpFresh(page);
  const board = await pairRomBoard(page, request, 'ROM board');
  await fillLibrary(page, [['Kickstart A.rom', A], ['Kickstart D.rom', D]]);
  await reportRom(request, board.token, romReport([A, B, C], over));
  return board;
}

test('ROM: takes a Kickstart dropped from the computer in any layout, once', async ({ page }) => {
  await signUpFresh(page);
  await openFiles(page, 'ROM:', 'STASH:');
  // A byte-swapped dump (the other layout of the same ROM): normalised in the browser, listed once.
  await dropRomFiles(page, [{ name: 'Kickstart 40.63.rom', bytes: swap16(A.bytes) }]);
  await expect(paneRow(page, 'left', 'Kickstart 40.63')).toBeVisible(LIVE);
  await expect(rowsOf(page, 'left')).toHaveCount(1);
  await expect(page.getByTestId('pane-rom-version').first()).toHaveText('40.63');
  // No official Kickstart: its machine is not set until the person picks one (nothing chosen, Set waits).
  await expect(page.getByTestId('pane-rom-bus').first()).toHaveText('not set');
  await expect(page.getByTestId('pane-rom-bus-pick')).toHaveValue('');
  await expect(page.getByTestId('pane-rom-bus-confirm')).toBeDisabled();
  await page.getByTestId('pane-rom-bus-pick').selectOption('16');
  await page.getByTestId('pane-rom-bus-confirm').click();
  await expect(page.getByTestId('pane-rom-bus').first()).toHaveText('16-bit', LIVE);
  await expect(page.getByTestId('pane-rom-bus-set')).toHaveCount(0);

  // The canonical image of the same ROM hashes the same: it is "already in ROM:" and nothing new is listed.
  await dropRomFiles(page, [{ name: 'Kickstart 40.63 canonical.rom', bytes: A.bytes }]);
  await expect(page.getByText('Already in ROM:.')).toBeVisible(LIVE);
  await expect(rowsOf(page, 'left')).toHaveCount(1);

  // The listing says the same after a reload, and the library route agrees.
  await page.reload();
  await expect(rowsOf(page, 'left')).toHaveCount(1);
  const list = await (await page.request.get('/api/roms')).json() as { roms: Array<{ sha256: string; size: number }> };
  expect(list.roms).toHaveLength(1);
  expect(list.roms[0].sha256).toBe(sha(A.bytes));

  // A ROM is only ever added with its bytes: the old claim by hash is refused by the route.
  const claim = await page.request.post('/api/roms', { data: { sha256: sha(B.bytes), size: B.size, sourceName: 'x.rom' } });
  expect(claim.status()).toBe(415);

  // No ROM board in this org: the WIFIROM: device is not offered.
  await expect(page.getByTestId('files-dev-ROM')).toBeVisible();
  await expect(page.getByTestId('files-dev-WIFIROM')).toHaveCount(0);
});

test('ROM: joins two dropped halves into one ROM, and refuses a lone half with the reason', async ({ page }) => {
  await signUpFresh(page);
  await openFiles(page, 'ROM:', 'STASH:');
  const [hi, lo] = splitWords(B.bytes);
  // One half alone is no Kickstart: refused, said why, nothing listed.
  await dropRomFiles(page, [{ name: 'kick-hi.bin', bytes: hi }]);
  await expect(page.getByText('Nothing was added to ROM:.')).toBeVisible(LIVE);
  await expect(page.getByText(/kick-hi\.bin: .*copy both halves together/)).toBeVisible();
  await expect(rowsOf(page, 'left')).toHaveCount(0);
  // Both halves together (either order): one ROM, the canonical image.
  await dropRomFiles(page, [{ name: 'kick-lo.bin', bytes: lo }, { name: 'kick-hi.bin', bytes: hi }]);
  await expect(rowsOf(page, 'left')).toHaveCount(1, LIVE);
  const list = await (await page.request.get('/api/roms')).json() as { roms: Array<{ sha256: string }> };
  expect(list.roms.map((r) => r.sha256)).toEqual([sha(B.bytes)]);
});

test('a ROM board shows its card: images in menu order, the default starred, the running one tagged', async ({ page, request }) => {
  const { deviceId } = await world(page, request);
  await page.goto('/devices');
  const card = page.getByTestId(`rom-card-${deviceId}`);
  await expect(card).toBeVisible(LIVE);
  const rows = card.getByTestId('rom-row');
  await expect(rows).toHaveCount(3);
  await expect(rows.nth(0)).toContainText('Kickstart A');          // the ROM: name, A is in the library
  await expect(rows.nth(0)).toContainText('★');
  await expect(rows.nth(0)).toContainText('running');
  await expect(rows.nth(0)).toHaveAttribute('data-default', 'true');
  await expect(rows.nth(0)).toHaveAttribute('data-running', 'true');
  await expect(rows.nth(1)).toContainText('Kickstart 39.106');     // not in ROM:, named from its version
  await expect(rows.nth(1)).toContainText('not in ROM:');
  await expect(rows.nth(1)).not.toContainText('★');
  await expect(rows.nth(2)).not.toContainText('running');
  await expect(page.getByTestId(`rom-header-${deviceId}`)).toHaveText('Running Kickstart A ★ · 16-bit · 1 adapter');
  await expect(card).not.toContainText('Board is offline');
  await expect(card).not.toContainText('Amiga is off');
});

test('copy ROM: -> board is an add job; the board fetches the WROM, reports it, the card offers a restart', async ({ page, request }) => {
  const { deviceId, token } = await world(page, request);
  await openFiles(page, 'ROM:', `WIFIROM:/${deviceId}`);
  await expect(page.getByTestId('files-dev-WIFIROM')).toBeVisible();
  await expect(rowsOf(page, 'right')).toHaveCount(3, LIVE);
  // The board volume lists its images with their place in the Amiga's menu.
  await expect(page.getByTestId('pane-right').getByTestId('pane-rom-menu')).toHaveText(['1', '2', '3']);

  await paneRow(page, 'left', 'Kickstart D').click();
  await page.getByTestId('files-copy').click();

  // The board's poll gets the job.
  const job = await pollRomJob(request, token, 0);
  expect(job).toMatchObject({ seq: 1, kind: 'add', args: { sha256: sha(D.bytes), size: D.size, bus: 16 } });

  // It fetches the image: a WROM container (not the raw bytes); another board's ROM would be a 404.
  const got = await fetchRom(request, token, sha(D.bytes));
  expect(got.status()).toBe(200);
  expect((await got.body()).length).toBeGreaterThan(D.size);
  expect((await fetchRom(request, token, sha(B.bytes))).status()).toBe(404);

  // The card shows it in flight, then the report settles the job and adds the image.
  await page.goto('/devices');
  await expect(page.getByTestId('rom-row-adding')).toContainText('Adding Kickstart D', LIVE);
  await reportRom(request, token, romReport([A, B, C, D], { jobAck: 1, free: 512 * 1024, job: { seq: 1, ok: true, error: null, index: 3 } }));
  const strip = page.getByTestId(`rom-restart-offer-${deviceId}`);
  await expect(strip).toContainText('Kickstart D is on the board. Restart the Amiga into it?', LIVE);
  await expect(page.getByTestId(`rom-card-${deviceId}`).getByTestId('rom-row')).toHaveCount(4);

  // Restart now: the next poll carries a restart with that crc. The default star stays where it was.
  await strip.getByRole('button', { name: 'Restart now' }).click();
  // The add being done queued the boot menu again first (status route sendMenuAfterAdd: the new ROM's name), so the
  // restart comes after it.
  expect(await pollRomJob(request, token, 1)).toMatchObject({ seq: 2, kind: 'menu' });
  const restart = await pollRomJob(request, token, 2);
  expect(restart).toMatchObject({ seq: 3, kind: 'restart', args: { crc: D.crc, size: D.size } });
  await expect(page.getByTestId(`rom-restart-offer-${deviceId}`)).toHaveCount(0);
  const rows = page.getByTestId(`rom-card-${deviceId}`).getByTestId('rom-row');
  await expect(rows.nth(0)).toHaveAttribute('data-default', 'true');
  await expect(page.locator('[data-testid="rom-row"][data-default="true"]')).toHaveCount(1);
  // The board restarts into it: nothing in flight, so the card stops refreshing before the page closes.
  await reportRom(request, token, romReport([A, B, C, D], { running: 3, jobAck: 3, job: { seq: 3, ok: true, error: null, index: null } }));
  await expect(page.getByTestId(`rom-card-${deviceId}`).getByTestId('rom-row-doing')).toHaveCount(0, LIVE);
});

test('Files shows a copy onto a board live: Waiting for the board, Copying…, then the listed row', async ({ page, request }) => {
  const { deviceId, token } = await world(page, request);
  await openFiles(page, 'ROM:', `WIFIROM:/${deviceId}`);
  await expect(rowsOf(page, 'right')).toHaveCount(3, LIVE);
  await paneRow(page, 'left', 'Kickstart D').click();
  await page.getByTestId('files-copy').click();

  // At once: a row for the incoming ROM, waiting for the board (it has not polled yet). Nothing to pick on it.
  const incoming = paneRow(page, 'right', 'Kickstart D');
  await expect(incoming.getByTestId('pane-rom-job')).toHaveText('Waiting for the board', LIVE);
  await expect(incoming.getByRole('checkbox')).toBeDisabled();
  // Select all passes over it: the listed three are picked, the header box reads all, the stand-in is not.
  await page.getByTestId('pane-right-pick-all').check();
  await expect(page.getByTestId('pane-right-pick-all')).toBeChecked();
  await expect(incoming.getByRole('checkbox')).not.toBeChecked();
  await expect(page.getByTestId('pane-right-foot')).toContainText('3 of 4 selected');
  await page.getByTestId('pane-right-pick-all').uncheck();
  await expect(page.getByText(/Queued .* for the board/)).toHaveCount(0);   // the row says it, not a toast

  // The board's poll takes the job (sent): the row follows within a few seconds.
  expect(await pollRomJob(request, token, 0)).toMatchObject({ seq: 1, kind: 'add' });
  await expect(incoming.getByTestId('pane-rom-job')).toHaveText('Copying…', LIVE);

  // The board reports it: the row becomes the listed image, in its menu place, with nothing more to say.
  await reportRom(request, token, romReport([A, B, C, D], { jobAck: 1, job: { seq: 1, ok: true, error: null, index: 3 } }));
  await expect(incoming.getByTestId('pane-rom-job')).toHaveCount(0, LIVE);
  await expect(rowsOf(page, 'right')).toHaveCount(4);
  await expect(page.getByTestId('pane-right').getByTestId('pane-rom-menu')).toHaveText(['1', '2', '3', '4']);
  await expect(incoming.getByRole('checkbox')).toBeEnabled();
  // ROM: says where D sits now too.
  await expect(paneRow(page, 'left', 'Kickstart D')).toContainText('on ROM board', LIVE);
});

test('a failed add says why on its row, and Try again queues it afresh', async ({ page, request }) => {
  const { deviceId, token } = await world(page, request);
  await openFiles(page, 'ROM:', `WIFIROM:/${deviceId}`);
  await expect(rowsOf(page, 'right')).toHaveCount(3, LIVE);
  await paneRow(page, 'left', 'Kickstart D').click();
  await page.getByTestId('files-copy').click();
  const incoming = paneRow(page, 'right', 'Kickstart D');
  await expect(incoming.getByTestId('pane-rom-job')).toHaveText('Waiting for the board', LIVE);
  expect(await pollRomJob(request, token, 0)).toMatchObject({ seq: 1, kind: 'add' });

  // The board could not write it.
  await reportRom(request, token, romReport([A, B, C], { jobAck: 1, job: { seq: 1, ok: false, error: 'no_room', index: null } }));
  await expect(incoming.getByTestId('pane-rom-job')).toHaveText('Failed: Not enough room left on the board', LIVE);
  await expect(incoming.getByTestId('pane-rom-job')).toHaveAttribute('data-state', 'failed');

  // Try again: a fresh add job, and the row is waiting again.
  await incoming.getByTestId('pane-rom-retry').click();
  await expect(incoming.getByTestId('pane-rom-job')).toHaveText('Waiting for the board', LIVE);
  expect(await pollRomJob(request, token, 1)).toMatchObject({ seq: 2, kind: 'add', args: { sha256: sha(D.bytes) } });
  await expect(incoming.getByTestId('pane-rom-job')).toHaveText('Copying…', LIVE);
  expect(await getDb().select().from(romJobs).where(eq(romJobs.deviceId, deviceId))).toHaveLength(2);
});

test('a delete on a board volume reads "Removing…" on its row until the board drops it', async ({ page, request }) => {
  const { deviceId, token } = await world(page, request);
  await openFiles(page, 'ROM:', `WIFIROM:/${deviceId}`, 'right');
  const row = paneRow(page, 'right', 'Kickstart 39.106');
  await row.click();
  await page.getByTestId('files-delete').click();
  await page.getByTestId('files-delete-confirm').click();
  await expect(row.getByTestId('pane-rom-job')).toHaveText('Removing…', LIVE);
  expect(await pollRomJob(request, token, 0)).toMatchObject({ seq: 1, kind: 'remove', args: { crc: B.crc, size: B.size } });
  await reportRom(request, token, romReport([A, C], { jobAck: 1, job: { seq: 1, ok: true, error: null, index: null } }));
  await expect(row).toHaveCount(0, LIVE);
  await expect(rowsOf(page, 'right')).toHaveCount(2);
});

test('Arrange: drag and the arrows reorder, Save sends one arrange job, a new default from the Amiga drops the draft', async ({ page, request }) => {
  const { deviceId, token } = await world(page, request);
  await page.goto('/devices');
  const card = page.getByTestId(`rom-card-${deviceId}`);
  const rows = card.getByTestId('rom-row');
  await expect(rows).toHaveCount(3, LIVE);
  const order = async () => rows.evaluateAll((els) => els.map((e) => (e as HTMLElement).dataset.crc));

  await card.getByTestId(`rom-arrange-${deviceId}`).click();
  // Drag row 3 to the top (HTML5 drag and drop on the rows).
  await rows.nth(2).dragTo(rows.nth(0));
  await expect.poll(order).toEqual([C.crc, A.crc, B.crc]);
  const bar = page.getByTestId(`rom-pending-${deviceId}`);
  await expect(bar).toContainText('moved to 1');
  // Undo puts it back; the arrows do the same move.
  await page.getByTestId(`rom-undo-${deviceId}`).click();
  await expect(bar).toHaveCount(0);
  await expect.poll(order).toEqual([A.crc, B.crc, C.crc]);
  await card.getByRole('button', { name: /Move .* up/ }).nth(2).click();
  await card.getByRole('button', { name: /Move .* up/ }).nth(1).click();
  await expect.poll(order).toEqual([C.crc, A.crc, B.crc]);

  // Save to adapter: one arrange job with that order and the unchanged default.
  await page.getByTestId(`rom-save-${deviceId}`).click();
  const job = await pollRomJob(request, token, 0);
  expect(job).toMatchObject({ seq: 1, kind: 'arrange' });
  expect(job!.args).toEqual({ order: [C, A, B].map((r) => ({ crc: r.crc, size: r.size })), default: { crc: A.crc, size: A.size } });

  // The board does it and reports the new order.
  // The card's own refresh (every 3 s while a job is on its way) picks it up: no page.reload() racing that refresh, which
  // would cut its server render short (Next logs "The destination stream closed early").
  await reportRom(request, token, romReport([C, A, B], { running: 1, default: 1, jobAck: 1, job: { seq: 1, ok: true, error: null, index: null } }));
  await expect(card.getByText('Saving to adapter…')).toHaveCount(0, LIVE);
  await expect.poll(order).toEqual([C.crc, A.crc, B.crc]);
  await expect(bar).toHaveCount(0);

  // A new draft; then the Amiga's menu makes another image the default: the draft is dropped, never sent.
  await card.getByTestId(`rom-arrange-${deviceId}`).click();
  await card.getByRole('button', { name: /Move .* down/ }).nth(0).click();
  await expect(bar).toBeVisible();
  await reportRom(request, token, romReport([C, A, B], { running: 1, default: 2, jobAck: 1 }));
  await expect(bar).toHaveCount(0, { timeout: 30_000 });
  await expect.poll(order).toEqual([C.crc, A.crc, B.crc]);
  expect(await getDb().select().from(romJobs).where(eq(romJobs.deviceId, deviceId))).toHaveLength(1);
});

test('a board whose adapter is unpowered reads "Amiga is off": card, volume, and jobs are refused', async ({ page, request }) => {
  const { deviceId, token } = await world(page, request);
  await reportRom(request, token, romReport([A, B, C], { adapters: ['unpowered'] }));
  await page.goto('/devices');
  const card = page.getByTestId(`rom-card-${deviceId}`);
  await expect(page.getByTestId(`rom-offline-${deviceId}`)).toContainText('Amiga is off', LIVE);
  await expect(card.getByTestId(`rom-add-${deviceId}`)).toBeDisabled();
  await expect(card.getByTestId(`rom-arrange-${deviceId}`)).toBeDisabled();
  await expect(card.getByTestId('rom-row')).toHaveCount(3);   // what it last reported

  // The jobs route refuses with a reason; nothing is queued for later.
  const res = await page.request.post(`/api/devices/${deviceId}/rom-jobs`, { data: { kind: 'restart', args: { crc: B.crc, size: B.size } } });
  expect(res.status()).toBe(409);
  expect(await res.json()).toEqual({ reason: 'amiga_off' });
  expect(await getDb().select().from(romJobs).where(eq(romJobs.deviceId, deviceId))).toHaveLength(0);

  // The volume says it, and a copy onto it is refused in words.
  await openFiles(page, 'ROM:', `WIFIROM:/${deviceId}`);
  await expect(page.getByTestId('pane-right-readonly')).toContainText('Amiga is off', LIVE);
  await paneRow(page, 'left', 'Kickstart D').click();
  // Copy is off, and says why (its hint), rather than queueing a job the board cannot do.
  const copy = page.getByTestId('files-copy');
  await expect(copy).toHaveAttribute('aria-disabled', 'true');
  await expect(copy).toHaveAttribute('title', /Amiga is off/);
  expect(await getDb().select().from(romJobs).where(eq(romJobs.deviceId, deviceId))).toHaveLength(0);

  // And the board list marks the board.
  await openFiles(page, 'ROM:', 'WIFIROM:');
  await expect(paneRow(page, 'right', 'ROM board')).toContainText('Amiga is off', LIVE);
});

test('a job the board never answers reads "expired" after five minutes, with Try again', async ({ page, request }) => {
  const { deviceId, token } = await world(page, request);
  const res = await page.request.post(`/api/devices/${deviceId}/rom-jobs`, { data: { kind: 'restart', args: { crc: B.crc, size: B.size } } });
  expect(res.status()).toBe(200);
  // The board is asked for it (state sent) but never reports back.
  expect(await pollRomJob(request, token, 0)).toMatchObject({ seq: 1, kind: 'restart' });
  await page.goto('/devices');
  const card = page.getByTestId(`rom-card-${deviceId}`);
  await expect(card.getByTestId('rom-row-doing')).toContainText('Restarting…', LIVE);
  expect(await getDb().select().from(romJobs).where(eq(romJobs.deviceId, deviceId)).then((r) => r[0].state)).toBe('sent');

  // Five minutes and a bit later (the clock is the row's created_at), the page reads it as expired.
  // The card's own refresh reads it (no reload racing that refresh, as above).
  await getDb().update(romJobs).set({ createdAt: new Date(Date.now() - 6 * 60_000) }).where(eq(romJobs.deviceId, deviceId));
  const problem = page.getByTestId(`rom-problem-${deviceId}`);
  await expect(problem).toContainText('did not answer within 5 minutes', LIVE);
  await expect(card.getByTestId('rom-row-doing')).toHaveCount(0);

  // The board's next poll does not get it, and its report cannot revive it.
  await reportRom(request, token, romReport([A, B, C]));
  const again = await request.get('/api/device/poll?since=0&romAck=0', { headers: { Authorization: `Bearer ${token}` }, timeout: 40_000 });
  expect(again.status() === 204 || !(await again.json()).romJob).toBeTruthy();

  // Try again queues a fresh job (seq 2) for the board.
  await problem.getByTestId(`rom-try-again-${deviceId}`).click();
  expect(await pollRomJob(request, token, 0)).toMatchObject({ seq: 2, kind: 'restart', args: { crc: B.crc, size: B.size } });
  // The board does it. With nothing left in flight the card stops refreshing itself (router.refresh every 3 s), so the
  // page does not close in the middle of one (Next then logs "The destination stream closed early").
  await reportRom(request, token, romReport([A, B, C], { running: 1, jobAck: 2, job: { seq: 2, ok: true, error: null, index: null } }));
  await expect(card.getByTestId('rom-row-doing')).toHaveCount(0, LIVE);
});
