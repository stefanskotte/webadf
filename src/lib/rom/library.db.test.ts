import { describe, it, expect, beforeAll, afterAll } from 'vitest';
import { Client } from 'pg';

const base = process.env.TEST_DATABASE_URL!;
const DB = 'webadf_rom_library_test';
const url = new URL(base); url.pathname = `/${DB}`; process.env.DATABASE_URL = url.toString();
process.env.STORAGE_DIR ??= (await import('node:fs')).mkdtempSync('/tmp/webadf-rom-lib-');
process.env.BLOB_READ_WRITE_TOKEN = '';
async function admin(stmt: string) { const c = new Client({ connectionString: base }); await c.connect(); try { await c.query(stmt); } finally { await c.end(); } }

const { getDb, closeDb } = await import('@/db');
const { migrate } = await import('drizzle-orm/node-postgres/migrator');
const { createHash } = await import('node:crypto');
const { and, eq } = await import('drizzle-orm');
const { organization } = await import('@/db/schema/auth');
const { blobs, disks, entitlements, games } = await import('@/db/schema/catalog');
const { runBlobGc } = await import('@/lib/blob-gc-run');
const { utimes } = await import('node:fs/promises');
const { join } = await import('node:path');
const { roms } = await import('@/db/schema/roms');
const { diskStore } = await import('@/lib/storage');
const { registerRom, listRoms, renameRom, deleteRom } = await import('./library');
const { makeTestRom, pseudoRandom } = await import('./test-rom');

const sha = (b: Uint8Array) => createHash('sha256').update(b).digest('hex');
async function store(b: Uint8Array) { const s = sha(b); await diskStore.put(s, b); return s; }

beforeAll(async () => {
  await admin(`drop database if exists ${DB} with (force)`);
  await admin(`create database ${DB}`);
  await migrate(getDb(), { migrationsFolder: 'drizzle' });
  await getDb().insert(organization).values(['o1', 'o2'].map((id) => ({ id, name: id, slug: id, createdAt: new Date() })));
});
afterAll(async () => { await closeDb(); await admin(`drop database if exists ${DB} with (force)`); });

describe('ROM library', () => {
  const rom = makeTestRom({ ver: 47, rev: 111, size: 524288 });

  it('registering the same sha twice returns existed and keeps one row', async () => {
    const s = await store(rom);
    const a = await registerRom('o1', 'u1', { sha256: s, size: rom.length, sourceName: 'k.rom' });
    const b = await registerRom('o1', 'u1', { sha256: s, size: rom.length, sourceName: 'k.rom' });
    expect(a.existed).toBe(false);
    expect(b.existed).toBe(true);
    expect(b.rom.id).toBe(a.rom.id);
    expect((await listRoms('o1')).length).toBe(1);
  });

  it('recognises from the bytes, whatever the client says', async () => {
    const r = makeTestRom({ ver: 40, rev: 68, size: 262144 });
    const s = await store(r);
    const { rom: row } = await registerRom('o1', 'u1', { sha256: s, size: r.length, sourceName: 'Kickstart 3.1 (claimed).rom' });
    expect(row.kind).toBe('kickstart');
    expect(row.ver).toBe(40);
    expect(row.rev).toBe(68);
    expect(row.size).toBe(262144);
  });

  it('refuses a 1 MB blob', async () => {
    const big = pseudoRandom(1 << 20);
    const s = await store(big);
    await expect(registerRom('o1', 'u1', { sha256: s, size: big.length, sourceName: 'big.rom' })).rejects.toMatchObject({ code: 'size_not_rom' });
    expect((await getDb().select().from(roms).where(eq(roms.sha256, s))).length).toBe(0);
  });

  it('refuses a blob that is not stored or has the wrong digest size', async () => {
    const r = makeTestRom({ ver: 33, rev: 180, size: 262144 });
    await expect(registerRom('o1', 'u1', { sha256: sha(r), size: r.length, sourceName: 'x' })).rejects.toMatchObject({ code: 'not-stored' });
    const s = await store(r);
    await expect(registerRom('o2', 'u1', { sha256: s, size: 524288, sourceName: 'x' })).rejects.toMatchObject({ code: 'size-mismatch' });
  });

  it('rename trims and bounds; other orgs cannot rename or delete', async () => {
    const [mine] = await listRoms('o1');
    expect((await renameRom('o1', mine.id, '  My ROM  '))!.name).toBe('My ROM');
    expect(await renameRom('o1', mine.id, '   ')).toBeNull();
    expect(await renameRom('o1', mine.id, 'x'.repeat(65))).toBeNull();
    expect(await renameRom('o2', mine.id, 'stolen')).toBeNull();
    expect(await deleteRom('o2', mine.id)).toBe(false);
    expect((await listRoms('o1')).find((x) => x.id === mine.id)!.name).toBe('My ROM');
  });

  it('delete removes the row, drops the entitlement, and a re-upload creates a fresh row', async () => {
    const [mine] = await listRoms('o1');
    const s = mine.sha256;
    expect(await deleteRom('o1', mine.id)).toBe(true);
    expect(await deleteRom('o1', mine.id)).toBe(false);
    expect((await listRoms('o1')).find((x) => x.id === mine.id)).toBeUndefined();
    expect(await getDb().select().from(entitlements).where(and(eq(entitlements.orgId, 'o1'), eq(entitlements.sha256, s)))).toHaveLength(0);
    const again = await registerRom('o1', 'u1', { sha256: s, size: mine.size, sourceName: 'k.rom' });
    expect(again.existed).toBe(false);
    expect(again.rom.id).not.toBe(mine.id);
    expect(await getDb().select().from(entitlements).where(and(eq(entitlements.orgId, 'o1'), eq(entitlements.sha256, s)))).toHaveLength(1);
  });

  it('keeps the entitlement when a disk of the same org has the same sha', async () => {
    const r = makeTestRom({ ver: 37, rev: 175, size: 262144 });
    const s = await store(r);
    const { rom: row } = await registerRom('o1', 'u1', { sha256: s, size: r.length, sourceName: 'shared.rom' });
    await getDb().insert(games).values({ id: 'g-shared', orgId: 'o1', title: 'T', sortTitle: 'T' });
    await getDb().insert(disks).values({ id: 'd-shared', gameId: 'g-shared', orgId: 'o1', diskNo: 1, sha256: s, sizeBytes: r.length });
    expect(await deleteRom('o1', row.id)).toBe(true);
    expect(await getDb().select().from(entitlements).where(and(eq(entitlements.orgId, 'o1'), eq(entitlements.sha256, s)))).toHaveLength(1);
  });

  it('blob GC after a delete leaves no blobs row without bytes, and a re-upload succeeds', async () => {
    const r = makeTestRom({ ver: 39, rev: 106, size: 524288 });
    const s = await store(r);
    const { rom: row } = await registerRom('o1', 'u1', { sha256: s, size: r.length, sourceName: 'gc.rom' });
    const old = new Date('2026-01-01T00:00:00Z');
    const age = async () => {
      await getDb().update(blobs).set({ createdAt: old }).where(eq(blobs.sha256, s));
      await utimes(join(process.env.STORAGE_DIR!, diskStore.storageKey(s)), old, old).catch(() => undefined);
    };
    const hasBlob = async () => (await getDb().select().from(blobs).where(eq(blobs.sha256, s))).length === 1;
    const hasBytes = async () => (await diskStore.stat(s)) !== null;

    // A live ROM row keeps its blob.
    await age();
    await runBlobGc({ dryRun: false });
    expect(await hasBlob()).toBe(true);
    expect(await hasBytes()).toBe(true);

    await deleteRom('o1', row.id);
    await age();
    await runBlobGc({ dryRun: false });
    expect(await hasBlob()).toBe(await hasBytes());   // never a row over missing bytes

    // The client's /check says "missing" if the row is gone, so it PUTs the bytes again; either way registering works.
    if (!(await hasBytes())) await diskStore.put(s, r);
    const again = await registerRom('o1', 'u1', { sha256: s, size: r.length, sourceName: 'gc.rom' });
    expect(again.existed).toBe(false);
  });
});
