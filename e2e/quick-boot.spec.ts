import { test, expect, type APIRequestContext } from '@playwright/test';
import { createHash } from 'node:crypto';
import { eq } from 'drizzle-orm';
import { getDb } from '@/db';
import { devices } from '@/db/schema/devices';
import { blobs, disks, entitlements } from '@/db/schema/catalog';
import { signUpFresh, runTag } from './helpers';
import { pairDevice, seedDisk, cleanupSeeded, authHeader, hydrated } from './device-helpers';

/**
 * Quick boot (spec docs/superpowers/specs/2026-12-01-quick-boot-design.md): a board that sends ?qb= can hold one disk
 * in its flash. The card's DF0 box offers "Set as quick boot disk"; the Quick boot row says Empty, or the disk with
 * "Saving to board…" until the board's qb names it and "Stored on board" after, "A newer version exists" with Update,
 * and Remove. A power-on from the slot (qbOn) puts the disk in DF0, and the card says "Quick boot · read-only".
 */
test.afterAll(cleanupSeeded);

const sha = (s: string) => createHash('sha256').update(s).digest('hex');
const row = async (id: string) => (await getDb().select().from(devices).where(eq(devices.id, id)))[0]!;
/** A board's poll that resolves at once: since=999 is ahead of any version here (the route answers at once), since=0
 *  against a moved desired version, or a moved quick boot cursor. */
async function poll(request: APIRequestContext, token: string, qs: string) {
  const res = await request.get(`/api/device/poll?${qs}`, { headers: authHeader(token) });
  expect(res.status()).toBe(200);
  return res.json();
}
/** The board holds what is desired (a status report), so the card reads converged. */
async function holds(request: APIRequestContext, token: string, mountedSha256: string, mountedDiskId: string) {
  const res = await request.post('/api/device/status', {
    headers: authHeader(token), data: { mountedSha256, mountedDiskId, firmwareVersion: '1.26.0+ge2e' },
  });
  expect(res.status()).toBe(204);
}

test('a board that never sent qb gets no Quick boot row and no Set button; the route refuses it', async ({ page, request }) => {
  const { orgId } = await signUpFresh(page);
  const { deviceId, token } = await pairDevice(page, request, 'No Slot');
  const tag = runTag();
  const S = sha(`${tag}-plain`);
  const { diskId } = await seedDisk(orgId, { title: `Plain-${tag}`, diskNo: 1, sha256: S });
  expect((await page.request.post(`/api/devices/${deviceId}/mount`, { data: { diskId } })).status()).toBe(200);
  await holds(request, token, S, diskId);
  await page.goto('/devices');
  await expect(page.getByTestId(`device-${deviceId}`)).toHaveAttribute('data-state', 'converged');
  await expect(page.getByTestId(`quick-boot-${deviceId}`)).toHaveCount(0);
  await expect(page.getByTestId(`device-set-quick-boot-${deviceId}`)).toHaveCount(0);
  const refused = await page.request.post(`/api/devices/${deviceId}/quick-boot`, { data: { op: 'set' } });
  expect(refused.status()).toBe(409);
  expect((await refused.json()).error).toBe('not_capable');
});

test('set, saving, stored, a newer version and Update, a power-on from the slot, Remove', async ({ page, request }) => {
  const { orgId } = await signUpFresh(page);
  const { deviceId, token } = await pairDevice(page, request, 'Slot Board');
  const tag = runTag();
  const S1 = sha(`${tag}-atk-1`);
  const { diskId, gameId } = await seedDisk(orgId, { title: `ATK-${tag}`, diskNo: 1, sha256: S1, writeProtected: false });

  // The board's first poll says its slot is empty (qb=0): capable. Register started the cursor at 1, so qbAck=0 wakes.
  const first = await poll(request, token, 'since=0&boot=11111111&qb=0&qbAck=0');
  expect(first.quickBoot).toEqual({ version: 1, sha256: null, diskId: '', title: '', label: '' });
  expect((await row(deviceId)).quickBootReported).toBe('');

  // Empty drive: the row says Empty, no Set button.
  await page.goto('/devices');
  await expect(page.getByTestId(`quick-boot-${deviceId}`)).toHaveAttribute('data-state', 'empty');
  await expect(page.getByTestId(`quick-boot-empty-${deviceId}`)).toHaveText('Empty');
  await expect(page.getByTestId(`device-set-quick-boot-${deviceId}`)).toHaveCount(0);
  expect((await page.request.post(`/api/devices/${deviceId}/quick-boot`, { data: { op: 'set' } })).status()).toBe(409);

  // Mount ATK, the board holds it: Set as quick boot disk.
  expect((await page.request.post(`/api/devices/${deviceId}/mount`, { data: { diskId } })).status()).toBe(200);
  await holds(request, token, S1, diskId);
  await page.reload();
  await hydrated(page, `device-set-quick-boot-${deviceId}`);
  await Promise.all([
    page.waitForResponse((r) => r.url().includes(`/api/devices/${deviceId}/quick-boot`) && r.status() === 200),
    page.getByTestId(`device-set-quick-boot-${deviceId}`).click(),
  ]);
  await expect(page.getByTestId(`quick-boot-${deviceId}`)).toHaveAttribute('data-state', 'saving');
  await expect(page.getByTestId(`quick-boot-title-${deviceId}`)).toHaveText(`ATK-${tag} · disk 1`);
  await expect(page.getByTestId(`quick-boot-state-${deviceId}`)).toHaveText('Saving to board…');
  // It is the quick boot disk at this version now: no second Set.
  await expect(page.getByTestId(`device-set-quick-boot-${deviceId}`)).toHaveCount(0);
  expect(await row(deviceId)).toMatchObject({ quickBootSha256: S1, quickBootDiskId: diskId, quickBootVersion: 2 });

  // The board hears it (qbAck=1 against version 2) and gets the disk to store.
  const told = await poll(request, token, 'since=999&boot=11111111&qb=0&qbAck=1');
  expect(told.quickBoot).toMatchObject({ version: 2, sha256: S1, diskId, title: `ATK-${tag}`, label: `ATK-${tag} (Disk 1)`.slice(0, 24) });   // DC_LABEL_MAX

  // It stored it: its next poll names the disk. "Stored on board".
  await poll(request, token, `since=999&boot=11111111&qb=${S1}&qbAck=2`);
  expect((await row(deviceId)).quickBootReported).toBe(S1);
  await page.reload();
  await expect(page.getByTestId(`quick-boot-${deviceId}`)).toHaveAttribute('data-state', 'stored');
  await expect(page.getByTestId(`quick-boot-state-${deviceId}`)).toHaveText('Stored on board');
  await expect(page.getByTestId(`quick-boot-newer-${deviceId}`)).toHaveCount(0);

  // A save to the disk moves its bytes on (the row's sha): "A newer version exists" + Update.
  const S2 = sha(`${tag}-atk-2`);
  await getDb().insert(blobs).values({ sha256: S2, sizeBytes: 901120, storageKey: `adf/${S2}` }).onConflictDoNothing();
  await getDb().insert(entitlements).values({ orgId, sha256: S2, sourceFilename: `ATK-${tag}-1.adf` }).onConflictDoNothing();
  await getDb().update(disks).set({ sha256: S2 }).where(eq(disks.id, diskId));
  await page.reload();
  await expect(page.getByTestId(`quick-boot-newer-${deviceId}`)).toHaveText('A newer version exists');
  await hydrated(page, `quick-boot-update-${deviceId}`);
  await Promise.all([
    page.waitForResponse((r) => r.url().includes(`/api/devices/${deviceId}/quick-boot`) && r.status() === 200),
    page.getByTestId(`quick-boot-update-${deviceId}`).click(),
  ]);
  await expect(page.getByTestId(`quick-boot-newer-${deviceId}`)).toHaveCount(0);
  await expect(page.getByTestId(`quick-boot-state-${deviceId}`)).toHaveText('Saving to board…');
  expect(await row(deviceId)).toMatchObject({ quickBootSha256: S2, quickBootVersion: 3 });
  // The board stores the new version.
  await poll(request, token, `since=999&boot=11111111&qb=${S2}&qbAck=3`);
  expect((await row(deviceId)).quickBootReported).toBe(S2);

  // Another disk mounted on purpose, then a power cut. The next power-on comes from the slot: the server makes the quick
  // boot disk the desired DF0, read-only, and the card says so.
  const O = sha(`${tag}-other`);
  const other = await seedDisk(orgId, { title: `Other-${tag}`, diskNo: 1, sha256: O, writeProtected: false });
  expect((await page.request.post(`/api/devices/${deviceId}/mount`, { data: { diskId: other.diskId } })).status()).toBe(200);
  const booted = await poll(request, token, `since=0&boot=22222222&qb=${S2}&qbAck=0&qbOn=1&qbT=640.1210`);
  expect(booted.desired).toMatchObject({ sha256: S2, diskId, gameId, writeProtected: true });
  expect(booted.quickBoot).toMatchObject({ version: 3, sha256: S2 });
  expect(await row(deviceId)).toMatchObject({ quickBootOn: true, quickBootTiming: '640.1210', desiredSha256: S2 });
  await holds(request, token, S2, diskId);
  await page.reload();
  await expect(page.getByTestId(`device-${deviceId}`)).toHaveAttribute('data-state', 'converged');
  await expect(page.getByTestId(`device-quick-boot-mounted-${deviceId}`)).toHaveText('Quick boot · read-only');
  await expect(page.getByTestId(`device-protection-${deviceId}`)).toBeDisabled();

  // Remove: the row says Empty, the board is told sha256 null.
  await hydrated(page, `quick-boot-remove-${deviceId}`);
  await Promise.all([
    page.waitForResponse((r) => r.url().includes(`/api/devices/${deviceId}/quick-boot`) && r.request().method() === 'DELETE' && r.status() === 200),
    page.getByTestId(`quick-boot-remove-${deviceId}`).click(),
  ]);
  await expect(page.getByTestId(`quick-boot-${deviceId}`)).toHaveAttribute('data-state', 'empty');
  // DF0 still holds what this power-on loaded from the slot, and the board keeps forcing WPROT for it until the next
  // power-on: the card still says read-only (quick_boot_boot_sha256, review W5), and the server agrees.
  await expect(page.getByTestId(`device-quick-boot-mounted-${deviceId}`)).toHaveText('Quick boot · read-only');
  const removed = await poll(request, token, `since=999&boot=22222222&qb=${S2}&qbAck=3&qbOn=1`);
  expect(removed.quickBoot).toEqual({ version: 4, sha256: null, diskId: '', title: '', label: '' });
  expect(removed.desired).toMatchObject({ sha256: S2, writeProtected: true });
  // The next power-on does not come from the slot (it is being erased): the badge goes.
  await poll(request, token, `since=0&boot=33333333&qb=0&qbAck=0`);
  await page.reload();
  await expect(page.getByTestId(`device-quick-boot-mounted-${deviceId}`)).toHaveCount(0);
});
