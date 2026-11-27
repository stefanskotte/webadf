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
const { entitlements } = await import('@/db/schema/catalog');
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

  it('delete hides it, drops the entitlement, and a re-upload creates a fresh row', async () => {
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
});
