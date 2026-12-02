import { describe, it, expect, beforeAll, afterAll } from 'vitest';
import { Client } from 'pg';

const base = process.env.TEST_DATABASE_URL!;
const DB = 'webadf_send_targets_test';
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
const { devices } = await import('@/db/schema/devices');
const { blobs, games, disks, entitlements } = await import('@/db/schema/catalog');
const S = await import('./send-targets');

const NOW = Date.now();
async function board(id: string, orgId: string, extra: Partial<typeof devices.$inferInsert> = {}) {
  await getDb().insert(devices).values({ id, orgId, name: `Device AA:BB:CC:DD:EE:${id.slice(-2)}`,
    macAddress: `AA:BB:CC:DD:EE:${id.slice(-2)}`, tokenHash: `h-${id}`, ...extra });
}

describe('send targets', () => {
  beforeAll(async () => {
    await admin(`drop database if exists ${DB} with (force)`);
    await admin(`create database ${DB}`);
    await migrate(getDb(), { migrationsFolder: 'drizzle' });
    await board('t-01', 'org-a', { firmwareVersion: '1.15.0+gabc', lastSeenAt: new Date(NOW - 5_000), secondDriveReported: 'net',
      sendRx: 'c', sendRxAt: new Date(NOW - 10_000) });
    await board('t-02', 'org-a', { firmwareVersion: '1.13.0+gdef', lastSeenAt: new Date(NOW) });
    await board('t-03', 'org-a', { firmwareVersion: '1.14.0+g123', lastSeenAt: new Date(NOW) });
    await board('t-04', 'org-b', { firmwareVersion: '1.15.0', lastSeenAt: new Date(NOW) });
    await board('t-05', 'org-a', { name: 'Attic', firmwareVersion: '1.16.0+g456', lastSeenAt: new Date(NOW - 30 * 86_400_000) });
    // wifirom main boards (romnet phase 5): a target once it reported Transfer's state, whatever its version scheme
    await board('t-06', 'org-a', { name: 'ROM board', kind: 'rom', firmwareVersion: '0.3.0+g789', lastSeenAt: new Date(NOW - 2_000),
      sendRx: 'c', sendRxAt: new Date(NOW - 3_000), rxProto: 5, browseOn: true, writeOn: true });
    await board('t-07', 'org-a', { name: 'Old ROM board', kind: 'rom', firmwareVersion: '0.2.2', lastSeenAt: new Date(NOW) });
  });
  afterAll(async () => { await closeDb(); await admin(`drop database if exists ${DB} with (force)`); });

  it('lists this org\'s boards on 1.15.0 or newer, online first (R1, D11)', async () => {
    const ts = await S.listSendTargets(getDb(), 'org-a', NOW);
    expect(ts.filter((t) => t.id !== 't-06').map((t) => t.id)).toEqual(['t-01', 't-05']);
    expect(ts.find((t) => t.id === 't-01')).toMatchObject({ online: true, network: true, rx: 'c', defaultName: true });
    expect(ts.find((t) => t.id === 't-05')).toMatchObject({ name: 'Attic', online: false, network: false, rx: null, defaultName: false });
  });

  it('lists a wifirom main board that serves Transfer over romnet, not one that never reported it (phase 5)', async () => {
    const ts = await S.listSendTargets(getDb(), 'org-a', NOW);
    expect(ts.map((t) => t.id)).not.toContain('t-07');
    expect(ts.find((t) => t.id === 't-06')).toMatchObject({ name: 'ROM board', online: true, network: true, rx: 'c', rxProto: 5,
      browseOn: true, writeOn: true });
    expect(await S.findSendTarget(getDb(), 'org-a', 't-06', NOW)).not.toBeNull();
    expect(await S.findSendTarget(getDb(), 'org-a', 't-07', NOW)).toBeNull();
  });

  it('findSendTarget refuses an old board and another org\'s board', async () => {
    expect(await S.findSendTarget(getDb(), 'org-a', 't-01', NOW)).not.toBeNull();
    expect(await S.findSendTarget(getDb(), 'org-a', 't-02', NOW)).toBeNull();
    expect(await S.findSendTarget(getDb(), 'org-a', 't-04', NOW)).toBeNull();
  });

  // Review 2026-12-02 LOW 9b, 9c: a combined board reports the floppy's own semver and follows the floppy's rules.
  // Spec §5 Ruling 6: romnet serves Transfer whatever DF1 is, so a combo is on the network when DF1 is 'net' OR romnet
  // has reported Transfer's state (sendRxAt).
  it('a combined board: XFER_FW or newer like a floppy, on the network when its DF1 says so or romnet reports Transfer', async () => {
    await board('t-08', 'org-c', { name: 'Combo', kind: 'combo', firmwareVersion: '1.26.0+gc1', lastSeenAt: new Date(NOW),
      sendRx: 'c', sendRxAt: new Date(NOW) });
    await board('t-09', 'org-c', { name: 'Old combo', kind: 'combo', firmwareVersion: '1.14.0+gc0', lastSeenAt: new Date(NOW),
      sendRx: 'c', sendRxAt: new Date(NOW) });
    await board('t-10', 'org-c', { name: 'Combo net', kind: 'combo', firmwareVersion: '1.26.0+gc1', lastSeenAt: new Date(NOW),
      secondDriveReported: 'net' });
    await board('t-11', 'org-c', { name: 'Combo quiet', kind: 'combo', firmwareVersion: '1.26.0+gc1', lastSeenAt: new Date(NOW),
      secondDriveReported: 'nothing' });
    const ts = await S.listSendTargets(getDb(), 'org-c', NOW);
    expect(ts.map((t) => t.id).sort()).toEqual(['t-08', 't-10', 't-11']);
    expect(ts.find((t) => t.id === 't-08')).toMatchObject({ kind: 'combo', network: true });
    expect(ts.find((t) => t.id === 't-11')).toMatchObject({ kind: 'combo', network: false });
    expect(ts.find((t) => t.id === 't-10')).toMatchObject({ kind: 'combo', network: true });
  });

  it('loadSendDisk reads a disk through this org\'s entitlement only', async () => {
    const sha = 'e'.repeat(64);
    await getDb().insert(blobs).values({ sha256: sha, sizeBytes: 901120, storageKey: `adf/${sha}` });
    await getDb().insert(games).values({ id: 'g1', orgId: 'org-a', title: 'T', sortTitle: 't', metadataSource: 'filename' });
    await getDb().insert(disks).values({ id: 'k1', gameId: 'g1', orgId: 'org-a', diskNo: 1, sha256: sha, sizeBytes: 901120, label: 'T' });
    await getDb().insert(entitlements).values({ orgId: 'org-a', sha256: sha, sourceFilename: 'T-1.adf' });
    expect(await S.loadSendDisk(getDb(), 'org-a', 'k1')).toMatchObject({ sha256: sha, sourceFilename: 'T-1.adf', diskNo: 1, imageFormat: 'adf' });
    expect(await S.loadSendDisk(getDb(), 'org-b', 'k1')).toBeNull();
  });
});
