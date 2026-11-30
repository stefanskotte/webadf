import { describe, it, expect, beforeAll, afterAll } from 'vitest';
import { Client } from 'pg';

// A database of its own (the shared one is the live one).
const base = process.env.TEST_DATABASE_URL!;
const DB = 'webadf_rom_menu_test';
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
const { eq, and } = await import('drizzle-orm');
const { organization } = await import('@/db/schema/auth');
const { devices } = await import('@/db/schema/devices');
const { blobs } = await import('@/db/schema/catalog');
const { roms, romJobs } = await import('@/db/schema/roms');
const { hashDeviceToken } = await import('@/lib/device-token');
const { recordRomState } = await import('./board');
const { romStateSchema } = await import('./state');
const { buildMenuJobArgs, saveRomMenu, getRomMenu, sendMenuAfterAdd } = await import('./menu');

const now = new Date();
const state = (over: Record<string, unknown> = {}) => romStateSchema.parse({
  bus: 16, adapters: ['ok'], free: 600000, running: 0, default: 0,
  images: [{ size: 524288, crc: 'aaaaaaaa', ver: 47, rev: 111 }, { size: 262144, crc: 'bbbbbbbb', ver: 34, rev: 5 }],
  jobAck: 0, job: null, ...over,
});
const dev = (id: string, over: Record<string, unknown> = {}) => ({
  id, orgId: 'mo1', name: id, tokenHash: hashDeviceToken(`tok-${id}`), kind: 'rom', lastSeenAt: now, romState: state(), romStateAt: now, ...over,
}) as typeof devices.$inferInsert;
const jobsOf = async (id: string) => (await getDb().select().from(romJobs).where(eq(romJobs.deviceId, id))).sort((a, b) => a.seq - b.seq);

beforeAll(async () => {
  await admin(`drop database if exists ${DB} with (force)`);
  await admin(`create database ${DB}`);
  await migrate(getDb(), { migrationsFolder: 'drizzle' });
  const db = getDb();
  await db.insert(organization).values([
    { id: 'mo1', name: 'mo1', slug: 'mo1', createdAt: new Date() }, { id: 'mo2', name: 'mo2', slug: 'mo2', createdAt: new Date() },
  ]);
  await db.insert(devices).values([
    dev('m1'), dev('m2'), dev('m3'), dev('m4'), dev('m5'), dev('m6'), dev('m7'), dev('m8'), dev('moff', { lastSeenAt: new Date(now.getTime() - 3_600_000) }),
    dev('mfloppy', { kind: 'floppy', romState: null }), dev('mnone', { romState: null }),
  ]);
  await db.insert(blobs).values({ sha256: 'a'.repeat(64), sizeBytes: 524288, gzipSizeBytes: 1, storageKey: 'a' });
  await db.insert(roms).values({
    id: 'rom-a', orgId: 'mo1', sha256: 'a'.repeat(64), name: 'Library name', kind: 'kickstart', ver: 47, rev: 111, size: 524288, bus: 16, crc32: 'aaaaaaaa',
  });
});
afterAll(async () => {
  await closeDb();
  await admin(`drop database if exists ${DB} with (force)`);
});

describe('the migration', () => {
  it('adds a nullable rom_menu column', async () => {
    const [d] = await getDb().select({ m: devices.romMenu }).from(devices).where(eq(devices.id, 'm1'));
    expect(d.m).toBeNull();
  });
});

describe('buildMenuJobArgs', () => {
  it('names every ROM on the board as the card does (library name, else the version) and defaults the rest', async () => {
    const a = await buildMenuJobArgs('mo1', 'm1');
    expect(a).toEqual({
      t: 'wifirom', c: 10, k: 1,
      i: [{ c: 'aaaaaaaa', s: 524288, n: 'Library name', o: '', h: 0 }, { c: 'bbbbbbbb', s: 262144, n: 'Kickstart 34.5', o: '', h: 0 }],
    });
  });
  it('is null without a report, for a floppy board or another org', async () => {
    expect(await buildMenuJobArgs('mo1', 'mnone')).toBeNull();
    expect(await buildMenuJobArgs('mo1', 'mfloppy')).toBeNull();
    expect(await buildMenuJobArgs('mo2', 'm1')).toBeNull();
  });
});

describe('saveRomMenu', () => {
  const cfg = (over: Record<string, unknown> = {}) => ({
    title: 'Größe ✓', countdown: 5, startup: 3 as const,
    items: { 'bbbbbbbb:262144': { name: 'Workbench ✓', note: 'A500', hidden: true } }, ...over,
  });
  it('stores the settings (Latin-1) and creates a menu job with the short keys', async () => {
    const r = await saveRomMenu('mo1', 'u1', 'm1', cfg());
    expect(r.ok).toBe(true);
    const [row] = await jobsOf('m1');
    expect(row).toMatchObject({ kind: 'menu', state: 'pending' });
    expect(row.args).toEqual({
      t: 'Größe ?', c: 5, k: 3,
      i: [{ c: 'aaaaaaaa', s: 524288, n: 'Library name', o: '', h: 0 }, { c: 'bbbbbbbb', s: 262144, n: 'Workbench ?', o: 'A500', h: 1 }],
    });
    expect(await getRomMenu('mo1', 'm1')).toEqual({
      title: 'Größe ?', countdown: 5, startup: 3, items: { 'bbbbbbbb:262144': { name: 'Workbench ?', note: 'A500', hidden: true } },
    });
  });
  it('a second save supersedes the pending job (older pending -> expired)', async () => {
    expect((await saveRomMenu('mo1', 'u1', 'm2', cfg())).ok).toBe(true);
    expect((await saveRomMenu('mo1', 'u1', 'm2', cfg({ title: 'Second' }))).ok).toBe(true);
    const js = await jobsOf('m2');
    expect(js.map((j) => j.state)).toEqual(['expired', 'pending']);
    expect(js[0].doneAt).not.toBeNull();
    expect((js[1].args as { t: string }).t).toBe('Second');
  });
  it('keeps the stored start-up when none is given', async () => {
    await saveRomMenu('mo1', 'u1', 'm2', { title: '', countdown: 0, items: {} });
    expect((await getRomMenu('mo1', 'm2'))?.startup).toBe(3);   // from the save above
    await saveRomMenu('mo1', 'u1', 'm2', { title: '', countdown: 0, startup: 2, items: {} });
    await saveRomMenu('mo1', 'u1', 'm2', { title: '', countdown: 0, items: {} });
    expect((await getRomMenu('mo1', 'm2'))?.startup).toBe(2);
  });
  it('merges the posted items over the stored ones: a name survives its ROM leaving the board, an empty entry clears it', async () => {
    const gone = 'dddddddd:262144';
    await saveRomMenu('mo1', 'u1', 'm4', { title: 'T', countdown: 10, items: { [gone]: { name: 'Old' }, 'aaaaaaaa:524288': { note: 'n' } } });
    // The board has no dddddddd image: it is not sent, but it is kept.
    await saveRomMenu('mo1', 'u1', 'm4', { title: 'T2', countdown: 10, items: { 'bbbbbbbb:262144': { name: 'B' } } });
    expect((await getRomMenu('mo1', 'm4'))?.items).toEqual({ [gone]: { name: 'Old' }, 'aaaaaaaa:524288': { note: 'n' }, 'bbbbbbbb:262144': { name: 'B' } });
    await saveRomMenu('mo1', 'u1', 'm4', { title: 'T2', countdown: 10, items: { [gone]: { name: '' } } });
    expect((await getRomMenu('mo1', 'm4'))?.items?.[gone]).toBeUndefined();
    expect((await getRomMenu('mo1', 'm4'))?.items?.['aaaaaaaa:524288']).toEqual({ note: 'n' });
  });
  it('writes the settings in the job\'s transaction: a refused job leaves them as they were', async () => {
    await saveRomMenu('mo1', 'u1', 'm4', { title: 'Kept', countdown: 10, items: {} });
    await getDb().update(devices).set({ lastSeenAt: new Date(now.getTime() - 3_600_000) }).where(eq(devices.id, 'm4'));
    expect(await saveRomMenu('mo1', 'u1', 'm4', { title: 'Lost', countdown: 5, items: {} })).toEqual({ ok: false, reason: 'offline' });
    expect((await getRomMenu('mo1', 'm4'))?.title).toBe('Kept');
    await getDb().update(devices).set({ lastSeenAt: now }).where(eq(devices.id, 'm4'));
  });
  it('the after-add re-send reads the settings under the lock, not the ones it first saw', async () => {
    const { createRomJob } = await import('./jobs');
    const stale = (await buildMenuJobArgs('mo1', 'm4'))!;
    await saveRomMenu('mo1', 'u1', 'm4', { title: 'Fresh', countdown: 10, items: {} });
    // sendMenuAfterAdd's shape: args built before, rebuilt in the transaction.
    const r = await createRomJob('mo1', null, 'm4', 'menu', stale, new Date(), {
      rebuildArgs: async () => (await buildMenuJobArgs('mo1', 'm4'))!,
    });
    expect(r.ok && (r.job.args as { t: string }).t).toBe('Fresh');
    expect(r.ok && r.job.auto).toBe(true);
  });
  it('refuses to hide the default, and stores nothing', async () => {
    const r = await saveRomMenu('mo1', 'u1', 'm3', cfg({ items: { 'aaaaaaaa:524288': { hidden: true } } }));
    expect(r).toEqual({ ok: false, reason: 'default_hidden' });
    expect(await jobsOf('m3')).toHaveLength(0);
    expect(await getRomMenu('mo1', 'm3')).toBeNull();
  });
  it('refusals (offline, no report, floppy, other org) store nothing', async () => {
    expect(await saveRomMenu('mo1', 'u1', 'moff', cfg())).toEqual({ ok: false, reason: 'offline' });
    expect(await saveRomMenu('mo1', 'u1', 'mnone', cfg())).toEqual({ ok: false, reason: 'no_report' });
    expect(await saveRomMenu('mo1', 'u1', 'mfloppy', cfg())).toEqual({ ok: false, reason: 'not_found' });
    expect(await saveRomMenu('mo2', 'u1', 'm3', cfg())).toEqual({ ok: false, reason: 'not_found' });
    expect(await getRomMenu('mo1', 'moff')).toBeNull();
  });
});

describe('item saves and board-setting saves (each sends only its own fields; merged under the device lock)', () => {
  const pendingArgs = async (id: string) => {
    const js = await jobsOf(id);
    return js.filter((j) => j.state === 'pending').map((j) => j.args as { t: string; c: number; k: number; i: { n: string; h: number }[] });
  };
  it('an item save keeps the board settings stored, and a board save keeps the items', async () => {
    await saveRomMenu('mo1', 'u1', 'm5', { title: 'Board', countdown: 30, startup: 2 });
    await saveRomMenu('mo1', 'u1', 'm5', { items: { 'bbbbbbbb:262144': { name: 'Item' } } });
    expect(await getRomMenu('mo1', 'm5')).toEqual({ title: 'Board', countdown: 30, startup: 2, items: { 'bbbbbbbb:262144': { name: 'Item' } } });
    await saveRomMenu('mo1', 'u1', 'm5', { title: 'Board 2' });
    expect(await getRomMenu('mo1', 'm5')).toEqual({ title: 'Board 2', countdown: 30, startup: 2, items: { 'bbbbbbbb:262144': { name: 'Item' } } });
    const [a] = await pendingArgs('m5');
    expect(a).toMatchObject({ t: 'Board 2', c: 30, k: 2 });
    expect(a.i[1].n).toBe('Item');
    // a re-send with nothing in it sends what is stored
    await saveRomMenu('mo1', 'u1', 'm5', {});
    expect((await pendingArgs('m5'))[0]).toEqual(a);
  });
  it('concurrent item and board saves both survive, and the job sent last carries both', async () => {
    for (let round = 0; round < 5; round++) {
      const title = `T${round}`, name = `N${round}`, note = `O${round}`;
      const rs = await Promise.all([
        saveRomMenu('mo1', 'u1', 'm6', { items: { 'bbbbbbbb:262144': { name } } }),
        saveRomMenu('mo1', 'u1', 'm6', { title, countdown: 5 }),
        saveRomMenu('mo1', 'u1', 'm6', { items: { 'aaaaaaaa:524288': { note } } }),
      ]);
      expect(rs.every((r) => r.ok)).toBe(true);
      expect(await getRomMenu('mo1', 'm6')).toMatchObject({
        title, countdown: 5, items: { 'bbbbbbbb:262144': { name }, 'aaaaaaaa:524288': { note } },
      });
      const p = await pendingArgs('m6');
      expect(p).toHaveLength(1);   // the others superseded
      expect(p[0]).toMatchObject({ t: title, c: 5 });
      expect(p[0].i.map((x) => x.n)).toEqual(['Library name', name]);
      expect((p[0].i[0] as unknown as { o: string }).o).toBe(note);
    }
  });
  it('hiding the default is still refused when only the item is sent', async () => {
    expect(await saveRomMenu('mo1', 'u1', 'm6', { items: { 'aaaaaaaa:524288': { hidden: true } } }))
      .toEqual({ ok: false, reason: 'default_hidden' });
  });
});

describe('start-up keys (2026-11-28)', () => {
  const A = 'aaaaaaaa:524288', B = 'bbbbbbbb:262144', GONE = 'dddddddd:262144';
  it('stores a key, sends it as f, and refuses one another ROM on the board holds (nothing stored)', async () => {
    expect((await saveRomMenu('mo1', 'u1', 'm7', { startup: 8, items: { [A]: { key: 3 } } })).ok).toBe(true);
    const [j] = (await jobsOf('m7')).filter((x) => x.state === 'pending');
    expect(j.args).toMatchObject({ k: 8, i: [{ c: 'aaaaaaaa', f: 3 }, { c: 'bbbbbbbb' }] });
    expect((j.args as { i: object[] }).i[1]).not.toHaveProperty('f');
    expect(await saveRomMenu('mo1', 'u1', 'm7', { items: { [B]: { name: 'B', key: 3 } } })).toEqual({ ok: false, reason: 'key_taken' });
    expect((await getRomMenu('mo1', 'm7'))?.items).toEqual({ [A]: { key: 3 } });
    // a rename of the ROM that holds it is not a clash; another key is fine; a key moves once freed
    expect((await saveRomMenu('mo1', 'u1', 'm7', { items: { [A]: { name: 'A', key: 3 } } })).ok).toBe(true);
    expect((await saveRomMenu('mo1', 'u1', 'm7', { items: { [B]: { key: 10 } } })).ok).toBe(true);
    expect((await saveRomMenu('mo1', 'u1', 'm7', { items: { [A]: { name: 'A' } } })).ok).toBe(true);
    expect((await saveRomMenu('mo1', 'u1', 'm7', { items: { [B]: { key: 3 } } })).ok).toBe(true);
    expect((await getRomMenu('mo1', 'm7'))?.items).toEqual({ [A]: { name: 'A' }, [B]: { key: 3 } });
  });
  it('a key only a ROM no longer on the board holds moves to the ROM given it', async () => {
    await getDb().update(devices).set({ romMenu: { title: '', countdown: 10, startup: 1, items: { [GONE]: { name: 'Old', key: 5 } } } })
      .where(eq(devices.id, 'm8'));
    expect((await saveRomMenu('mo1', 'u1', 'm8', { items: { [B]: { key: 5 } } })).ok).toBe(true);
    expect((await getRomMenu('mo1', 'm8'))?.items).toEqual({ [GONE]: { name: 'Old' }, [B]: { key: 5 } });
  });
  it('two saves giving the same key at once: one wins, the other is refused', async () => {
    await getDb().update(devices).set({ romMenu: null }).where(eq(devices.id, 'm8'));
    const rs = await Promise.all([
      saveRomMenu('mo1', 'u1', 'm8', { items: { [A]: { key: 7 } } }),
      saveRomMenu('mo1', 'u1', 'm8', { items: { [B]: { key: 7 } } }),
    ]);
    expect(rs.filter((r) => r.ok)).toHaveLength(1);
    expect(rs.filter((r) => !r.ok)).toEqual([{ ok: false, reason: 'key_taken' }]);
    const items = (await getRomMenu('mo1', 'm8'))!.items;
    expect(Object.values(items).filter((it) => it.key === 7)).toHaveLength(1);
  });
});

describe('an add job done', () => {
  const addJob = (id: string, deviceId: string, seq: number) => getDb().insert(romJobs).values({
    id, orgId: 'mo1', deviceId, seq, kind: 'add', args: {}, state: 'sent', createdAt: new Date(),
  });
  it('is reported by recordRomState, only once, only when it worked', async () => {
    await addJob('add-ok', 'm3', 1);
    const done = { seq: 1, ok: true, error: null, index: 1 };
    expect(await recordRomState('m3', state({ job: done }))).toEqual({ addDone: true });
    expect(await recordRomState('m3', state({ job: done }))).toEqual({ addDone: false });   // the board repeats its last job
    await addJob('add-bad', 'm3', 2);
    expect(await recordRomState('m3', state({ job: { seq: 2, ok: false, error: 'no space', index: null } }))).toEqual({ addDone: false });
  });
  it('sendMenuAfterAdd sends the stored settings with the new ROM\'s name', async () => {
    const before = (await jobsOf('m3')).length;
    const j = await sendMenuAfterAdd('m3');
    expect(j).toMatchObject({ kind: 'menu', state: 'pending' });
    expect((await jobsOf('m3')).length).toBe(before + 1);
    expect((j!.args as { i: unknown[] }).i).toHaveLength(2);
  });
  it('sendMenuAfterAdd does nothing for an offline board, and supersedes a waiting menu job', async () => {
    expect(await sendMenuAfterAdd('moff')).toBeNull();
    await sendMenuAfterAdd('m3');
    const pending = (await getDb().select().from(romJobs).where(and(eq(romJobs.deviceId, 'm3'), eq(romJobs.kind, 'menu'), eq(romJobs.state, 'pending'))));
    expect(pending).toHaveLength(1);
  });
});

describe('the look (2026-11-30)', () => {
  const dark = { layout: 'icons' as const, show: { notes: true, hints: false }, colours: [0x222, 0xccc, 0xfff, 0x47c] as [number, number, number, number] };
  beforeAll(async () => { await getDb().insert(devices).values(dev('mlook')); });
  it('stores a look other than the default and sends L, S and P; other saves keep it; the default clears it', async () => {
    expect((await saveRomMenu('mo1', 'u1', 'mlook', { title: 'T', look: dark })).ok).toBe(true);
    expect((await getRomMenu('mo1', 'mlook'))?.look).toEqual(dark);
    let js = await jobsOf('mlook');
    expect(js.at(-1)!.args).toMatchObject({ t: 'T', L: 1, S: 1, P: [0x222, 0xccc, 0xfff, 0x47c] });
    // A board-settings save without a look, and an item save, keep it.
    expect((await saveRomMenu('mo1', 'u1', 'mlook', { title: 'U' })).ok).toBe(true);
    expect((await saveRomMenu('mo1', 'u1', 'mlook', { items: { 'aaaaaaaa:524288': { name: 'N' } } })).ok).toBe(true);
    expect((await getRomMenu('mo1', 'mlook'))?.look).toEqual(dark);
    js = await jobsOf('mlook');
    expect(js.at(-1)!.args).toMatchObject({ t: 'U', L: 1, S: 1, P: [0x222, 0xccc, 0xfff, 0x47c] });
    // The default look sent: nothing stored, nothing sent.
    expect((await saveRomMenu('mo1', 'u1', 'mlook', { look: { layout: 'list', show: { notes: true, hints: true }, colours: [0xaaa, 0, 0xfff, 0x68b] } })).ok).toBe(true);
    expect(await getRomMenu('mo1', 'mlook')).not.toHaveProperty('look');
    const last = (await jobsOf('mlook')).at(-1)!.args as Record<string, unknown>;
    for (const k of ['L', 'S', 'P']) expect(last).not.toHaveProperty(k);
  });
});
