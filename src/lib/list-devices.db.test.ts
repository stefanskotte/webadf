import { describe, it, expect, beforeAll, afterAll } from 'vitest';
import { Client } from 'pg';

// listDevices' mountedGameId / desiredGameId (Devices spec §4.3, Task 1): taken from the ORG-SCOPED game aliases, never
// from devices.*_game_id, which are plain text columns with no foreign key and can name another org's game.
const base = process.env.TEST_DATABASE_URL!;
const DB = 'webadf_list_devices_test';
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
const { games, blobs } = await import('@/db/schema/catalog');
const { roms, romJobs } = await import('@/db/schema/roms');
const { listDevices } = await import('./queries');

describe('listDevices mountedGameId / desiredGameId', () => {
  beforeAll(async () => {
    await admin(`drop database if exists ${DB} with (force)`);
    await admin(`create database ${DB}`);
    await migrate(getDb(), { migrationsFolder: 'drizzle' });
    const db = getDb();
    await db.insert(games).values([
      { id: 'g-a', orgId: 'org-a', title: 'Own Game', sortTitle: 'own game' },
      { id: 'g-b', orgId: 'org-b', title: 'Foreign Game', sortTitle: 'foreign game' },
    ]);
    await db.insert(devices).values([
      // Own-org game on both sides.
      { id: 'dev-own', orgId: 'org-a', name: 'Own', macAddress: 'AA:BB:CC:DD:EE:01', tokenHash: 'h1',
        mountedGameId: 'g-a', desiredGameId: 'g-a' },
      // Org A's device naming org B's game on both sides.
      { id: 'dev-foreign', orgId: 'org-a', name: 'Foreign', macAddress: 'AA:BB:CC:DD:EE:02', tokenHash: 'h2',
        mountedGameId: 'g-b', desiredGameId: 'g-b' },
      { id: 'dev-empty', orgId: 'org-a', name: 'Empty', macAddress: 'AA:BB:CC:DD:EE:03', tokenHash: 'h3' },
      { id: 'dev-rom', orgId: 'org-a', name: 'Rom', macAddress: 'AA:BB:CC:DD:EE:04', tokenHash: 'h4', kind: 'rom', lastSeenAt: new Date(),
        romState: { bus: 16, adapters: ['ok'], free: 1000, running: 0, default: 0, images: [], jobAck: 0, job: null }, romStateAt: new Date() },
    ]);
    await db.insert(blobs).values({ sha256: 'a'.repeat(64), sizeBytes: 524288, gzipSizeBytes: 1, storageKey: 'a' });
    await db.insert(roms).values({ id: 'r1', orgId: 'org-a', sha256: 'a'.repeat(64), name: 'Kick', kind: 'kickstart', size: 524288, bus: 16, crc32: 'aaaaaaaa' });
    await db.insert(romJobs).values({ id: 'j1', orgId: 'org-a', deviceId: 'dev-rom', seq: 1, kind: 'restart', args: { menu: true },
      state: 'sent', createdAt: new Date(Date.now() - 10 * 60_000) });
  });
  afterAll(async () => { await closeDb(); await admin(`drop database if exists ${DB} with (force)`); });

  it('returns the id of an own-org game', async () => {
    const d = (await listDevices('org-a')).find((x) => x.id === 'dev-own')!;
    expect(d.mountedGameId).toBe('g-a');
    expect(d.desiredGameId).toBe('g-a');
    expect(d.mountedGame).toBe('Own Game');
  });
  it('returns null for a game of another org, with no title either', async () => {
    const d = (await listDevices('org-a')).find((x) => x.id === 'dev-foreign')!;
    expect(d.mountedGameId).toBeNull();
    expect(d.desiredGameId).toBeNull();
    expect(d.mountedGame).toBeNull();
  });
  it('returns null when nothing is named', async () => {
    const d = (await listDevices('org-a')).find((x) => x.id === 'dev-empty')!;
    expect(d.mountedGameId).toBeNull();
    expect(d.desiredGameId).toBeNull();
  });

  it('leaves ROM boards out unless asked; asked, a ROM board carries its state, jobs (expired read-side) and ROM:', async () => {
    expect((await listDevices('org-a')).map((x) => x.id)).not.toContain('dev-rom');
    const all = await listDevices('org-a', { withRomBoards: true });
    const own = all.find((x) => x.id === 'dev-own')!;
    expect(own).toMatchObject({ kind: 'floppy', romState: null, romJobs: [], romLibrary: [] });
    const rom = all.find((x) => x.id === 'dev-rom')!;
    expect(rom.kind).toBe('rom');
    expect(rom.romState?.free).toBe(1000);
    expect(rom.romJobs.map((j) => [j.id, j.state])).toEqual([['j1', 'expired']]);
    expect(rom.romLibrary.map((r) => r.name)).toEqual(['Kick']);
  });
});
