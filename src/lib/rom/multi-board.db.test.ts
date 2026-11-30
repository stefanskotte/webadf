// Several ROM boards in one account, one per Amiga (webadf#8): an A500 and an A600 (16-bit, one adapter each) and an
// A1200 (32-bit, a HI/LO pair) paired to one organisation, beside another organisation's board. Each is its own device:
// its own name and card data, jobs and poll, boot menu settings, menu re-send after a library change, WIFIROM: volume,
// Boot once button, and ROM fetches filtered by its own bus. Nothing of one board reaches another, nor another org's.
// A database of its own.
import { describe, it, expect, beforeAll, afterAll } from 'vitest';
import { Client } from 'pg';

const base = process.env.TEST_DATABASE_URL!;
const DB = 'webadf_rom_multi_board_test';
const url = new URL(base); url.pathname = `/${DB}`; process.env.DATABASE_URL = url.toString();
process.env.STORAGE_DIR ??= (await import('node:fs')).mkdtempSync('/tmp/webadf-rom-multi-');
process.env.BLOB_READ_WRITE_TOKEN = '';
async function admin(stmt: string) { const c = new Client({ connectionString: base }); await c.connect(); try { await c.query(stmt); } finally { await c.end(); } }

const { getDb, closeDb } = await import('@/db');
const { migrate } = await import('drizzle-orm/node-postgres/migrator');
const { eq } = await import('drizzle-orm');
const { organization } = await import('@/db/schema/auth');
const { devices, pairingCodes } = await import('@/db/schema/devices');
const { romJobs } = await import('@/db/schema/roms');
const { POST: register } = await import('@/app/api/device/register/route');
const { POST: status } = await import('@/app/api/device/status/route');
const { GET: getLibrary } = await import('@/app/api/device/rom/library/route');
const { GET: getByRef } = await import('@/app/api/device/rom/by-ref/[ref]/route');
const { GET: getBySha } = await import('@/app/api/device/rom/[sha256]/route');
const { renameDevice } = await import('@/lib/device-rename');
const { listDevices } = await import('@/lib/queries');
const { registerRom, setRomBus } = await import('./library');
const { createRomJob, nextRomJob, listRomJobs } = await import('./jobs');
const { getRomMenu, saveRomMenu } = await import('./menu');
const { makeTestRom } = await import('./test-rom');
const { crc32 } = await import('./recognise');
const { parsePath } = await import('@/lib/files/path');
const { runOp } = await import('@/lib/files/ops');
const { wifiromDriver } = await import('@/lib/files/wifirom-driver');
const { romDriver } = await import('@/lib/files/rom-driver');

const ctx = { orgId: 'm1', userId: 'u1' };
const P = (s: string) => parsePath(s)!;
const k16 = makeTestRom({ ver: 40, rev: 63, size: 524288 });    // the A500's and A600's Kickstart
const k32 = makeTestRom({ ver: 40, rev: 68, size: 524288 });    // the A1200's
const ref = (b: Uint8Array) => `${crc32(b)}-${b.length}`;

/** Each board's report: its bus, its adapters (a 32-bit board is a pair), the ROMs it holds. */
const report16 = (images: { crc: string; size: number }[]) => ({
  bus: 16, adapters: ['ok'], free: 600000, running: 0, default: 0, jobAck: 0, job: null,
  images: images.map((im) => ({ ...im, ver: 40, rev: 63 })),
});
const report32 = (images: { crc: string; size: number }[]) => ({ ...report16(images), bus: 32, adapters: ['ok', 'ok'] });

const mint = (code: string, orgId: string, name: string | null) =>
  getDb().insert(pairingCodes).values({ code, orgId, name, createdByUserId: 'u1', expiresAt: new Date(Date.now() + 60_000) });
const pair = async (code: string, mac: string) => (await register(new Request('http://x/api/device/register', {
  method: 'POST', headers: { 'content-type': 'application/json' },
  body: JSON.stringify({ pairingCode: code, firmwareVersion: '0.2.2', macAddress: mac, kind: 'rom' }),
}))).json() as Promise<{ token: string; deviceId: string; name: string }>;
const send = (token: string, rom: unknown) => status(new Request('http://x/api/device/status', {
  method: 'POST', headers: { 'content-type': 'application/json', authorization: `Bearer ${token}` },
  body: JSON.stringify({ mountedSha256: null, rom }),
}));
const asBoard = (token: string, path: string) => new Request(`http://x${path}`, { headers: { authorization: `Bearer ${token}` } });

type Board = { token: string; deviceId: string; name: string };
const b: Record<'a500' | 'a600' | 'a1200' | 'other', Board> = {} as never;
let id16 = '';
let id32 = '';
let sha16 = '';
let sha32 = '';

const jobsOf = async (deviceId: string) => (await getDb().select().from(romJobs).where(eq(romJobs.deviceId, deviceId))).sort((x, y) => x.seq - y.seq);
const pendingMenu = async (deviceId: string) => (await jobsOf(deviceId)).filter((j) => j.kind === 'menu' && j.state === 'pending');

beforeAll(async () => {
  await admin(`drop database if exists ${DB} with (force)`);
  await admin(`create database ${DB}`);
  await migrate(getDb(), { migrationsFolder: 'drizzle' });
  await getDb().insert(organization).values(['m1', 'm2'].map((id) => ({ id, name: id, slug: id, createdAt: new Date() })));
});
afterAll(async () => { await closeDb(); await admin(`drop database if exists ${DB} with (force)`); });

describe('pairing several ROM boards to one account', () => {
  it('each pairs as a ROM board of its own, named from its code or else its MAC', async () => {
    await mint('MULTI001', 'm1', 'A500'); await mint('MULTI002', 'm1', null); await mint('MULTI003', 'm1', 'A600');
    await mint('MULTI004', 'm2', 'Other');
    b.a500 = await pair('MULTI001', 'AA:BB:CC:00:00:01');
    b.a1200 = await pair('MULTI002', 'AA:BB:CC:00:00:02');
    b.a600 = await pair('MULTI003', 'AA:BB:CC:00:00:03');
    b.other = await pair('MULTI004', 'AA:BB:CC:00:00:04');
    expect(new Set(Object.values(b).map((x) => x.deviceId)).size).toBe(4);
    expect(new Set(Object.values(b).map((x) => x.token)).size).toBe(4);
    expect(b.a500.name).toBe('A500');
    expect(b.a1200.name).toBe('Device AA:BB:CC:00:00:02');
    const rows = await getDb().select().from(devices);
    expect(rows.filter((r) => r.orgId === 'm1').map((r) => r.kind)).toEqual(['rom', 'rom', 'rom']);
  });

  it('naming one board leaves the others as they are; another org cannot name it', async () => {
    expect(await renameDevice('m1', b.a1200.deviceId, 'A1200')).toBe(true);
    expect(await renameDevice('m2', b.a1200.deviceId, 'Stolen')).toBe(false);
    b.a1200.name = 'A1200';
    const names = (await getDb().select({ id: devices.id, name: devices.name }).from(devices))
      .reduce<Record<string, string>>((m, r) => ({ ...m, [r.id]: r.name }), {});
    expect(names).toEqual({ [b.a500.deviceId]: 'A500', [b.a1200.deviceId]: 'A1200', [b.a600.deviceId]: 'A600', [b.other.deviceId]: 'Other' });
  });

  it('each board reports its own bus and adapters, and gets its own card (listDevices)', async () => {
    for (const [x, r] of [[b.a500, report16([{ crc: crc32(k16), size: 524288 }])], [b.a600, report16([{ crc: 'deadbeef', size: 262144 }])],
      [b.a1200, report32([{ crc: crc32(k32), size: 524288 }])], [b.other, report16([{ crc: crc32(k16), size: 524288 }])]] as const) {
      expect((await send(x.token, r)).status).toBe(204);
    }
    const cards = (await listDevices('m1', { withRomBoards: true })).filter((d) => d.kind === 'rom');
    const by = Object.fromEntries(cards.map((d) => [d.name, d]));
    expect(Object.keys(by).sort()).toEqual(['A1200', 'A500', 'A600']);
    expect(by.A500.romState).toMatchObject({ bus: 16, adapters: ['ok'], images: [{ crc: crc32(k16) }] });
    expect(by.A600.romState).toMatchObject({ bus: 16, adapters: ['ok'], images: [{ crc: 'deadbeef' }] });
    expect(by.A1200.romState).toMatchObject({ bus: 32, adapters: ['ok', 'ok'], images: [{ crc: crc32(k32) }] });
    expect((await listDevices('m2', { withRomBoards: true })).map((d) => d.name)).toEqual(['Other']);
  });
});

describe('jobs and the poll are per board', () => {
  it('each board numbers its own jobs and its poll hands it only those; another org cannot queue on it', async () => {
    const f500 = await createRomJob('m1', 'u1', b.a500.deviceId, 'fetch', { crc: crc32(k16), size: 524288 });
    const f1200 = await createRomJob('m1', 'u1', b.a1200.deviceId, 'fetch', { crc: crc32(k32), size: 524288 });
    expect(f500).toMatchObject({ ok: true, job: { seq: 1 } });
    expect(f1200).toMatchObject({ ok: true, job: { seq: 1 } });
    expect(await nextRomJob(b.a500.deviceId, 0)).toEqual({ seq: 1, kind: 'fetch', args: { crc: crc32(k16), size: 524288 } });
    expect(await nextRomJob(b.a1200.deviceId, 0)).toEqual({ seq: 1, kind: 'fetch', args: { crc: crc32(k32), size: 524288 } });
    expect(await nextRomJob(b.a600.deviceId, 0)).toBeNull();
    expect(await nextRomJob(b.other.deviceId, 0)).toBeNull();
    expect(await createRomJob('m2', 'u2', b.a500.deviceId, 'fetch', { crc: crc32(k16), size: 524288 })).toEqual({ ok: false, reason: 'not_found' });
    expect(await listRomJobs('m2', b.a500.deviceId)).toEqual([]);
  });

  it("one board's report settles its own job, never another board's job of the same number", async () => {
    const r = { ...report16([{ crc: crc32(k16), size: 524288 }]), jobAck: 1, job: { seq: 1, ok: false, error: 'not_found', index: null } };
    expect((await send(b.a500.token, r)).status).toBe(204);
    expect((await jobsOf(b.a500.deviceId))[0]).toMatchObject({ seq: 1, state: 'failed' });
    expect((await jobsOf(b.a1200.deviceId))[0]).toMatchObject({ seq: 1, state: 'sent' });
  });

  it('boot menu settings are per board: a save on one leaves the others and their jobs alone', async () => {
    const r = await saveRomMenu('m1', 'u1', b.a500.deviceId, { title: 'A500 menu', countdown: 5 });
    expect(r).toMatchObject({ ok: true, config: { title: 'A500 menu', countdown: 5 } });
    expect(await getRomMenu('m1', b.a1200.deviceId)).toBeNull();
    expect(await getRomMenu('m1', b.a600.deviceId)).toBeNull();
    expect((await jobsOf(b.a1200.deviceId)).map((j) => j.kind)).toEqual(['fetch']);
    expect(await jobsOf(b.a600.deviceId)).toEqual([]);
    expect(await saveRomMenu('m2', 'u2', b.a500.deviceId, { title: 'Stolen' })).toEqual({ ok: false, reason: 'not_found' });
    const cards = Object.fromEntries((await listDevices('m1', { withRomBoards: true })).map((d) => [d.name, d]));
    expect(cards.A500.romMenu?.title).toBe('A500 menu');
    expect(cards.A1200.romMenu).toBeNull();
    expect(cards.A500.romJobs.map((j) => j.kind)).toEqual(['menu', 'fetch']);
    expect(cards.A1200.romJobs.map((j) => j.kind)).toEqual(['fetch']);
  });
});

describe('a library change: every board is sent its own menu', () => {
  it('each board that can take jobs gets one menu job, with its own ROMs and its own settings; another org none', async () => {
    id16 = (await registerRom('m1', 'u1', { files: [{ name: 'Kick16.rom', bytes: k16 }], sourceName: 'Kick16.rom' })).rom.id;
    id32 = (await registerRom('m1', 'u1', { files: [{ name: 'Kick32.rom', bytes: k32 }], sourceName: 'Kick32.rom' })).rom.id;
    const s16 = await setRomBus('m1', id16, 16);
    const s32 = await setRomBus('m1', id32, 32);
    if (!s16.ok || !s32.ok) throw new Error('setRomBus');
    sha16 = s16.rom.sha256; sha32 = s32.rom.sha256;
    const menu = async (x: Board) => {
      const m = await pendingMenu(x.deviceId);
      expect(m).toHaveLength(1);   // each re-send superseded the one before it
      expect(m[0].createdBy).toBeNull();
      return m[0].args as { t: string; i: { c: string; n: string }[] };
    };
    expect(await menu(b.a500)).toMatchObject({ t: 'A500 menu', i: [{ c: crc32(k16), n: 'Kick16' }] });
    expect(await menu(b.a1200)).toMatchObject({ i: [{ c: crc32(k32), n: 'Kick32' }] });
    expect((await menu(b.a1200)).t).not.toBe('A500 menu');
    expect((await menu(b.a600)).i.map((x) => x.c)).toEqual(['deadbeef']);
    expect(await jobsOf(b.other.deviceId)).toEqual([]);
  });
});

describe('Files: every board, each by its own bus', () => {
  it('WIFIROM: lists every board of the account; each opens on its own ROMs', async () => {
    const root = (await wifiromDriver.list(ctx, P('WIFIROM:')))!;
    expect(root.entries.map((e) => [e.name, e.path])).toEqual([
      ['A1200', `WIFIROM:/${b.a1200.deviceId}`], ['A500', `WIFIROM:/${b.a500.deviceId}`], ['A600', `WIFIROM:/${b.a600.deviceId}`]]);
    expect(root.meta).toBe('3 boards');
    const own = async (x: Board) => (await wifiromDriver.list(ctx, P(`WIFIROM:/${x.deviceId}`)))!.entries.map((e) => [e.name, e.rom?.bus]);
    expect(await own(b.a500)).toEqual([['Kick16', 16]]);
    expect(await own(b.a1200)).toEqual([['Kick32', 32]]);
    expect(await wifiromDriver.list(ctx, P(`WIFIROM:/${b.other.deviceId}`))).toBeNull();
    expect((await wifiromDriver.list({ orgId: 'm2', userId: 'u2' }, P('WIFIROM:')))!.entries.map((e) => e.name)).toEqual(['Other']);
  });

  it('a ROM: row says which boards hold it, and offers Boot once on each 16-bit board that can take it now', async () => {
    const l = (await romDriver.list(ctx, P('ROM:')))!;
    const row = (id: string) => l.entries.find((e) => e.path === `ROM:/${id}`)!.rom!;
    expect(row(id16)).toMatchObject({ onBoards: ['A500'], bootOn: [{ id: b.a500.deviceId, name: 'A500' }, { id: b.a600.deviceId, name: 'A600' }] });
    // The A1200's ROM: Boot once on a 32-bit board comes later, and never on a 16-bit one.
    expect(row(id32)).toMatchObject({ onBoards: ['A1200'], bootOn: [] });
    expect((await romDriver.list({ orgId: 'm2', userId: 'u2' }, P('ROM:')))!.entries).toEqual([]);
  });

  it('Boot once goes to the board asked for, by its bus', async () => {
    const boot = (x: Board, sha: string, bus: 16 | 32) => createRomJob('m1', 'u1', x.deviceId, 'boot', { sha256: sha, size: 524288, bus });
    expect(await boot(b.a600, sha16, 16)).toMatchObject({ ok: true, job: { kind: 'boot', args: { crc: crc32(k16) } } });
    expect((await jobsOf(b.a500.deviceId)).some((j) => j.kind === 'boot')).toBe(false);
    expect(await boot(b.a1200, sha16, 16)).toEqual({ ok: false, reason: 'bus_mismatch' });
    expect(await boot(b.a1200, sha32, 32)).toEqual({ ok: false, reason: 'restart_32_later' });
    expect(await boot(b.a500, sha32, 32)).toEqual({ ok: false, reason: 'bus_mismatch' });
  });

  it("a copy onto a board is that board's add job, refused for the other bus", async () => {
    const adds = async (x: Board) => (await jobsOf(x.deviceId)).filter((j) => j.kind === 'add');
    const refused = await runOp(ctx, { op: 'copy', sources: [`ROM:/${id32}`], dest: `WIFIROM:/${b.a600.deviceId}`, onClash: 'ask' });
    expect(refused).toMatchObject({ kind: 'refused' });
    const out = await runOp(ctx, { op: 'copy', sources: [`ROM:/${id16}`], dest: `WIFIROM:/${b.a600.deviceId}`, onClash: 'ask' });
    expect(out).toMatchObject({ kind: 'done', items: [{ ok: true }] });
    expect((await adds(b.a600)).map((j) => j.args)).toEqual([{ sha256: sha16, size: 524288, bus: 16 }]);
    for (const x of [b.a500, b.a1200, b.other]) expect(await adds(x)).toEqual([]);
  });
});

describe("the boards' own fetches filter by the asking board's bus", () => {
  it('by-ref (the boot menu fetch): a 16-bit board gets the 16-bit ROM only; the 32-bit pair and another org nothing', async () => {
    const get = (x: Board, r: string) => getByRef(asBoard(x.token, `/api/device/rom/by-ref/${r}`), { params: Promise.resolve({ ref: r }) });
    const ok = await get(b.a500, ref(k16));
    expect(ok.status).toBe(200);
    expect(ok.headers.get('x-rom-sha256')).toBe(sha16);
    expect((await get(b.a600, ref(k16))).status).toBe(200);
    expect((await get(b.a500, ref(k32))).status).toBe(404);
    expect((await get(b.a1200, ref(k32))).status).toBe(404);
    expect((await get(b.a1200, ref(k16))).status).toBe(404);
    expect((await get(b.other, ref(k16))).status).toBe(404);
  });

  it('by sha256 (an add): each board gets only the ROM for its own bus; another org nothing', async () => {
    const get = (x: Board, s: string) => getBySha(asBoard(x.token, `/api/device/rom/${s}`), { params: Promise.resolve({ sha256: s }) });
    expect((await get(b.a500, sha16)).status).toBe(200);
    expect((await get(b.a500, sha32)).status).toBe(404);
    expect((await get(b.a1200, sha32)).status).toBe(200);
    expect((await get(b.a1200, sha16)).status).toBe(404);
    expect((await get(b.other, sha16)).status).toBe(404);
  });

  it("the boot menu's ROM: folder lists the library for the asking board's machine", async () => {
    const folder = async (x: Board) => {
      const r = await getLibrary(asBoard(x.token, '/api/device/rom/library'));
      expect(r.status).toBe(200);
      return (await r.json()) as { total: number; items: { c: string; n: string }[] };
    };
    expect(await folder(b.a500)).toEqual({ total: 1, items: [{ c: crc32(k16), s: 524288, n: 'Kick16' }] });
    expect(await folder(b.a600)).toEqual({ total: 1, items: [{ c: crc32(k16), s: 524288, n: 'Kick16' }] });
    // 32-bit: empty, as Boot once (restart on a 32-bit board comes later); never the 16-bit ROMs.
    expect(await folder(b.a1200)).toEqual({ total: 0, items: [] });
    expect(await folder(b.other)).toEqual({ total: 0, items: [] });
  });
});
