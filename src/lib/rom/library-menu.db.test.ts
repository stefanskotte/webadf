import { describe, it, expect, beforeAll, afterAll } from 'vitest';
import { Client } from 'pg';

// The boot menu sent again when the ROM: library changes (boot menu fetch, 2026-11-28). A database of its own.
const base = process.env.TEST_DATABASE_URL!;
const DB = 'webadf_rom_library_menu_test';
const url = new URL(base); url.pathname = `/${DB}`; process.env.DATABASE_URL = url.toString();
process.env.STORAGE_DIR ??= (await import('node:fs')).mkdtempSync('/tmp/webadf-rom-libmenu-');
process.env.BLOB_READ_WRITE_TOKEN = '';
async function admin(stmt: string) { const c = new Client({ connectionString: base }); await c.connect(); try { await c.query(stmt); } finally { await c.end(); } }

const { getDb, closeDb } = await import('@/db');
const { migrate } = await import('drizzle-orm/node-postgres/migrator');
const { eq } = await import('drizzle-orm');
const { organization } = await import('@/db/schema/auth');
const { devices } = await import('@/db/schema/devices');
const { romJobs } = await import('@/db/schema/roms');
const { hashDeviceToken } = await import('@/lib/device-token');
const { romStateSchema } = await import('./state');
const { registerRom, renameRom, deleteRom, setRomBus } = await import('./library');
const { resendMenusAfterLibraryChange } = await import('./menu');
const { makeTestRom } = await import('./test-rom');

const now = new Date();
const state = (bus: 16 | 32) => romStateSchema.parse({
  bus, adapters: ['ok'], free: 600000, running: 0, default: 0,
  images: [{ size: 524288, crc: 'aaaaaaaa', ver: 47, rev: 111 }], jobAck: 0, job: null,
});
const dev = (id: string, orgId: string, over: Record<string, unknown> = {}) => ({
  id, orgId, name: id, tokenHash: hashDeviceToken(`tok-${id}`), kind: 'rom', lastSeenAt: now, romState: state(16), romStateAt: now, ...over,
}) as typeof devices.$inferInsert;
type Item = { c: string; s: number; n: string; o: string; h: number };
const jobsOf = async (id: string) => (await getDb().select().from(romJobs).where(eq(romJobs.deviceId, id))).sort((a, b) => a.seq - b.seq);
const pending = async (id: string) => (await jobsOf(id)).filter((j) => j.state === 'pending');
const items = async (id: string) => ((await pending(id))[0]?.args as { i: Item[] } | undefined)?.i ?? [];

const kick = makeTestRom({ ver: 40, rev: 63, size: 524288 });
let romId = '';
let crc = '';

beforeAll(async () => {
  await admin(`drop database if exists ${DB} with (force)`);
  await admin(`create database ${DB}`);
  await migrate(getDb(), { migrationsFolder: 'drizzle' });
  await getDb().insert(organization).values(['lo1', 'lo2', 'lo3'].map((id) => ({ id, name: id, slug: id, createdAt: new Date() })));
  await getDb().insert(devices).values([
    dev('b16', 'lo1'), dev('b32', 'lo1', { romState: state(32) }),
    dev('boff', 'lo1', { lastSeenAt: new Date(now.getTime() - 3_600_000) }),
    dev('bamiga', 'lo1', { romState: { ...state(16), adapters: [] } }),
    dev('bnone', 'lo1', { romState: null }),
    dev('fl', 'lo1', { kind: 'floppy', romState: null }),
    dev('other', 'lo2'),
    // lo3: a board whose stored report is broken (no images: building its menu throws) beside a good one.
    dev('broken', 'lo3', { romState: { bus: 16, adapters: ['ok'] } }), dev('good3', 'lo3'),
  ]);
});
afterAll(async () => { await closeDb(); await admin(`drop database if exists ${DB} with (force)`); });

describe('a ROM added to ROM:', () => {
  it('sends each of the org\'s ROM boards that can take jobs its menu again, as an automatic job', async () => {
    const { rom, existed } = await registerRom('lo1', 'u1', { files: [{ name: 'k31.rom', bytes: kick }], sourceName: 'k31.rom' });
    expect(existed).toBe(false);
    romId = rom.id; crc = rom.crc32;
    for (const id of ['b16', 'b32']) {
      const js = await jobsOf(id);
      expect(js).toHaveLength(1);
      expect(js[0]).toMatchObject({ kind: 'menu', state: 'pending', createdBy: null });
    }
    // Its machine is not set yet: no board's menu offers it.
    expect(rom.busConfirmed).toBe(false);
    expect((await items('b16')).map((x) => x.c)).toEqual(['aaaaaaaa']);
    expect((await items('b32')).map((x) => x.c)).toEqual(['aaaaaaaa']);
    for (const id of ['boff', 'bamiga', 'bnone', 'fl', 'other']) expect(await jobsOf(id)).toHaveLength(0);
  });
  it('once its machine is set, the menu is sent again, still the board\'s own ROMs only (the ROM: folder is read page by page)', async () => {
    const r = await setRomBus('lo1', romId, 16);
    expect(r).toMatchObject({ ok: true, rom: { bus: 16, busConfirmed: true } });
    expect((await jobsOf('b16')).map((j) => j.state)).toEqual(['expired', 'pending']);
    expect(await items('b16')).toEqual([{ c: 'aaaaaaaa', s: 524288, n: expect.any(String), o: '', h: 0 }]);
    expect((await items('b32')).map((x) => x.c)).toEqual(['aaaaaaaa']);
    // Another org cannot set it.
    expect(await setRomBus('lo2', romId, 32)).toEqual({ ok: false, reason: 'not_found' });
  });
  it('one ROM: had already sends nothing', async () => {
    const { existed } = await registerRom('lo1', 'u1', { files: [{ name: 'again.rom', bytes: kick }], sourceName: 'again.rom' });
    expect(existed).toBe(true);
    expect(await jobsOf('b16')).toHaveLength(2);
  });
});

describe('a ROM renamed in ROM:', () => {
  it('sends the new name of a ROM on the board, superseding the menu job still waiting', async () => {
    await getDb().update(devices).set({ romState: romStateSchema.parse({ ...state(16), images: [...state(16).images, { size: 524288, crc, ver: 40, rev: 63 }] }) })
      .where(eq(devices.id, 'b16'));
    expect(await renameRom('lo1', romId, 'Kickstart v3.1 rev 40.63 (1993)(Commodore)(A500-A600-A2000)[!]')).not.toBeNull();
    const js = await jobsOf('b16');
    expect(js.map((j) => j.state)).toEqual(['expired', 'expired', 'pending']);
    expect((await items('b16'))[1]).toEqual({ c: crc, s: 524288, n: 'Kickstart 3.1 (40.63)', o: '', h: 0 });
    expect(js[2].createdBy).toBeNull();
  });
  it('another org\'s rename of an id it does not hold sends nothing', async () => {
    const before = (await jobsOf('b16')).length;
    expect(await renameRom('lo2', romId, 'x')).toBeNull();
    expect(await jobsOf('b16')).toHaveLength(before);
    expect(await jobsOf('other')).toHaveLength(0);
  });
});

describe('a ROM deleted from ROM:', () => {
  it('sends the menu again: the board\'s copy keeps its place, no longer named from ROM:', async () => {
    expect(await deleteRom('lo1', romId)).toBe(true);
    const after = await items('b16');
    expect(after.map((x) => x.c)).toEqual(['aaaaaaaa', crc]);
    expect(after[1].n).not.toBe('Kickstart 3.1 (40.63)');
    expect(await pending('b16')).toHaveLength(1);
    expect(await pending('b32')).toHaveLength(1);
    expect(await jobsOf('boff')).toHaveLength(0);
  });
  it('a delete that finds nothing sends nothing', async () => {
    const before = (await jobsOf('b16')).length;
    expect(await deleteRom('lo1', romId)).toBe(false);
    expect(await jobsOf('b16')).toHaveLength(before);
  });
});

describe('resendMenusAfterLibraryChange', () => {
  it('returns the jobs it queued, and nothing for an org without boards', async () => {
    const js = await resendMenusAfterLibraryChange('lo1');
    expect(js.map((j) => j.kind)).toEqual(['menu', 'menu']);
    expect(js.every((j) => j.auto)).toBe(true);
    expect(await resendMenusAfterLibraryChange('nobody')).toEqual([]);
  });
});

describe('a re-send that fails', () => {
  it('leaves the library operation intact, and the org\'s other boards still get theirs', async () => {
    const k = makeTestRom({ ver: 46, rev: 9, size: 262144 });
    const { rom, existed } = await registerRom('lo3', 'u1', { files: [{ name: 'k.rom', bytes: k }], sourceName: 'k.rom' });
    expect(existed).toBe(false);
    expect(await jobsOf('broken')).toHaveLength(0);
    expect(await jobsOf('good3')).toHaveLength(1);
    expect((await renameRom('lo3', rom.id, 'Renamed'))?.name).toBe('Renamed');
    expect(await deleteRom('lo3', rom.id)).toBe(true);
    expect(await jobsOf('good3')).toHaveLength(3);
  });
  it('a board list that cannot be read makes it return nothing, never throw', async () => {
    await getDb().update(devices).set({ romState: { bus: 16 } as never }).where(eq(devices.id, 'good3'));
    await expect(resendMenusAfterLibraryChange('lo3')).resolves.toEqual([]);
  });
});
