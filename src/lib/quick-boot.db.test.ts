import { describe, it, expect, beforeAll, afterAll, beforeEach } from 'vitest';
import { Client } from 'pg';

// Quick boot (spec docs/superpowers/specs/2026-12-01-quick-boot-design.md, migration 0067): the real columns, the poll's
// one write (touchLastSeen + bootPatch), readDesired's read-only, Set / Update / Remove, the poll body, a deleted disk,
// and a board re-paired after Remove device.
const base = process.env.TEST_DATABASE_URL!;
const DB = 'webadf_quick_boot_test';
const url = new URL(base);
url.pathname = `/${DB}`;
process.env.DATABASE_URL = url.toString();

async function admin(stmt: string) {
  const c = new Client({ connectionString: base });
  await c.connect();
  try { await c.query(stmt); } finally { await c.end(); }
}

const { getDb, closeDb } = await import('@/db');
const { migrate } = await import('drizzle-orm/node-postgres/migrator');
const { eq } = await import('drizzle-orm');
const { devices, pairingCodes } = await import('@/db/schema/devices');
const { games, disks, blobs, entitlements } = await import('@/db/schema/catalog');
const { diskVersions } = await import('@/db/schema/disk-history');
const { touchLastSeen, readDesired, setDesired } = await import('./mount');
const { saveBootDisk } = await import('./boot-disk-store');
const { setQuickBoot, updateQuickBoot, removeQuickBoot, readQuickBootForPoll, clearQuickBootHolders } =
  await import('./quick-boot-store');
const { imageFormatsFor } = await import('./image-formats');
const { deleteDevice } = await import('./device-delete');
const { PAULANET_DISK_SHA256 } = await import('./paulanet-disk');
const { DC_TITLE_MAX } = await import('./device-limits');
const { POST: register } = await import('@/app/api/device/register/route');
const { GET: poll } = await import('@/app/api/device/poll/route');

const ORG = 'org-qb';
const DEV = 'dev-qb';
const sha = (n: number) => n.toString(16).padStart(64, '0');
const row = async (id = DEV) => (await getDb().select().from(devices).where(eq(devices.id, id)))[0]!;
const set = (patch: Partial<typeof devices.$inferInsert>) => getDb().update(devices).set(patch).where(eq(devices.id, DEV));
const qb = (slot: string, on = false, ack: number | null = 0, timing: string | null = null) => ({ slot, ack, on, timing });

describe('quick boot', () => {
  beforeAll(async () => {
    await admin(`drop database if exists ${DB} with (force)`);
    await admin(`create database ${DB}`);
    await migrate(getDb(), { migrationsFolder: 'drizzle' });
    const db = getDb();
    await db.insert(blobs).values([1, 2, 3, 4, 5].map((n) => ({ sha256: sha(n), sizeBytes: 901_120, storageKey: sha(n) })));
    await db.insert(games).values([
      { id: 'g-atk', orgId: ORG, title: 'ATK'.padEnd(80, 'x'), sortTitle: 'atk' },
      { id: 'g-wb', orgId: ORG, title: 'Workbench', sortTitle: 'workbench' },
      { id: 'g-hd', orgId: ORG, title: 'HD', sortTitle: 'hd' },
    ]);
    await db.insert(disks).values([
      { id: 'd-atk', gameId: 'g-atk', orgId: ORG, diskNo: 1, sha256: sha(1), sizeBytes: 901_120, label: 'ATK disk', writeProtected: false },
      { id: 'd-wb', gameId: 'g-wb', orgId: ORG, diskNo: 2, sha256: sha(2), sizeBytes: 901_120, writeProtected: false },
      { id: 'd-hd', gameId: 'g-hd', orgId: ORG, diskNo: 1, sha256: sha(5), sizeBytes: 1_802_240 },
    ]);
    await db.insert(entitlements).values([1, 2, 5].map((n) => ({ orgId: ORG, sha256: sha(n), sourceFilename: `f${n}.adf` })));
    await db.insert(devices).values({ id: DEV, orgId: ORG, name: 'B', macAddress: 'AA:BB:CC:DD:EE:20', tokenHash: 'h-qb',
      firmwareVersion: '1.26.0' });
  });
  afterAll(async () => { await closeDb(); await admin(`drop database if exists ${DB} with (force)`); });
  beforeEach(async () => {
    await set({ quickBootSha256: null, quickBootDiskId: null, quickBootGameId: null, quickBootDiskNo: null,
      quickBootDiskVersion: null, quickBootReported: null, quickBootOn: false, quickBootTiming: null,
      bootDisk: 'last', bootId: '0000000b', prevBootId: null,
      desiredSha256: sha(1), desiredDiskId: 'd-atk', desiredGameId: 'g-atk', desiredDiskNo: 1, desiredVersion: 10 });
  });

  it('a new row: empty slot, cursor 0, not capable', async () => {
    const r = await row();
    expect(r.quickBootVersion).toBeGreaterThanOrEqual(0);
    expect(r.quickBootReported).toBeNull();
    expect(r.quickBootOn).toBe(false);
  });

  it('the poll records what the slot holds, qbOn and qbT; a poll without qb clears the capability; a malformed one is ignored', async () => {
    await touchLastSeen(DEV, null, qb(sha(1), true, 0, '812.1430'));
    expect(await row()).toMatchObject({ quickBootReported: sha(1), quickBootOn: true, quickBootTiming: '812.1430' });
    await touchLastSeen(DEV, null, qb(''));
    expect(await row()).toMatchObject({ quickBootReported: '', quickBootOn: false, quickBootTiming: null });
    await touchLastSeen(DEV, null, null);          // malformed qb: nothing about the slot changes
    expect((await row()).quickBootReported).toBe('');
    await touchLastSeen(DEV, null, undefined);     // no qb at all: firmware without quick boot
    expect(await row()).toMatchObject({ quickBootReported: null, quickBootOn: false });
  });

  describe('Set / Update / Remove', () => {
    it('refuses a board that never sent qb, an empty drive, the driver disk, and another org', async () => {
      expect(await setQuickBoot(ORG, DEV)).toEqual({ ok: false, reason: 'not_capable' });
      await set({ quickBootReported: '' });
      expect(await setQuickBoot('org-other', DEV)).toEqual({ ok: false, reason: 'not_found' });
      await set({ desiredSha256: null, desiredDiskId: null, desiredGameId: null, desiredDiskNo: null });
      expect(await setQuickBoot(ORG, DEV)).toEqual({ ok: false, reason: 'empty' });
      await set({ desiredSha256: PAULANET_DISK_SHA256, desiredDiskId: null });
      expect(await setQuickBoot(ORG, DEV)).toEqual({ ok: false, reason: 'driver_disk' });
      expect((await row()).quickBootSha256).toBeNull();
    });

    it('Set pins the disk in DF0 at the version there and moves the cursor; Update re-pins the newest; Remove empties', async () => {
      await set({ quickBootReported: '' });
      const v0 = (await row()).quickBootVersion;
      const s = await setQuickBoot(ORG, DEV);
      expect(s).toEqual({ ok: true, version: v0 + 1 });
      expect(await row()).toMatchObject({ quickBootSha256: sha(1), quickBootDiskId: 'd-atk', quickBootGameId: 'g-atk',
        quickBootDiskNo: 1, quickBootDiskVersion: 0 });

      // Update with nothing newer: no move.
      expect(await updateQuickBoot(ORG, DEV)).toEqual({ ok: true, version: v0 + 1 });

      // A save to the disk: the head moves (history seq 1). The pin stays until Update.
      await getDb().insert(blobs).values({ sha256: sha(3), sizeBytes: 901_120, storageKey: sha(3) }).onConflictDoNothing();
      await getDb().insert(diskVersions).values([
        { id: 'v0', diskId: 'd-atk', orgId: ORG, seq: 0, kind: 'snapshot', blobSha256: sha(1), imageSha256: sha(1), source: 'original', sectorCount: 0 },
        { id: 'v1', diskId: 'd-atk', orgId: ORG, seq: 1, kind: 'snapshot', blobSha256: sha(3), imageSha256: sha(3), source: 'amiga', sectorCount: 1 },
      ]);
      await getDb().update(disks).set({ sha256: sha(3) }).where(eq(disks.id, 'd-atk'));
      expect((await row()).quickBootSha256).toBe(sha(1));

      expect(await updateQuickBoot(ORG, DEV)).toEqual({ ok: true, version: v0 + 2 });
      expect(await row()).toMatchObject({ quickBootSha256: sha(3), quickBootDiskVersion: 1 });
      expect(await updateQuickBoot('org-other', DEV)).toEqual({ ok: false, reason: 'not_found' });

      expect(await removeQuickBoot('org-other', DEV)).toEqual({ ok: false, reason: 'not_found' });
      expect(await removeQuickBoot(ORG, DEV)).toEqual({ ok: true, version: v0 + 3 });
      expect(await row()).toMatchObject({ quickBootSha256: null, quickBootDiskId: null, quickBootGameId: null,
        quickBootDiskNo: null, quickBootDiskVersion: null });
      // A second Remove is a no-op, never a wake.
      expect(await removeQuickBoot(ORG, DEV)).toEqual({ ok: true, version: v0 + 3 });
      expect(await updateQuickBoot(ORG, DEV)).toEqual({ ok: false, reason: 'none' });

      await getDb().update(disks).set({ sha256: sha(1) }).where(eq(disks.id, 'd-atk'));
      await getDb().delete(diskVersions).where(eq(diskVersions.diskId, 'd-atk'));
    });
  });

  it('the poll body: the pinned disk with its title and label bounded; empty strings and null once removed', async () => {
    await set({ quickBootReported: '' });
    await setQuickBoot(ORG, DEV);
    const w = await readQuickBootForPoll(DEV);
    expect(w).toEqual({ version: (await row()).quickBootVersion, sha256: sha(1), diskId: 'd-atk',
      title: 'ATK'.padEnd(80, 'x').slice(0, DC_TITLE_MAX), label: 'ATK disk' });
    await removeQuickBoot(ORG, DEV);
    expect(await readQuickBootForPoll(DEV)).toEqual({ version: (await row()).quickBootVersion, sha256: null, diskId: '', title: '', label: '' });
  });

  describe('a boot from the slot (bootPatch)', () => {
    beforeEach(async () => {
      await set({ quickBootReported: sha(1) });
      await setQuickBoot(ORG, DEV);
      // Another disk was mounted on purpose before the power cut.
      await set({ desiredSha256: sha(2), desiredDiskId: 'd-wb', desiredGameId: 'g-wb', desiredDiskNo: 2, desiredVersion: 20 });
    });

    it('makes the quick boot disk the desired DF0, read-only, with the version bump', async () => {
      await touchLastSeen(DEV, { id: '1a2b3c4d', ota: false }, qb(sha(1), true));
      const r = await row();
      expect(r).toMatchObject({ desiredSha256: sha(1), desiredDiskId: 'd-atk', desiredGameId: 'g-atk', desiredDiskNo: 1,
        desiredVersion: 21, quickBootOn: true, bootId: '1a2b3c4d' });
      const d = await readDesired(DEV);
      // The disk row says writable; the quick boot disk is read-only all the same.
      expect(d?.desired).toMatchObject({ sha256: sha(1), diskId: 'd-atk', writeProtected: true });
    });

    it('once per boot: a reconnect (same boot id) moves nothing, and a mount on purpose lasts until the next power-on', async () => {
      await touchLastSeen(DEV, { id: '1a2b3c4d', ota: false }, qb(sha(1), true));
      const r1 = await setDesired(ORG, DEV, 'd-wb');
      expect(r1.ok).toBe(true);
      await touchLastSeen(DEV, { id: '1a2b3c4d', ota: false }, qb(sha(1), true));
      expect((await row()).desiredSha256).toBe(sha(2));
      const d = await readDesired(DEV);
      expect(d?.desired?.writeProtected).toBe(false);
      // Next power-on: back to the quick boot disk.
      await touchLastSeen(DEV, { id: '5e6f7a8b', ota: false }, qb(sha(1), true));
      expect((await row()).desiredSha256).toBe(sha(1));
    });

    it('wins over Disk at startup = No disk', async () => {
      await saveBootDisk(ORG, DEV, 'empty');
      await touchLastSeen(DEV, { id: '1a2b3c4d', ota: false }, qb(sha(1), true));
      expect((await row()).desiredSha256).toBe(sha(1));
    });

    it('not without qbOn, not when the slot holds another disk, not without a boot id', async () => {
      await touchLastSeen(DEV, { id: '1a2b3c4d', ota: false }, qb(sha(1), false));
      expect((await row()).desiredSha256).toBe(sha(2));
      await touchLastSeen(DEV, { id: '2a2b3c4d', ota: false }, qb(sha(9), true));
      expect((await row()).desiredSha256).toBe(sha(2));
      await touchLastSeen(DEV, null, qb(sha(1), true));
      expect((await row()).desiredSha256).toBe(sha(2));
      expect((await row()).desiredVersion).toBe(20);
    });

    it('not after Remove: the slot that still holds the old disk boots it, the server does not adopt it', async () => {
      await removeQuickBoot(ORG, DEV);
      await touchLastSeen(DEV, { id: '1a2b3c4d', ota: false }, qb(sha(1), true));
      expect((await row()).desiredSha256).toBe(sha(2));
    });
  });

  it('deleting the disk empties the slots that hold it, with the cursor moved', async () => {
    await set({ quickBootReported: '' });
    await setQuickBoot(ORG, DEV);
    const v = (await row()).quickBootVersion;
    expect(await clearQuickBootHolders('org-other', ['d-atk'])).toEqual([]);
    expect(await clearQuickBootHolders(ORG, ['d-atk'])).toEqual(['B']);
    expect(await row()).toMatchObject({ quickBootSha256: null, quickBootVersion: v + 1 });
  });

  it('the image route finds an earlier version of a disk by its history (an HD disk pinned before a save)', async () => {
    expect(await imageFormatsFor(ORG, sha(4))).toEqual([]);
    await getDb().insert(diskVersions).values([
      { id: 'h0', diskId: 'd-hd', orgId: ORG, seq: 0, kind: 'snapshot', blobSha256: sha(4), imageSha256: sha(4), source: 'original', sectorCount: 0 },
      { id: 'h1', diskId: 'd-hd', orgId: ORG, seq: 1, kind: 'snapshot', blobSha256: sha(5), imageSha256: sha(5), source: 'amiga', sectorCount: 1 },
    ]);
    expect(await imageFormatsFor(ORG, sha(4))).toEqual([{ imageFormat: 'adf', sizeBytes: 1_802_240 }]);
    expect(await imageFormatsFor(ORG, sha(5))).toEqual([{ imageFormat: 'adf', sizeBytes: 1_802_240 }]);
    expect(await imageFormatsFor('org-other', sha(4))).toEqual([]);
  });

  it('a board removed and paired again starts with an empty slot, and its first poll (qbAck=0) is told so', async () => {
    const db = getDb();
    // The old row had a quick boot disk; Remove device deletes the row.
    await set({ quickBootReported: sha(1) });
    await setQuickBoot(ORG, DEV);
    await db.insert(devices).values({ id: 'dev-qb-2', orgId: ORG, name: 'C', macAddress: 'AA:BB:CC:DD:EE:21', tokenHash: 'h-qb-2' });
    expect(await deleteDevice(ORG, 'dev-qb-2')).toBe(true);

    await db.insert(pairingCodes).values({ code: 'QBPAIR01', orgId: 'org-new', createdByUserId: 'u1', expiresAt: new Date(Date.now() + 60_000) });
    const reg = await (await register(new Request('http://x/api/device/register', {
      method: 'POST', headers: { 'content-type': 'application/json' },
      body: JSON.stringify({ pairingCode: 'QBPAIR01', firmwareVersion: '1.26.0', macAddress: 'AA:BB:CC:DD:EE:21' }),
    }))).json() as { token: string; deviceId: string };
    expect(await row(reg.deviceId)).toMatchObject({ quickBootSha256: null, quickBootVersion: 1 });

    const res = await poll(new Request(`http://x/api/device/poll?since=0&boot=0badc0de&qb=${sha(1)}&qbAck=0&qbOn=1&qbT=700.1500`, {
      headers: { authorization: `Bearer ${reg.token}` },
    }));
    expect(res.status).toBe(200);
    const body = await res.json();
    expect(body.quickBoot).toEqual({ version: 1, sha256: null, diskId: '', title: '', label: '' });
    // The old owner's disk is never adopted as the new owner's desired DF0.
    expect(body.desired).toBeNull();
    expect(await row(reg.deviceId)).toMatchObject({ quickBootReported: sha(1), quickBootOn: true, quickBootTiming: '700.1500' });
  });
});
