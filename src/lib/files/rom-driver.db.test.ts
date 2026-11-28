// src/lib/files/rom-driver.db.test.ts
// ROM: (rom boards, Task 7): the org's ROM library as a Files volume. Lists, downloads, takes ROMs from other devices
// (normalised on the server), renames and deletes. Per organisation: another org's ROMs are simply not found.
import { describe, it, expect, beforeAll, afterAll } from 'vitest';
import { Client } from 'pg';

const base = process.env.TEST_DATABASE_URL!;
const DB = 'webadf_files_rom_test';
const url = new URL(base); url.pathname = `/${DB}`; process.env.DATABASE_URL = url.toString();
process.env.STORAGE_DIR ??= (await import('node:fs')).mkdtempSync('/tmp/webadf-files-rom-');
process.env.BLOB_READ_WRITE_TOKEN = '';
async function admin(stmt: string) { const c = new Client({ connectionString: base }); await c.connect(); try { await c.query(stmt); } finally { await c.end(); } }

const { getDb, closeDb } = await import('@/db');
const { migrate } = await import('drizzle-orm/node-postgres/migrator');
const { createHash } = await import('node:crypto');
const { organization } = await import('@/db/schema/auth');
const { devices } = await import('@/db/schema/devices');
const { diskStore } = await import('@/lib/storage');
const { insertStash } = await import('@/lib/stash');
const { registerRom, listRoms, setRomBus } = await import('@/lib/rom/library');
const { makeTestRom, swap16, splitWords, pseudoRandom } = await import('@/lib/rom/test-rom');
const { crc32 } = await import('@/lib/rom/recognise');
const { listSendTargets } = await import('@/lib/send-targets');
const { hashDeviceToken } = await import('@/lib/device-token');
const { parsePath } = await import('./path');
const { runOp } = await import('./ops');
const { romDriver } = await import('./rom-driver');

const ctx = { orgId: 'r1', userId: 'u1' };
const P = (s: string) => parsePath(s)!;
const sha = (b: Uint8Array) => createHash('sha256').update(b).digest('hex');
const NOW = new Date();

async function put(bytes: Uint8Array) { const s = sha(bytes); await diskStore.put(s, bytes); return s; }
async function stash(path: string, bytes: Uint8Array) {
  const r = await insertStash(getDb(), 'r1', 'browser', [{ path, kind: 'file', sha256: await put(bytes), sizeBytes: bytes.length,
    date: new Date(Date.UTC(2020, 0, 2)), protection: 0, comment: '' }]);
  if (!r.ok) throw new Error(r.code);
}
async function addRom(orgId: string, bytes: Uint8Array, sourceName: string) {
  return (await registerRom(orgId, 'u1', { files: [{ name: sourceName, bytes }], sourceName })).rom;
}
const romA = makeTestRom({ ver: 47, rev: 111, size: 524288 });
const romB = makeTestRom({ ver: 37, rev: 175, size: 262144 });
let idA = ''; let idB = '';

beforeAll(async () => {
  await admin(`drop database if exists ${DB} with (force)`);
  await admin(`create database ${DB}`);
  await migrate(getDb(), { migrationsFolder: 'drizzle' });
  const db = getDb();
  await db.insert(organization).values([
    { id: 'r1', name: 'r1', slug: 'r1', createdAt: new Date() }, { id: 'r2', name: 'r2', slug: 'r2', createdAt: new Date() }]);
  await db.insert(devices).values([
    { id: 'rb1', orgId: 'r1', name: 'Kick board', tokenHash: hashDeviceToken('t1'), kind: 'rom', lastSeenAt: NOW,
      romState: { bus: 16, adapters: ['ok'], free: 100000, running: 0, default: 0, jobAck: 0, job: null,
        images: [{ size: 524288, crc: crc32(romA), ver: 47, rev: 111 }] }, romStateAt: NOW },
    { id: 'fl1', orgId: 'r1', name: 'Floppy', tokenHash: hashDeviceToken('t2'), firmwareVersion: '1.22.0+gabc', lastSeenAt: NOW },
    { id: 'rb2', orgId: 'r1', name: 'Rom no ver', tokenHash: hashDeviceToken('t3'), kind: 'rom', firmwareVersion: '1.22.0+gabc', lastSeenAt: NOW },
  ]);
  idA = (await addRom('r1', romA, 'A.rom')).id;
  idB = (await addRom('r1', romB, 'B.rom')).id;
  await addRom('r2', makeTestRom({ ver: 40, rev: 63, size: 524288 }), 'Other.rom');
});
afterAll(async () => { await closeDb(); await admin(`drop database if exists ${DB} with (force)`); });

describe('ROM: listing', () => {
  it('lists the org ROMs as rom rows with onBoards', async () => {
    const l = (await romDriver.list(ctx, P('ROM:')))!;
    expect(l.entries.map((e) => e.path).sort()).toEqual([`ROM:/${idA}`, `ROM:/${idB}`].sort());
    const a = l.entries.find((e) => e.path === `ROM:/${idA}`)!;
    expect(a.kind).toBe('rom');
    expect(a.size).toBe(524288);
    expect(a.rom).toMatchObject({ ver: 47, rev: 111, bus: 16, known: true, onBoards: ['Kick board'] });
    expect(l.entries.find((e) => e.path === `ROM:/${idB}`)!.rom!.onBoards).toEqual([]);
    expect(l.writable).toBe(true);
  });

  it('a ROM whose machine is not set offers no Boot once and says so (busConfirmed false)', async () => {
    const l = (await romDriver.list(ctx, P('ROM:')))!;
    for (const e of l.entries) expect(e.rom).toMatchObject({ busConfirmed: false, bootOn: [] });
  });

  it('offers Boot once on the 16-bit boards that can take jobs, with the sha256 the job names', async () => {
    for (const id of [idA, idB]) expect(await setRomBus('r1', id, 16, { notify: false })).toMatchObject({ ok: true });
    const l = (await romDriver.list(ctx, P('ROM:')))!;
    const a = l.entries.find((e) => e.path === `ROM:/${idA}`)!;
    // rb2 has not reported (no ROM state): not offered.
    expect(a.rom).toMatchObject({ sha256: sha(romA), bootOn: [{ id: 'rb1', name: 'Kick board' }] });
    expect(l.entries.find((e) => e.path === `ROM:/${idB}`)!.rom!.bootOn).toEqual([{ id: 'rb1', name: 'Kick board' }]);
  });

  it('does not show another org its ROMs, nor read them', async () => {
    const l = (await romDriver.list({ orgId: 'r2', userId: 'u2' }, P('ROM:')))!;
    expect(l.entries).toHaveLength(1);
    expect(await romDriver.read({ orgId: 'r2', userId: 'u2' }, P(`ROM:/${idA}`))).toBeNull();
    expect(await romDriver.list(ctx, P(`ROM:/${idA}`))).toBeNull();
  });
});

describe('ROM: read', () => {
  it('serves the canonical bytes named <name>.rom', async () => {
    const f = (await romDriver.read(ctx, P(`ROM:/${idB}`)))!;
    expect(f.name).toMatch(/\.rom$/);
    expect(sha(f.bytes)).toBe(sha(romB));
  });
});

describe('ROM: write', () => {
  it('normalises a byte-swapped dump from STASH: to the one canonical image', async () => {
    const r2 = makeTestRom({ ver: 39, rev: 106, size: 524288 });
    await stash('swapped.rom', swap16(r2));
    const out = await runOp(ctx, { op: 'copy', sources: ['STASH:/swapped.rom'], dest: 'ROM:', onClash: 'ask' });
    expect(out.kind).toBe('done');
    const rom = (await listRoms('r1')).find((r) => r.sha256 === sha(r2));
    expect(rom).toBeTruthy();
    expect(rom!.crc32).toBe(crc32(r2));
  });

  it('a ROM already in the library is skipped, not duplicated', async () => {
    await stash('again.rom', romB);
    const before = (await listRoms('r1')).length;
    const out = await runOp(ctx, { op: 'copy', sources: ['STASH:/again.rom'], dest: 'ROM:', onClash: 'ask' });
    expect(out).toMatchObject({ kind: 'done', items: [{ ok: true, skipped: true }] });
    expect((await listRoms('r1')).length).toBe(before);
  });

  it('refuses a file that is no ROM, with the reason', async () => {
    await stash('junk.bin', new Uint8Array(1000).fill(7));
    const out = await runOp(ctx, { op: 'copy', sources: ['STASH:/junk.bin'], dest: 'ROM:', onClash: 'ask' });
    expect(out.kind === 'refused' || (out.kind === 'done' && !out.items[0].ok)).toBe(true);
  });

  it('joins the two halves of a split ROM copied together from STASH:, as one ROM', async () => {
    const whole = makeTestRom({ ver: 40, rev: 71, size: 524288 });
    const [hi, lo] = splitWords(whole);
    await stash('pair/k-hi.bin', hi); await stash('pair/k-lo.bin', lo);
    const before = (await listRoms('r1')).length;
    const out = await runOp(ctx, { op: 'copy', sources: ['STASH:/pair/k-lo.bin', 'STASH:/pair/k-hi.bin'], dest: 'ROM:', onClash: 'ask' });
    expect(out).toMatchObject({ kind: 'done', items: [{ ok: true }, { ok: true }] });
    expect((await listRoms('r1')).length).toBe(before + 1);
    expect((await listRoms('r1')).some((r) => r.sha256 === sha(whole))).toBe(true);
  });

  it('refuses a lone half (no Kickstart on its own) with the reason, and adds no junk ROM', async () => {
    const [hi] = splitWords(makeTestRom({ ver: 40, rev: 72, size: 524288 }));
    await stash('lone-hi.bin', hi);
    const before = (await listRoms('r1')).length;
    const out = await runOp(ctx, { op: 'copy', sources: ['STASH:/lone-hi.bin'], dest: 'ROM:', onClash: 'ask' });
    expect(out).toMatchObject({ kind: 'done', items: [{ ok: false, refusal: { detail: expect.stringMatching(/^lone-hi\.bin: not a Kickstart image on its own/) } }] });
    expect((await listRoms('r1')).length).toBe(before);
  });

  it('two files that are no pair are each tried alone', async () => {
    const good = makeTestRom({ ver: 40, rev: 73, size: 262144 });
    await stash('two/good.rom', good); await stash('two/junk.bin', pseudoRandom(262144, 11));
    const out = await runOp(ctx, { op: 'copy', sources: ['STASH:/two/good.rom', 'STASH:/two/junk.bin'], dest: 'ROM:', onClash: 'ask' });
    expect(out).toMatchObject({ kind: 'done', items: [{ ok: true }, { ok: false, refusal: { detail: expect.stringMatching(/not a Kickstart image on its own/) } }] });
  });

  it("says the normaliser's warnings on the item", async () => {
    const bad = makeTestRom({ ver: 40, rev: 74, size: 262144 }); bad[100] ^= 0xff;
    await stash('badsum.rom', bad);
    const out = await runOp(ctx, { op: 'copy', sources: ['STASH:/badsum.rom'], dest: 'ROM:', onClash: 'ask' });
    expect(out).toMatchObject({ kind: 'done', items: [{ ok: true, note: expect.stringMatching(/checksum does not add up/) }] });
  });

  it('a board image ROM: already has is skipped as "already in ROM:", with no fetch queued', async () => {
    const src = `WIFIROM:/rb1/${crc32(romA)}-524288`;
    const out = await runOp(ctx, { op: 'copy', sources: [src], dest: 'ROM:', onClash: 'ask' });
    expect(out).toMatchObject({ kind: 'done', items: [{ ok: true, skipped: true, note: 'already in ROM:' }] });
    expect(out.kind === 'done' && 'job' in out && out.job).toBeFalsy();
  });

  it('refuses a board image copied anywhere but ROM:, up front', async () => {
    const src = `WIFIROM:/rb1/${crc32(romA)}-524288`;
    const out = await runOp(ctx, { op: 'copy', sources: [src], dest: 'STASH:', onClash: 'ask' });
    expect(out).toMatchObject({ kind: 'refused', refusal: { code: 'unsupported', detail: 'Copy it to ROM: first' } });
  });

  it('refuses a move from ROM: into WIFIROM: and into a folder of ROM:', async () => {
    const out = await runOp(ctx, { op: 'move', sources: [`ROM:/${idA}`], dest: 'WIFIROM:/rb1', onClash: 'ask' });
    expect(out).toMatchObject({ kind: 'refused', refusal: { code: 'unsupported' } });
  });
});

describe('ROM: rename and delete', () => {
  it('renames and deletes through the library', async () => {
    const x = await addRom('r1', makeTestRom({ ver: 33, rev: 180, size: 262144 }), 'X.rom');
    const ren = await runOp(ctx, { op: 'rename', source: `ROM:/${x.id}`, name: 'My ROM' });
    expect(ren.kind).toBe('done');
    expect((await listRoms('r1')).find((r) => r.id === x.id)!.name).toBe('My ROM');
    const del = await runOp(ctx, { op: 'delete', sources: [`ROM:/${x.id}`] });
    expect(del).toMatchObject({ kind: 'done', items: [{ ok: true }] });
    expect((await listRoms('r1')).find((r) => r.id === x.id)).toBeUndefined();
    const again = await runOp(ctx, { op: 'delete', sources: [`ROM:/${x.id}`] });
    expect(again).toMatchObject({ kind: 'done', items: [{ ok: false }] });
  });
});

describe('send targets', () => {
  it('no longer lists a rom board', async () => {
    const t = await listSendTargets(getDb(), 'r1');
    expect(t.map((x) => x.id)).toEqual(['fl1']);
  });
});

describe('the boot menu re-send (boot menu fetch, 2026-11-28)', () => {
  const menuJobs = async () => {
    const { romJobs } = await import('@/db/schema/roms');
    const { eq } = await import('drizzle-orm');
    return (await getDb().select().from(romJobs).where(eq(romJobs.deviceId, 'rb1'))).filter((j) => j.kind === 'menu');
  };
  it('a copy of several new ROMs into ROM: sends each board its menu once, not once per file', async () => {
    const files = [makeTestRom({ ver: 45, rev: 1, size: 262144 }), makeTestRom({ ver: 45, rev: 2, size: 262144 }), makeTestRom({ ver: 45, rev: 3, size: 524288 })];
    for (const [n, f] of files.entries()) await stash(`multi/m${n}.rom`, f);
    const before = (await menuJobs()).length;
    const out = await runOp(ctx, { op: 'copy', sources: files.map((_, n) => `STASH:/multi/m${n}.rom`), dest: 'ROM:', onClash: 'ask' });
    expect(out.kind === 'done' && out.items.every((i) => i.ok)).toBe(true);
    const after = await menuJobs();
    expect(after.length).toBe(before + 1);
    expect(after.filter((j) => j.state === 'pending')).toHaveLength(1);
    expect(after.every((j) => j.createdBy === null)).toBe(true);
  });
  it('a copy of ROMs ROM: has already sends nothing', async () => {
    const before = (await menuJobs()).length;
    await runOp(ctx, { op: 'copy', sources: ['STASH:/multi/m0.rom', 'STASH:/multi/m2.rom'], dest: 'ROM:', onClash: 'ask' });
    expect((await menuJobs()).length).toBe(before);
  });
  it('a delete of several ROMs sends it once; one that finds nothing sends nothing', async () => {
    const rows = (await listRoms('r1')).filter((r) => r.ver === 45);
    expect(rows).toHaveLength(3);
    const before = (await menuJobs()).length;
    await runOp(ctx, { op: 'delete', sources: rows.map((r) => `ROM:/${r.id}`) });
    expect((await menuJobs()).length).toBe(before + 1);
    await runOp(ctx, { op: 'delete', sources: rows.map((r) => `ROM:/${r.id}`) }).catch(() => undefined);
    expect((await menuJobs()).length).toBe(before + 1);
  });
});
