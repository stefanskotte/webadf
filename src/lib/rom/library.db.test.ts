import { describe, it, expect, beforeAll, afterAll, vi } from 'vitest';
import { Client } from 'pg';

const base = process.env.TEST_DATABASE_URL!;
const DB = 'webadf_rom_library_test';
const url = new URL(base); url.pathname = `/${DB}`; process.env.DATABASE_URL = url.toString();
process.env.STORAGE_DIR ??= (await import('node:fs')).mkdtempSync('/tmp/webadf-rom-lib-');
process.env.BLOB_READ_WRITE_TOKEN = '';
let session = { orgId: 'o1', userId: 'u1', email: 'a@b.test' };
vi.mock('@/lib/session', () => ({ requireOrg: async () => session }));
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
const { registerRom, listRoms, renameRom, deleteRom, setRomBus } = await import('./library');
const { makeTestRom, pseudoRandom, swap16, splitWords } = await import('./test-rom');
const { RomLayoutError } = await import('./layout');

const sha = (b: Uint8Array) => createHash('sha256').update(b).digest('hex');
const add = (org: string, bytes: Uint8Array, name: string) => registerRom(org, 'u1', { files: [{ name, bytes }], sourceName: name });
const { POST: postRom } = await import('@/app/api/roms/route');
const { PATCH } = await import('@/app/api/roms/[id]/route');
const { KNOWN_ROMS } = await import('./known-roms');
const { crc32 } = await import('./recognise');

beforeAll(async () => {
  await admin(`drop database if exists ${DB} with (force)`);
  await admin(`create database ${DB}`);
  await migrate(getDb(), { migrationsFolder: 'drizzle' });
  await getDb().insert(organization).values(['o1', 'o2'].map((id) => ({ id, name: id, slug: id, createdAt: new Date() })));
});
afterAll(async () => { await closeDb(); await admin(`drop database if exists ${DB} with (force)`); });

describe('ROM library', () => {
  const rom = makeTestRom({ ver: 47, rev: 111, size: 524288 });

  it('registering the same image twice returns existed and keeps one row; stores the bytes itself', async () => {
    const a = await add('o1', rom, 'k.rom');
    const b = await add('o1', rom, 'k.rom');
    expect(a.existed).toBe(false);
    expect(b.existed).toBe(true);
    expect(b.rom.id).toBe(a.rom.id);
    expect((await listRoms('o1')).length).toBe(1);
    expect(a.rom.sha256).toBe(sha(rom));
    expect(await diskStore.read(sha(rom))).toEqual(rom);
    const [blob] = await getDb().select().from(blobs).where(eq(blobs.sha256, sha(rom)));
    expect(blob).toMatchObject({ sizeBytes: rom.length, crc32: a.rom.crc32 });
  });

  it('normalises on the server: a byte-swapped dump and a split pair are the same canonical ROM', async () => {
    const r = makeTestRom({ ver: 40, rev: 70, size: 524288 });
    const one = await add('o2', swap16(r), 'swapped.bin');
    expect(one.rom.sha256).toBe(sha(r));
    const [hi, lo] = splitWords(r);
    const two = await registerRom('o2', 'u1', { files: [{ name: 'hi', bytes: hi }, { name: 'lo', bytes: lo }], sourceName: 'hi + lo' });
    expect(two).toMatchObject({ existed: true, rom: { id: one.rom.id } });
  });

  it('recognises from the bytes, whatever the client says', async () => {
    const r = makeTestRom({ ver: 40, rev: 68, size: 262144 });
    const { rom: row } = await add('o1', r, 'Kickstart 3.1 (claimed).rom');
    expect(row.kind).toBe('kickstart');
    expect(row.ver).toBe(40);
    expect(row.rev).toBe(68);
    expect(row.size).toBe(262144);
  });

  it('refuses a 1 MB file and a lone file that is no Kickstart, storing nothing', async () => {
    const big = pseudoRandom(1 << 20);
    await expect(add('o1', big, 'big.rom')).rejects.toBeInstanceOf(RomLayoutError);
    const junk = pseudoRandom(262144, 99);
    await expect(add('o1', junk, 'half.bin')).rejects.toThrow(/not a Kickstart image on its own/);
    expect(await diskStore.stat(sha(junk))).toBeNull();
    expect((await getDb().select().from(roms).where(eq(roms.sha256, sha(junk)))).length).toBe(0);
  });

  it('listRoms shows an org its own ROMs only', async () => {
    const own = makeTestRom({ ver: 45, rev: 57, size: 524288 });
    await add('o2', own, 'mine-o2.rom');
    expect((await listRoms('o1')).some((r) => r.sha256 === sha(own))).toBe(false);
    expect((await listRoms('o2')).some((r) => r.sha256 === sha(own))).toBe(true);
    const o1 = new Set((await listRoms('o1')).map((r) => r.id));
    expect((await listRoms('o2')).some((r) => o1.has(r.id))).toBe(false);
  });

  it('rename trims and bounds; other orgs cannot rename or delete', async () => {
    const mine = (await listRoms('o1')).find((r) => r.sha256 === sha(rom))!;
    expect((await renameRom('o1', mine.id, '  My ROM  '))!.name).toBe('My ROM');
    expect(await renameRom('o1', mine.id, '   ')).toBeNull();
    expect(await renameRom('o1', mine.id, 'x'.repeat(65))).toBeNull();
    expect(await renameRom('o2', mine.id, 'stolen')).toBeNull();
    expect(await deleteRom('o2', mine.id)).toBe(false);
    expect((await listRoms('o1')).find((x) => x.id === mine.id)!.name).toBe('My ROM');
  });

  it('delete removes the row, drops the entitlement, and a re-upload creates a fresh row', async () => {
    const mine = (await listRoms('o1')).find((r) => r.sha256 === sha(rom))!;
    const s = mine.sha256;
    expect(await deleteRom('o1', mine.id)).toBe(true);
    expect(await deleteRom('o1', mine.id)).toBe(false);
    expect((await listRoms('o1')).find((x) => x.id === mine.id)).toBeUndefined();
    expect(await getDb().select().from(entitlements).where(and(eq(entitlements.orgId, 'o1'), eq(entitlements.sha256, s)))).toHaveLength(0);
    const again = await add('o1', rom, 'k.rom');
    expect(again.existed).toBe(false);
    expect(again.rom.id).not.toBe(mine.id);
    expect(await getDb().select().from(entitlements).where(and(eq(entitlements.orgId, 'o1'), eq(entitlements.sha256, s)))).toHaveLength(1);
  });

  it('keeps the entitlement when a disk of the same org has the same sha', async () => {
    const r = makeTestRom({ ver: 37, rev: 175, size: 262144 });
    const { rom: row } = await add('o1', r, 'shared.rom');
    const s = row.sha256;
    await getDb().insert(games).values({ id: 'g-shared', orgId: 'o1', title: 'T', sortTitle: 'T' });
    await getDb().insert(disks).values({ id: 'd-shared', gameId: 'g-shared', orgId: 'o1', diskNo: 1, sha256: s, sizeBytes: r.length });
    expect(await deleteRom('o1', row.id)).toBe(true);
    expect(await getDb().select().from(entitlements).where(and(eq(entitlements.orgId, 'o1'), eq(entitlements.sha256, s)))).toHaveLength(1);
  });

  it('blob GC after a delete leaves no blobs row without bytes, and a re-upload succeeds', async () => {
    const r = makeTestRom({ ver: 39, rev: 106, size: 524288 });
    const { rom: row } = await add('o1', r, 'gc.rom');
    const s = row.sha256;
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

    // A re-upload always carries the bytes, so it works whatever the GC took.
    const again = await add('o1', r, 'gc.rom');
    expect(again.existed).toBe(false);
    expect(await hasBytes()).toBe(true);
  });
});

describe('POST /api/roms', () => {
  const post = (org: string, body: BodyInit | null, opts: { type?: string; name?: string; len?: string } = {}) => {
    session = { orgId: org, userId: `u-${org}`, email: 'a@b.test' };
    const headers: Record<string, string> = { 'content-type': opts.type ?? 'application/octet-stream' };
    if (opts.len) headers['content-length'] = opts.len;
    return postRom(new Request(`http://x/api/roms?name=${encodeURIComponent(opts.name ?? 'k.rom')}`, { method: 'POST', headers, body }));
  };

  it('adds a ROM from the bytes sent, normalised', async () => {
    const r = makeTestRom({ ver: 40, rev: 72, size: 262144 });
    const res = await post('o1', swap16(r) as unknown as BodyInit, { name: 'swapped.rom' });
    expect(res.status).toBe(200);
    const j = await res.json();
    expect(j).toMatchObject({ existed: false, rom: { sha256: sha(r), ver: 40, rev: 72 } });
    expect(Array.isArray(j.warnings)).toBe(true);
  });

  it("a sha org A has cannot be claimed by org B without sending the bytes", async () => {
    const r = makeTestRom({ ver: 46, rev: 143, size: 524288 });
    expect((await post('o1', r as unknown as BodyInit)).status).toBe(200);
    // The old JSON claim by hash is refused, and grants nothing.
    const claim = await post('o2', JSON.stringify({ sha256: sha(r), size: r.length, sourceName: 'stolen.rom' }), { type: 'application/json' });
    expect(claim.status).toBe(415);
    // Bytes that are not the ROM (its hash as text, an empty body) add nothing either.
    expect((await post('o2', sha(r))).status).toBe(400);
    expect((await post('o2', null)).status).toBe(400);
    expect(await getDb().select().from(entitlements).where(and(eq(entitlements.orgId, 'o2'), eq(entitlements.sha256, sha(r))))).toHaveLength(0);
    expect((await listRoms('o2')).some((x) => x.sha256 === sha(r))).toBe(false);
    // Sending the bytes is what makes it org B's too.
    expect((await post('o2', r as unknown as BodyInit)).status).toBe(200);
    expect((await listRoms('o2')).some((x) => x.sha256 === sha(r))).toBe(true);
  });

  it('refuses a body over 600 KB, a lone half with the reason, and a missing name', async () => {
    expect((await post('o1', new Uint8Array(700 * 1024) as unknown as BodyInit)).status).toBe(413);
    const half = await post('o1', pseudoRandom(262144, 5) as unknown as BodyInit, { name: 'hi.bin' });
    expect(half.status).toBe(400);
    expect(await half.json()).toMatchObject({ error: 'not_a_rom', detail: expect.stringMatching(/^hi\.bin: not a Kickstart image on its own/) });
    expect((await post('o1', makeTestRom({ ver: 40, rev: 68, size: 262144 }) as unknown as BodyInit, { name: '' })).status).toBe(400);
  });
});

describe('which Amiga a ROM is for (roms.bus_confirmed)', () => {
  const patch = (id: string, body: unknown) => PATCH(new Request(`http://x/api/roms/${id}`, {
    method: 'PATCH', headers: { 'content-type': 'application/json' }, body: JSON.stringify(body),
  }), { params: Promise.resolve({ id }) });

  it('an official Kickstart (known crc) is confirmed with its bus, whatever the file is called', async () => {
    const img = makeTestRom({ ver: 40, rev: 68, size: 524288 });
    KNOWN_ROMS[crc32(img)] = { name: 'Test A1200', bus: 32 };
    try {
      const { rom: r } = await add('o1', img, 'my-a500.rom');
      expect(r).toMatchObject({ bus: 32, busConfirmed: true, name: 'Test A1200' });
      // Its bus is the list's: it cannot be set to the other one.
      expect(await setRomBus('o1', r.id, 16, { notify: false })).toEqual({ ok: false, reason: 'bus_known' });
      expect((await patch(r.id, { bus: 16 })).status).toBe(409);
      expect((await setRomBus('o1', r.id, 32, { notify: false })).ok).toBe(true);
    } finally {
      delete KNOWN_ROMS[crc32(img)];
    }
  });

  it('any other ROM: bus from its file name, else 16, only as a suggestion (unconfirmed)', async () => {
    const a = (await add('o1', makeTestRom({ ver: 46, rev: 200, size: 524288 }), 'kick.a1200.46.rom')).rom;
    expect(a).toMatchObject({ bus: 32, busConfirmed: false });
    const b = (await add('o1', makeTestRom({ ver: 46, rev: 201, size: 524288 }), 'my build.rom')).rom;
    expect(b).toMatchObject({ bus: 16, busConfirmed: false });
    // Added again by a person: still unconfirmed (only a board's copy back or the user confirms it).
    expect((await add('o1', makeTestRom({ ver: 46, rev: 201, size: 524288 }), 'kick.a1200.rom')).rom).toMatchObject({ bus: 16, busConfirmed: false });
  });

  it('a copy back from a board (boardBus) only suggests the board\'s bus, and leaves a row the org had as it was', async () => {
    const img = makeTestRom({ ver: 46, rev: 202, size: 524288 });
    const one = await registerRom('o2', null, { files: [{ name: 'From A500', bytes: img }], sourceName: 'From A500', lenient: true, boardBus: 32 });
    expect(one.rom).toMatchObject({ bus: 32, busConfirmed: false });
    const img2 = makeTestRom({ ver: 46, rev: 203, size: 524288 });
    const mine = (await add('o2', img2, 'x.rom')).rom;
    const back = await registerRom('o2', null, { files: [{ name: 'From A1200', bytes: img2 }], sourceName: 'From A1200', lenient: true, boardBus: 32 });
    expect(back).toMatchObject({ existed: true, rom: { id: mine.id, bus: 16, busConfirmed: false } });
  });

  it('an official Kickstart copied back from a board of the other bus keeps the list\'s bus, confirmed', async () => {
    const img = makeTestRom({ ver: 46, rev: 205, size: 524288 });
    KNOWN_ROMS[crc32(img)] = { name: 'Test A4000', bus: 32 };
    try {
      const r = await registerRom('o2', null, { files: [{ name: 'From A500', bytes: img }], sourceName: 'From A500', lenient: true, boardBus: 16 });
      expect(r.rom).toMatchObject({ bus: 32, busConfirmed: true });
    } finally {
      delete KNOWN_ROMS[crc32(img)];
    }
  });

  it('setRomBus: a bus other than 16 or 32 is bad_args', async () => {
    const r = (await add('o1', makeTestRom({ ver: 46, rev: 206, size: 524288 }), 'q.rom')).rom;
    expect(await setRomBus('o1', r.id, 8 as never, { notify: false })).toEqual({ ok: false, reason: 'bad_args' });
    expect((await listRoms('o1')).find((x) => x.id === r.id)).toMatchObject({ busConfirmed: false });
  });

  it('PATCH /api/roms/<id> { bus } sets it and confirms; org-scoped; 16 or 32 only; with a name too', async () => {
    const r = (await add('o1', makeTestRom({ ver: 46, rev: 204, size: 524288 }), 'z.rom')).rom;
    session = { orgId: 'o2', userId: 'u2', email: 'c@d.test' };
    try {
      expect((await patch(r.id, { bus: 32 })).status).toBe(404);
    } finally {
      session = { orgId: 'o1', userId: 'u1', email: 'a@b.test' };
    }
    expect((await listRoms('o1')).find((x) => x.id === r.id)).toMatchObject({ busConfirmed: false });
    for (const bad of [{ bus: 8 }, { bus: '32' }, { bus: '16' }, {}, { bus: null }, { bus: 16, busConfirmed: true }, { bus: 16, orgId: 'o2' }]) {
      expect((await patch(r.id, bad)).status).toBe(400);
    }
    const res = await patch(r.id, { bus: 32 });
    expect(res.status).toBe(200);
    expect((await res.json()).rom).toMatchObject({ id: r.id, bus: 32, busConfirmed: true });
    // The user knows their ROM: a confirmed one can be set to the other bus, and renamed with it.
    const both = await (await patch(r.id, { bus: 16, name: 'Mine' })).json();
    expect(both.rom).toMatchObject({ bus: 16, busConfirmed: true, name: 'Mine' });
    expect((await patch(r.id, { name: 'Renamed' })).status).toBe(200);
    expect((await patch('nope', { bus: 16 })).status).toBe(404);
  });
});
