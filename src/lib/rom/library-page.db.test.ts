import { describe, it, expect, beforeAll, afterAll } from 'vitest';
import { Client } from 'pg';

// GET /api/device/rom/library: the boot menu's ROM: folder, page by page (plan 2026-11-28-menu-rom-folder). A database
// of its own.
const base = process.env.TEST_DATABASE_URL!;
const DB = 'webadf_rom_library_page_test';
const url = new URL(base); url.pathname = `/${DB}`; process.env.DATABASE_URL = url.toString();
process.env.STORAGE_DIR ??= (await import('node:fs')).mkdtempSync('/tmp/webadf-rom-libpage-');
process.env.BLOB_READ_WRITE_TOKEN = '';
async function admin(stmt: string) { const c = new Client({ connectionString: base }); await c.connect(); try { await c.query(stmt); } finally { await c.end(); } }

const { getDb, closeDb } = await import('@/db');
const { migrate } = await import('drizzle-orm/node-postgres/migrator');
const { organization } = await import('@/db/schema/auth');
const { devices } = await import('@/db/schema/devices');
const { roms } = await import('@/db/schema/roms');
const { blobs } = await import('@/db/schema/catalog');
const { hashDeviceToken } = await import('@/lib/device-token');
const { GET } = await import('@/app/api/device/rom/library/route');

type Page = { total: number; items: { c: string; s: number; n: string }[] };
const get = (tok: string | null, qs = '') => GET(
  new Request(`http://x/api/device/rom/library${qs}`, { headers: tok ? { authorization: `Bearer ${tok}` } : {} }));
const page = async (tok: string, qs = '') => {
  const r = await get(tok, qs);
  expect(r.status).toBe(200);
  return (await r.json()) as Page;
};

const boardState = (bus: 16 | 32, crc = 'aaaaaaaa') =>
  ({ bus, adapters: ['ok'], free: 600000, running: 0, default: 0, images: [{ size: 524288, crc, ver: 40, rev: 63 }], jobAck: 0, job: null }) as never;

let n = 0;
/** A ROM: row (and its blob) straight into the table. */
function rom(orgId: string, name: string, over: Partial<typeof roms.$inferInsert> = {}) {
  n++;
  const crc32 = over.crc32 ?? (0x10000000 + n).toString(16);
  return {
    id: over.id ?? `r${String(n).padStart(3, '0')}`, orgId, sha256: `${n}`.padStart(64, '0'), name, kind: 'kickstart',
    size: 524288, bus: 16, busConfirmed: true, crc32, ...over,
  } as typeof roms.$inferInsert;
}

// lo1's 16-bit library: 25 confirmed 16-bit ROMs named "Kick 01".."Kick 25" (inserted in reverse, so order is by name),
// plus the ones that must never show.
const sixteen = Array.from({ length: 25 }, (_, i) => `Kick ${String(25 - i).padStart(2, '0')}`);
const ON_BOARD = 'aaaaaaaa';

beforeAll(async () => {
  await admin(`drop database if exists ${DB} with (force)`);
  await admin(`create database ${DB}`);
  await migrate(getDb(), { migrationsFolder: 'drizzle' });
  const db = getDb();
  await db.insert(organization).values(['lo1', 'lo2', 'lo3'].map((id) => ({ id, name: id, slug: id, createdAt: new Date() })));
  await db.insert(devices).values([
    { id: 'b16', orgId: 'lo1', name: 'Sixteen', tokenHash: hashDeviceToken('t-b16'), kind: 'rom', romState: boardState(16, ON_BOARD) },
    { id: 'b32', orgId: 'lo1', name: 'ThirtyTwo', tokenHash: hashDeviceToken('t-b32'), kind: 'rom', romState: boardState(32) },
    { id: 'bnone', orgId: 'lo1', name: 'No report', tokenHash: hashDeviceToken('t-bnone'), kind: 'rom' },
    { id: 'fl', orgId: 'lo1', name: 'Floppy', tokenHash: hashDeviceToken('t-fl') },
    { id: 'o16', orgId: 'lo2', name: 'Other', tokenHash: hashDeviceToken('t-o16'), kind: 'rom', romState: boardState(16) },
    { id: 'e16', orgId: 'lo3', name: 'Empty', tokenHash: hashDeviceToken('t-e16'), kind: 'rom', romState: boardState(16) },
  ]);
  const rows = [
    ...sixteen.map((name) => rom('lo1', name, name === 'Kick 03' ? { crc32: ON_BOARD } : {})),
    rom('lo1', 'Kick 05b unconfirmed', { busConfirmed: false }),
    rom('lo1', 'Kick 05c 32-bit', { bus: 32 }),
    rom('lo1', 'Kick 05d guessed 32', { bus: 32, busConfirmed: false }),
    rom('lo2', 'Kick 00 other org'),
    // A long dump file name: sent made to fit.
    rom('lo2', 'Kickstart v3.1 rev 40.63 (1993)(Commodore)(A500-A600-A2000)[!].rom'),
  ];
  await db.insert(blobs).values(rows.map((r) => ({ sha256: r.sha256, sizeBytes: r.size, storageKey: r.sha256 })));
  await db.insert(roms).values(rows);
});
afterAll(async () => { await closeDb(); await admin(`drop database if exists ${DB} with (force)`); });

const names = (p: Page) => p.items.map((x) => x.n);
const kick = (k: number) => `Kick ${String(k).padStart(2, '0')}`;

describe('GET /api/device/rom/library', () => {
  it('the first page: 20 entries by name, with the total, crc + size + name', async () => {
    const p = await page('t-b16');
    expect(p.total).toBe(25);
    expect(names(p)).toEqual(Array.from({ length: 20 }, (_, i) => kick(i + 1)));
    expect(p.items[0]).toEqual({ c: expect.stringMatching(/^[0-9a-f]{8}$/), s: 524288, n: 'Kick 01' });
  });
  it('pages on from an offset, the last page short', async () => {
    const p = await page('t-b16', '?offset=20&limit=20');
    expect(p.total).toBe(25);
    expect(names(p)).toEqual([21, 22, 23, 24, 25].map(kick));
    const mid = await page('t-b16', '?offset=5&limit=3');
    expect(names(mid)).toEqual([6, 7, 8].map(kick));
  });
  it('an offset at or beyond the end: no items, the total still said', async () => {
    expect(await page('t-b16', '?offset=25&limit=20')).toEqual({ total: 25, items: [] });
    expect(await page('t-b16', '?offset=1000&limit=5')).toEqual({ total: 25, items: [] });
  });
  it('caps the limit at 20', async () => {
    expect((await page('t-b16', '?offset=0&limit=255')).items).toHaveLength(20);
    expect((await page('t-b16', '?limit=21')).items).toHaveLength(20);
  });
  it('refuses a bad offset or limit', async () => {
    for (const qs of ['?offset=-1', '?offset=x', '?limit=0', '?limit=-3', '?offset=1.5', '?limit=1e3']) {
      expect((await get('t-b16', qs)).status).toBe(400);
    }
  });
  it('lists a ROM on the board too (the Amiga marks it on board)', async () => {
    const p = await page('t-b16', '?offset=0&limit=5');
    expect(p.items[2]).toMatchObject({ c: ON_BOARD, n: 'Kick 03' });
  });
  it('only confirmed ROMs of the board\'s bus: never a guessed bus, never another bus', async () => {
    const all = [...(await page('t-b16')).items, ...(await page('t-b16', '?offset=20')).items];
    expect(all.map((x) => x.n)).toEqual(Array.from({ length: 25 }, (_, i) => kick(i + 1)));
    expect(all.some((x) => /unconfirmed|32/.test(x.n))).toBe(false);
  });
  it('only the board\'s own organisation; names made to fit the menu', async () => {
    const p = await page('t-o16');
    expect(p).toEqual({ total: 2, items: [
      { c: expect.any(String), s: 524288, n: 'Kick 00 other org' },
      { c: expect.any(String), s: 524288, n: 'Kickstart 3.1 (40.63)' },
    ] });
    expect(await page('t-e16')).toEqual({ total: 0, items: [] });
  });
  it('a 32-bit board, or one that never reported, gets an empty folder', async () => {
    expect(await page('t-b32')).toEqual({ total: 0, items: [] });
    expect(await page('t-bnone')).toEqual({ total: 0, items: [] });
  });
  it('a crc + size twice in the library is listed once (the first by name)', async () => {
    const dup = rom('lo3', 'B second copy', { crc32: 'dddddddd' });
    const first = rom('lo3', 'A first copy', { crc32: 'dddddddd' });
    const other = rom('lo3', 'C same crc, other size', { crc32: 'dddddddd', size: 262144 });
    await getDb().insert(blobs).values([dup, first, other].map((r) => ({ sha256: r.sha256, sizeBytes: r.size, storageKey: r.sha256 })));
    await getDb().insert(roms).values([dup, first, other]);
    expect(await page('t-e16')).toEqual({ total: 2, items: [
      { c: 'dddddddd', s: 524288, n: 'A first copy' },
      { c: 'dddddddd', s: 262144, n: 'C same crc, other size' },
    ] });
  });
  it('a stable order: the same name falls back to the id', async () => {
    const a = rom('lo3', 'Same', { id: 'zz-2' });
    const b = rom('lo3', 'Same', { id: 'zz-1' });
    await getDb().insert(blobs).values([a, b].map((r) => ({ sha256: r.sha256, sizeBytes: r.size, storageKey: r.sha256 })));
    await getDb().insert(roms).values([a, b]);
    const p = await page('t-e16');
    expect(p.items.slice(2).map((x) => x.c)).toEqual([b.crc32, a.crc32]);
  });
  it('device authentication: none, a wrong token, a floppy board', async () => {
    expect((await get(null)).status).toBe(401);
    expect((await get('nope')).status).toBe(401);
    expect((await get('t-fl')).status).toBe(404);
  });
  it('is never cached', async () => {
    expect((await get('t-b16')).headers.get('cache-control')).toBe('no-store');
  });
});
