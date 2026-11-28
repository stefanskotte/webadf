// src/lib/files/wifirom-driver.db.test.ts
// WIFIROM: (rom boards, Task 7): the org's ROM boards and the images each reports. Copies to and from ROM: become
// queued board jobs; moves between them are refused; an offline board or one whose Amiga is off refuses writes.
import { describe, it, expect, beforeAll, afterAll } from 'vitest';
import { Client } from 'pg';

const base = process.env.TEST_DATABASE_URL!;
const DB = 'webadf_files_wifirom_test';
const url = new URL(base); url.pathname = `/${DB}`; process.env.DATABASE_URL = url.toString();
process.env.STORAGE_DIR ??= (await import('node:fs')).mkdtempSync('/tmp/webadf-files-wifirom-');
process.env.BLOB_READ_WRITE_TOKEN = '';
async function admin(stmt: string) { const c = new Client({ connectionString: base }); await c.connect(); try { await c.query(stmt); } finally { await c.end(); } }

const { getDb, closeDb } = await import('@/db');
const { migrate } = await import('drizzle-orm/node-postgres/migrator');
const { eq } = await import('drizzle-orm');
const { createHash } = await import('node:crypto');
const { organization } = await import('@/db/schema/auth');
const { devices } = await import('@/db/schema/devices');
const { roms } = await import('@/db/schema/roms');
const { diskStore } = await import('@/lib/storage');
const { registerRom } = await import('@/lib/rom/library');
const { listRomJobs } = await import('@/lib/rom/jobs');
const { makeTestRom } = await import('@/lib/rom/test-rom');
const { crc32 } = await import('@/lib/rom/recognise');
const { hashDeviceToken } = await import('@/lib/device-token');
const { parsePath } = await import('./path');
const { runOp } = await import('./ops');
const { wifiromDriver } = await import('./wifirom-driver');

const ctx = { orgId: 'w1', userId: 'u1' };
const P = (s: string) => parsePath(s)!;
const sha = (b: Uint8Array) => createHash('sha256').update(b).digest('hex');
const NOW = new Date();
const romA = makeTestRom({ ver: 47, rev: 111, size: 524288 });
const romB = makeTestRom({ ver: 37, rev: 175, size: 262144 });
const romC = makeTestRom({ ver: 40, rev: 68, size: 262144 });   // in the library, on no board
const state = (over: Record<string, unknown> = {}) => ({
  bus: 16, adapters: ['ok'], free: 600000, running: 0, default: 1, jobAck: 0, job: null,
  images: [{ size: 524288, crc: crc32(romA), ver: 47, rev: 111 }, { size: 262144, crc: crc32(romB), ver: 37, rev: 175 },
    { size: 262144, crc: 'deadbeef', ver: null, rev: null }], ...over,
});
const dev = (id: string, over: Record<string, unknown> = {}) => ({
  id, orgId: 'w1', name: `Board ${id}`, tokenHash: hashDeviceToken(`tok-${id}`), kind: 'rom', lastSeenAt: NOW, romState: state(), romStateAt: NOW, ...over,
}) as typeof devices.$inferInsert;
const ids: Record<string, string> = {};

async function addRom(orgId: string, bytes: Uint8Array, sourceName: string) {
  return (await registerRom(orgId, 'u1', { files: [{ name: sourceName, bytes }], sourceName })).rom;
}

beforeAll(async () => {
  await admin(`drop database if exists ${DB} with (force)`);
  await admin(`create database ${DB}`);
  await migrate(getDb(), { migrationsFolder: 'drizzle' });
  const db = getDb();
  await db.insert(organization).values([
    { id: 'w1', name: 'w1', slug: 'w1', createdAt: new Date() }, { id: 'w2', name: 'w2', slug: 'w2', createdAt: new Date() }]);
  await db.insert(devices).values([
    dev('wb'), dev('woff', { lastSeenAt: new Date(NOW.getTime() - 5 * 60_000) }),
    dev('wnoreport', { romState: null, romStateAt: null }),
    dev('wamiga', { romState: state({ adapters: ['ok', 'absent'] }) }),
    dev('werror', { romState: state({ adapters: ['ok', 'error'] }) }),
    dev('w32', { romState: state({ bus: 32, images: [] }) }),
    dev('wonce'),
    dev('wother', { orgId: 'w2' }),
    { id: 'wfloppy', orgId: 'w1', name: 'Floppy', tokenHash: hashDeviceToken('tf') },
  ]);
  ids.a = (await addRom('w1', romA, 'A.rom')).id;
  ids.b = (await addRom('w1', romB, 'B.rom')).id;
  ids.c = (await addRom('w1', romC, 'C.rom')).id;
  // Set as 16-bit, as the ROM: row's Machine control does (a test ROM is no official Kickstart).
  await getDb().update(roms).set({ busConfirmed: true }).where(eq(roms.orgId, 'w1'));
});
afterAll(async () => { await closeDb(); await admin(`drop database if exists ${DB} with (force)`); });

const key = (b: Uint8Array) => `${crc32(b)}-${b.length}`;
// Without the boot menu re-sends a library change queues (automatic menu jobs, library.ts): not what this file tests.
const jobs = async (id: string) => (await listRomJobs('w1', id, 50)).filter((j) => !(j.kind === 'menu' && j.auto));

describe('WIFIROM: listing', () => {
  it('lists only the org rom boards, with offline and Amiga-off marks', async () => {
    const l = (await wifiromDriver.list(ctx, P('WIFIROM:')))!;
    const by = new Map(l.entries.map((e) => [e.path, e]));
    expect([...by.keys()].sort()).toEqual(['WIFIROM:/w32', 'WIFIROM:/wamiga', 'WIFIROM:/wb', 'WIFIROM:/werror', 'WIFIROM:/wnoreport', 'WIFIROM:/woff', 'WIFIROM:/wonce']);
    expect(by.get('WIFIROM:/wb')).toMatchObject({ kind: 'romboard', name: 'Board wb', marks: [] });
    expect(by.get('WIFIROM:/woff')!.marks).toEqual(['offline']);
    expect(by.get('WIFIROM:/wamiga')!.marks).toEqual(['amiga-off']);
    expect(by.get('WIFIROM:/wnoreport')!.marks).toEqual(['no-report']);
    expect(by.get('WIFIROM:/werror')!.marks).toEqual(['adapter-error']);
    const er = (await wifiromDriver.list(ctx, P('WIFIROM:/werror')))!;
    expect(er.writable).toBe(false);
    expect(er.readOnlyReason).toBe("An adapter isn't answering properly");
    const nr = (await wifiromDriver.list(ctx, P('WIFIROM:/wnoreport')))!;
    expect(nr.writable).toBe(false);
    expect(nr.readOnlyReason).toBe("The board hasn't reported its ROMs yet");
  });

  it('lists a board images in menu order with running, default and known', async () => {
    const l = (await wifiromDriver.list(ctx, P('WIFIROM:/wb')))!;
    expect(l.entries.map((e) => e.path)).toEqual([
      `WIFIROM:/wb/${key(romA)}`, `WIFIROM:/wb/${key(romB)}`, 'WIFIROM:/wb/deadbeef-262144']);
    expect(l.entries[0]).toMatchObject({ kind: 'rom', name: expect.any(String), size: 524288,
      rom: { ver: 47, rev: 111, running: true, isDefault: false, known: true, bus: 16, menu: 1 } });
    expect(l.entries[1].rom).toMatchObject({ running: false, isDefault: true, known: true });
    expect(l.entries[2]).toMatchObject({ name: 'Unknown ROM (deadbeef)', rom: { known: false } });
    expect(l.writable).toBe(true);
  });

  it('marks a once image (Boot once) "once", and only that one', async () => {
    const st = state();
    await getDb().update(devices).set({ romState: { ...st, images: [st.images[0], { ...st.images[1], once: true }, st.images[2]] } as never })
      .where(eq(devices.id, 'wonce'));
    const l = (await wifiromDriver.list(ctx, P('WIFIROM:/wonce')))!;
    expect(l.entries.map((e) => e.marks.includes('once'))).toEqual([false, true, false]);
    expect(l.entries[1].rom?.once).toBe(true);
    expect(l.entries[0].rom).not.toHaveProperty('once');
  });

  it('an offline board lists read-only with its mark; another org board is not found', async () => {
    const l = (await wifiromDriver.list(ctx, P('WIFIROM:/woff')))!;
    expect(l.writable).toBe(false);
    expect(l.entries).toHaveLength(3);
    expect(await wifiromDriver.list(ctx, P('WIFIROM:/wother'))).toBeNull();
    expect(await wifiromDriver.list(ctx, P('WIFIROM:/wfloppy'))).toBeNull();
    expect(await wifiromDriver.list(ctx, P(`WIFIROM:/wb/${key(romA)}`))).toBeNull();
  });
});

describe('copy ROM: -> WIFIROM:', () => {
  it('queues an add job and returns its id', async () => {
    const out = await runOp(ctx, { op: 'copy', sources: [`ROM:/${ids.c}`], dest: 'WIFIROM:/wb', onClash: 'ask' });
    expect(out.kind).toBe('done');
    const js = await jobs('wb');
    expect(js).toHaveLength(1);
    expect(js[0]).toMatchObject({ kind: 'add', state: 'pending', args: { sha256: sha(romC), size: 262144, bus: 16 } });
    expect(out.kind === 'done' && out.job).toMatchObject({ id: js[0].id, files: 1 });
  });

  it('skips a ROM the board already holds', async () => {
    const before = (await jobs('wb')).length;
    const out = await runOp(ctx, { op: 'copy', sources: [`ROM:/${ids.a}`], dest: 'WIFIROM:/wb', onClash: 'ask' });
    expect(out).toMatchObject({ kind: 'done', items: [{ ok: true, skipped: true }] });
    expect((await jobs('wb')).length).toBe(before);
  });

  it('refuses an offline board', async () => {
    const out = await runOp(ctx, { op: 'copy', sources: [`ROM:/${ids.c}`], dest: 'WIFIROM:/woff', onClash: 'ask' });
    expect(out).toMatchObject({ kind: 'refused', refusal: { detail: 'Board is offline' } });
    expect(await jobs('woff')).toHaveLength(0);
  });

  it('refuses when the Amiga is off', async () => {
    const out = await runOp(ctx, { op: 'copy', sources: [`ROM:/${ids.c}`], dest: 'WIFIROM:/wamiga', onClash: 'ask' });
    expect(out).toMatchObject({ kind: 'refused', refusal: { detail: 'Amiga is off' } });
  });

  it('refuses a 32-bit ROM to a 16-bit board', async () => {
    await getDb().update(roms).set({ bus: 32 }).where(eq(roms.id, ids.c));
    const out = await runOp(ctx, { op: 'copy', sources: [`ROM:/${ids.c}`], dest: 'WIFIROM:/wb', onClash: 'ask' });
    expect(out).toMatchObject({ kind: 'refused', refusal: { detail: expect.stringMatching(/32-bit.*16-bit|bus/i) } });
    await getDb().update(roms).set({ bus: 16 }).where(eq(roms.id, ids.c));
  });

  it('refuses a ROM whose machine is not set, whatever its guessed bus', async () => {
    const before = (await jobs('wb')).length;
    await getDb().update(roms).set({ busConfirmed: false }).where(eq(roms.id, ids.c));
    const out = await runOp(ctx, { op: 'copy', sources: [`ROM:/${ids.c}`], dest: 'WIFIROM:/wb', onClash: 'ask' });
    expect(JSON.stringify(out)).toContain('Set which Amiga this ROM is for in ROM: first');
    expect(out).not.toMatchObject({ kind: 'done', items: [{ ok: true }] });
    expect((await jobs('wb')).length).toBe(before);
    await getDb().update(roms).set({ busConfirmed: true }).where(eq(roms.id, ids.c));
  });

  it('refuses a move either way', async () => {
    const a = await runOp(ctx, { op: 'move', sources: [`ROM:/${ids.c}`], dest: 'WIFIROM:/wb', onClash: 'ask' });
    expect(a).toMatchObject({ kind: 'refused', refusal: { code: 'unsupported' } });
    const b = await runOp(ctx, { op: 'move', sources: [`WIFIROM:/wb/${key(romB)}`], dest: 'ROM:', onClash: 'ask' });
    expect(b).toMatchObject({ kind: 'refused', refusal: { code: 'unsupported' } });
  });
});

describe('copy WIFIROM: -> ROM:', () => {
  it('queues a fetch job', async () => {
    const out = await runOp(ctx, { op: 'copy', sources: [`WIFIROM:/wb/deadbeef-262144`], dest: 'ROM:', onClash: 'ask' });
    expect(out.kind).toBe('done');
    const j = (await jobs('wb')).find((x) => x.kind === 'fetch')!;
    expect(j.args).toEqual({ crc: 'deadbeef', size: 262144 });
    expect(out.kind === 'done' && out.job).toMatchObject({ id: j.id, files: 1 });
  });

  it('refuses a fetch from an offline board', async () => {
    const out = await runOp(ctx, { op: 'copy', sources: [`WIFIROM:/woff/deadbeef-262144`], dest: 'ROM:', onClash: 'ask' });
    expect(out).toMatchObject({ kind: 'refused', refusal: { detail: 'Board is offline' } });
  });

  it('a fetch of a size that is no ROM size, or an image the board does not report, queues nothing', async () => {
    const before = (await jobs('wb')).length;
    for (const src of ['WIFIROM:/wb/deadbeef-1024', `WIFIROM:/wb/${key(romC)}`]) {
      expect(await runOp(ctx, { op: 'copy', sources: [src], dest: 'ROM:', onClash: 'ask' })).toMatchObject({ kind: 'refused', refusal: { code: 'not_found' } });
    }
    // The ROM: writer checks too, should a source get past collect.
    const { romDriver } = await import('./rom-driver');
    const w = await romDriver.write!({ ...ctx, versions: [] }, P('ROM:'), [{ source: `WIFIROM:/wb/${key(romC)}`, items: [] }], 'ask');
    expect(w).toMatchObject({ kind: 'done', items: [{ ok: false, refusal: { code: 'not_found' } }] });
    expect((await jobs('wb')).length).toBe(before);
  });

  it('an image the board does not report is not found', async () => {
    const out = await runOp(ctx, { op: 'copy', sources: [`WIFIROM:/wb/00000000-262144`], dest: 'ROM:', onClash: 'ask' });
    expect(out).toMatchObject({ kind: 'refused', refusal: { code: 'not_found' } });
  });
});

describe('delete inside a board', () => {
  it('queues a remove job', async () => {
    const out = await runOp(ctx, { op: 'delete', sources: [`WIFIROM:/wb/${key(romB)}`] });
    expect(out).toMatchObject({ kind: 'done', items: [{ ok: true }] });
    const j = (await jobs('wb')).find((x) => x.kind === 'remove')!;
    expect(j.args).toEqual({ crc: crc32(romB), size: 262144 });
  });

  it('refuses to remove the running image, and an offline board', async () => {
    const run = await runOp(ctx, { op: 'delete', sources: [`WIFIROM:/wb/${key(romA)}`] });
    expect(run).toMatchObject({ kind: 'done', items: [{ ok: false }] });
    const off = await runOp(ctx, { op: 'delete', sources: [`WIFIROM:/woff/${key(romB)}`] });
    expect(off).toMatchObject({ kind: 'refused', refusal: { detail: 'Board is offline' } });
  });

  it('cannot rename or delete a board', async () => {
    const out = await runOp(ctx, { op: 'delete', sources: ['WIFIROM:/wb'] });
    expect(out.kind === 'refused' || (out.kind === 'done' && !out.items[0].ok)).toBe(true);
  });
});
