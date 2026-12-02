import { describe, it, expect, beforeAll, afterAll, vi } from 'vitest';
import { Client } from 'pg';

const base = process.env.TEST_DATABASE_URL!;
const DB = 'webadf_rom_device_test';
const url = new URL(base); url.pathname = `/${DB}`; process.env.DATABASE_URL = url.toString();
process.env.STORAGE_DIR ??= (await import('node:fs')).mkdtempSync('/tmp/webadf-rom-dev-');
process.env.BLOB_READ_WRITE_TOKEN = '';
async function admin(stmt: string) { const c = new Client({ connectionString: base }); await c.connect(); try { await c.query(stmt); } finally { await c.end(); } }

// The staged-bytes cap lowered so a test reaches it with two half-sent containers (the real one fits two whole ones).
const realStagedMax = vi.hoisted(() => ({ v: 0 }));
vi.mock('@/lib/rom/upload-sessions', async (importOriginal) => {
  const m = await importOriginal<typeof import('@/lib/rom/upload-sessions')>();
  realStagedMax.v = m.ROM_UPLOAD_STAGED_MAX;
  return { ...m, ROM_UPLOAD_STAGED_MAX: 600_000 };
});

const { getDb, closeDb } = await import('@/db');
const { migrate } = await import('drizzle-orm/node-postgres/migrator');
const { createHash } = await import('node:crypto');
const { eq } = await import('drizzle-orm');
const { organization } = await import('@/db/schema/auth');
const { devices } = await import('@/db/schema/devices');
const { romJobs } = await import('@/db/schema/roms');
const { hashDeviceToken } = await import('@/lib/device-token');
const { diskStore } = await import('@/lib/storage');
const { registerRom, listRoms, deleteRom, setRomBus } = await import('./library');
const { makeTestRom, swap16 } = await import('./test-rom');
const { encodeWrom, decodeWrom } = await import('./wrom');
const { GET } = await import('@/app/api/device/rom/[sha256]/route');
const { GET: GET_REF } = await import('@/app/api/device/rom/by-ref/[ref]/route');
const { roms } = await import('@/db/schema/roms');
const { blobs } = await import('@/db/schema/catalog');
const { POST } = await import('@/app/api/device/rom-upload/route');

const sha = (b: Uint8Array) => createHash('sha256').update(b).digest('hex');
const get = (tok: string | null, s: string) => GET(
  new Request(`http://x/api/device/rom/${s}`, { headers: tok ? { authorization: `Bearer ${tok}` } : {} }),
  { params: Promise.resolve({ sha256: s }) });
const up = (tok: string, body: Uint8Array) => POST(new Request('http://x/api/device/rom-upload', {
  method: 'POST', headers: { authorization: `Bearer ${tok}` }, body: body as unknown as BodyInit }));

const boardState = (bus: 16 | 32) => ({ bus, adapters: ['ok'], free: 600000, running: 0, default: 0, images: [], jobAck: 0, job: null }) as never;
// with a query (?offset=&length=: a slice)
const getQ = (tok: string | null, s: string, q: string) => GET(
  new Request(`http://x/api/device/rom/${s}${q}`, { headers: tok ? { authorization: `Bearer ${tok}` } : {} }),
  { params: Promise.resolve({ sha256: s }) });
const getRefQ = (tok: string | null, ref: string, q: string) => GET_REF(
  new Request(`http://x/api/device/rom/by-ref/${ref}${q}`, { headers: tok ? { authorization: `Bearer ${tok}` } : {} }),
  { params: Promise.resolve({ ref }) });
const getRef = (tok: string | null, ref: string) => GET_REF(
  new Request(`http://x/api/device/rom/by-ref/${ref}`, { headers: tok ? { authorization: `Bearer ${tok}` } : {} }),
  { params: Promise.resolve({ ref }) });

const rom = makeTestRom({ ver: 47, rev: 111, size: 524288 });
const s = sha(rom);
/** Added by a person and confirmed 16-bit, as the ROM: row's Machine control does it. */
async function reg16(name: string, bytes: Uint8Array) {
  const { rom: row } = await registerRom('d1', null, { files: [{ name, bytes }], sourceName: name });
  const r = await setRomBus('d1', row.id, 16, { notify: false });
  if (!r.ok) throw new Error(r.reason);
  return r.rom;
}

beforeAll(async () => {
  await admin(`drop database if exists ${DB} with (force)`);
  await admin(`create database ${DB}`);
  await migrate(getDb(), { migrationsFolder: 'drizzle' });
  const db = getDb();
  await db.insert(organization).values(['d1', 'd2'].map((id) => ({ id, name: id, slug: id, createdAt: new Date() })));
  await db.insert(devices).values([
    { id: 'b1', orgId: 'd1', name: 'Board One', tokenHash: hashDeviceToken('t-b1'), kind: 'rom' },
    { id: 'b2', orgId: 'd2', name: 'Other', tokenHash: hashDeviceToken('t-b2'), kind: 'rom' },
    { id: 'f1', orgId: 'd1', name: 'Floppy', tokenHash: hashDeviceToken('t-f1') },
    // By-ref: boards that reported a bus (never seen online, so a library change sends them no menu job).
    { id: 'r16', orgId: 'd1', name: 'Sixteen', tokenHash: hashDeviceToken('t-r16'), kind: 'rom', romState: boardState(16) },
    { id: 'r32', orgId: 'd1', name: 'ThirtyTwo', tokenHash: hashDeviceToken('t-r32'), kind: 'rom', romState: boardState(32) },
    { id: 'o16', orgId: 'd2', name: 'Other16', tokenHash: hashDeviceToken('t-o16'), kind: 'rom', romState: boardState(16) },
    { id: 'f16', orgId: 'd1', name: 'Floppy16', tokenHash: hashDeviceToken('t-f16'), romState: boardState(16) },
  ]);
  await reg16('k.rom', rom);
});
afterAll(async () => { await closeDb(); await admin(`drop database if exists ${DB} with (force)`); });

describe('GET /api/device/rom/[sha256]', () => {
  it('serves header + payload to the owning ROM board', async () => {
    const r = await get('t-r16', s);
    expect(r.status).toBe(200);
    expect(r.headers.get('content-type')).toBe('application/octet-stream');
    expect(r.headers.get('cache-control')).toBe('no-store');
    const body = new Uint8Array(await r.arrayBuffer());
    expect(r.headers.get('content-length')).toBe(String(body.length));
    expect(body.length).toBe(16 + rom.length);
    expect(decodeWrom(body).payload).toEqual(rom);
  });
  it('serves it in slices (?offset=&length=, the board taking it in pieces): together the whole body', async () => {
    const whole = new Uint8Array(await (await get('t-r16', s)).arrayBuffer());
    const got = new Uint8Array(whole.length);
    for (let o = 0; o < whole.length; o += 32768) {
      const r = await getQ('t-r16', s, `?offset=${o}&length=32768`);
      expect(r.status).toBe(200);
      const b = new Uint8Array(await r.arrayBuffer());
      expect(r.headers.get('content-length')).toBe(String(b.length));
      expect(b.length).toBe(Math.min(32768, whole.length - o));
      got.set(b, o);
    }
    expect(got).toEqual(whole);
    expect((await getQ('t-r16', s, `?offset=${whole.length}&length=10`)).status).toBe(400);   // past the end
    expect((await getQ('t-r16', s, '?offset=0')).status).toBe(400);                         // one without the other
    expect((await getQ('t-r16', s, '?offset=0&length=0')).status).toBe(400);
    expect((await getQ('t-b2', s, '?offset=0&length=10')).status).toBe(404);                  // not its org's: as whole
  });
  it('401 without a token, 400 on a bad digest', async () => {
    expect((await get(null, s)).status).toBe(401);
    expect((await get('t-b1', 'zz')).status).toBe(400);
  });
  it("404 for another org's board", async () => { expect((await get('t-b2', s)).status).toBe(404); });
  it('404 for a floppy board', async () => { expect((await get('t-f1', s)).status).toBe(404); });
  it('404 for an unknown sha', async () => { expect((await get('t-b1', 'a'.repeat(64))).status).toBe(404); });
  it('404 once the ROM is deleted', async () => {
    const r2 = makeTestRom({ ver: 40, rev: 68, size: 262144 });
    const s2 = sha(r2);
    const row = await reg16('x.rom', r2);
    expect((await get('t-r16', s2)).status).toBe(200);
    await deleteRom('d1', row.id);
    expect((await get('t-r16', s2)).status).toBe(404);
  });
  it('404 for a ROM whose machine is not set, for a board of the other bus, and for a board with no report', async () => {
    const r8 = makeTestRom({ ver: 45, rev: 1, size: 524288 });
    const { rom: row } = await registerRom('d1', null, { files: [{ name: 'own.rom', bytes: r8 }], sourceName: 'own.rom' });
    expect(row.busConfirmed).toBe(false);
    expect((await get('t-r16', sha(r8))).status).toBe(404);
    await setRomBus('d1', row.id, 16, { notify: false });
    expect((await get('t-r16', sha(r8))).status).toBe(200);
    expect((await get('t-r32', sha(r8))).status).toBe(404);
    expect((await get('t-b1', sha(r8))).status).toBe(404);
    await deleteRom('d1', row.id, { notify: false });
  });
});

describe('POST /api/device/rom-upload', () => {
  const r3 = makeTestRom({ ver: 39, rev: 106, size: 524288 });
  const s3 = sha(r3);
  it('registers the ROM from the board and is idempotent', async () => {
    const a = await up('t-b1', encodeWrom(r3));
    expect(a.status).toBe(200);
    const aj = await a.json();
    expect(aj.existed).toBe(false);
    const b = await (await up('t-b1', encodeWrom(r3))).json();
    expect(b).toEqual({ romId: aj.romId, existed: true });
    const rows = (await listRoms('d1')).filter((x) => x.sha256 === s3);
    expect(rows.length).toBe(1);
    expect(rows[0].id).toBe(aj.romId);
    expect((await diskStore.stat(s3))?.sizeBytes).toBe(r3.length);
  });
  it('normalises the copy-back: a byte-swapped image is stored as the canonical one', async () => {
    const r5 = makeTestRom({ ver: 40, rev: 70, size: 262144 });
    const res = await up('t-b1', encodeWrom(swap16(r5)));
    expect(res.status).toBe(200);
    const { romId } = await res.json();
    const row = (await listRoms('d1')).find((x) => x.id === romId)!;
    expect(row.sha256).toBe(sha(r5));
    expect(await diskStore.stat(sha(swap16(r5)))).toBeNull();
  });
  it('a copy back is never confirmed: the board\'s bus is only the suggestion (a board\'s images are no proof)', async () => {
    const r32 = makeTestRom({ ver: 46, rev: 143, size: 524288 });
    const a = await (await up('t-r32', encodeWrom(r32))).json();
    expect((await listRoms('d1')).find((x) => x.id === a.romId)).toMatchObject({ bus: 32, busConfirmed: false });
    const r16 = makeTestRom({ ver: 46, rev: 144, size: 524288 });
    const b = await (await up('t-r16', encodeWrom(r16))).json();
    expect((await listRoms('d1')).find((x) => x.id === b.romId)).toMatchObject({ bus: 16, busConfirmed: false });
    // Board One never reported: the default suggestion.
    const r0 = makeTestRom({ ver: 46, rev: 145, size: 524288 });
    const c = await (await up('t-b1', encodeWrom(r0))).json();
    expect((await listRoms('d1')).find((x) => x.id === c.romId)).toMatchObject({ bus: 16, busConfirmed: false });
  });
  it('a copy back of a ROM the library holds changes neither its bus nor its confirmation', async () => {
    const r9 = makeTestRom({ ver: 46, rev: 146, size: 524288 });
    const { rom: before } = await registerRom('d1', null, { files: [{ name: 'kick.a500.rom', bytes: r9 }], sourceName: 'kick.a500.rom' });
    expect(before).toMatchObject({ bus: 16, busConfirmed: false });
    expect(await (await up('t-r32', encodeWrom(r9))).json()).toEqual({ romId: before.id, existed: true });
    expect((await listRoms('d1')).find((x) => x.id === before.id)).toMatchObject({ bus: 16, busConfirmed: false });
    await setRomBus('d1', before.id, 32, { notify: false });
    await up('t-r16', encodeWrom(r9));
    expect((await listRoms('d1')).find((x) => x.id === before.id)).toMatchObject({ bus: 32, busConfirmed: true });
  });
  it('records the source as the board name', async () => {
    const { roms } = await import('@/db/schema/roms');
    const [r] = await getDb().select().from(roms).where(eq(roms.sha256, s3));
    expect(r.sourceName).toBe('From Board One');
  });
  it('refuses a bad container, a floppy board, a wrong size', async () => {
    const c = encodeWrom(makeTestRom({ ver: 38, rev: 1, size: 262144 })); c[50] ^= 1;
    expect((await up('t-b1', c)).status).toBe(400);
    expect((await up('t-f1', encodeWrom(r3))).status).toBe(404);
    expect((await up('t-b1', encodeWrom(new Uint8Array(1000)))).status).toBe(400);
    expect((await up('t-b1', new Uint8Array(700 * 1024))).status).toBe(413);
  });
  it('caps a body with no content-length (stream) and rejects a malformed length', async () => {
    const chunk = new Uint8Array(100 * 1024);
    let sent = 0;
    const stream = new ReadableStream<Uint8Array>({
      pull(c) { if (sent >= 20) c.close(); else { sent++; c.enqueue(chunk); } },
    });
    const req = new Request('http://x/api/device/rom-upload', {
      method: 'POST', headers: { authorization: 'Bearer t-b1' }, body: stream, duplex: 'half',
    } as RequestInit);
    expect(req.headers.get('content-length')).toBeNull();
    expect((await POST(req)).status).toBe(413);
    expect(sent).toBeLessThan(20);
    const bad = await POST(new Request('http://x/api/device/rom-upload', {
      method: 'POST', headers: { authorization: 'Bearer t-b1', 'content-length': 'abc' }, body: encodeWrom(r3) as unknown as BodyInit,
    }));
    expect(bad.status).toBe(400);
  });
  it('a wrong-size payload leaves no blob behind', async () => {
    const odd = new Uint8Array(1000).fill(7);
    expect((await up('t-b1', encodeWrom(odd))).status).toBe(400);
    expect(await diskStore.stat(sha(odd))).toBeNull();
  });
  it('puts romId into a sent fetch job result, merging', async () => {
    const r4 = makeTestRom({ ver: 37, rev: 175, size: 524288 });
    await getDb().insert(romJobs).values([
      { id: 'j-old', orgId: 'd1', deviceId: 'b1', seq: 1, kind: 'fetch', args: {}, state: 'done' },
      { id: 'j1', orgId: 'd1', deviceId: 'b1', seq: 2, kind: 'fetch', args: { index: 1 }, state: 'sent', result: { keep: 1 } },
    ]);
    const res = await (await up('t-b1', encodeWrom(r4))).json();
    const [j] = await getDb().select().from(romJobs).where(eq(romJobs.id, 'j1'));
    expect(j.result).toEqual({ keep: 1, romId: res.romId });
    expect(j.state).toBe('sent');
    const [o] = await getDb().select().from(romJobs).where(eq(romJobs.id, 'j-old'));
    expect(o.result).toBeNull();
  });
});

describe('POST /api/device/rom-upload in parts (?offset=&total=&sha256=)', () => {
  const part = (tok: string, w: Uint8Array, off: number, len: number, shaHex = sha(w), total = w.length) =>
    POST(new Request(`http://x/api/device/rom-upload?offset=${off}&total=${total}&sha256=${shaHex}`, {
      method: 'POST', headers: { authorization: `Bearer ${tok}` }, body: w.slice(off, off + len) as unknown as BodyInit }));
  const sendAll = async (tok: string, w: Uint8Array, size = 32768) => {
    let last: Response | undefined;
    for (let o = 0; o < w.length; o += size) last = await part(tok, w, o, Math.min(size, w.length - o));
    return last!;
  };
  it('stages the parts and commits at the last one: the same ROM as a whole upload, its fetch job told', async () => {
    const r = makeTestRom({ ver: 40, rev: 63, size: 524288 });
    const w = encodeWrom(r);
    await getDb().insert(romJobs).values({ id: 'jp', orgId: 'd1', deviceId: 'b1', seq: 30, kind: 'fetch', args: {}, state: 'sent' });
    for (let o = 0; o + 32768 < w.length; o += 32768) {
      const res = await part('t-b1', w, o, 32768);
      expect(res.status).toBe(200);
      expect(await res.json()).toEqual({ ok: true, offset: o, length: 32768 });
    }
    const lastOff = Math.floor((w.length - 1) / 32768) * 32768;
    const fin = await part('t-b1', w, lastOff, w.length - lastOff);
    expect(fin.status).toBe(200);
    const fj = await fin.json();
    expect(fj.existed).toBe(false);
    expect((await listRoms('d1')).find((x) => x.id === fj.romId)?.sha256).toBe(sha(r));
    const [j] = await getDb().select().from(romJobs).where(eq(romJobs.id, 'jp'));
    expect(j.result).toEqual({ romId: fj.romId });
    // the last part again (its answer lost): the same answer, nothing registered twice; a middle part again: committed
    expect(await (await part('t-b1', w, lastOff, w.length - lastOff)).json()).toEqual(fj);
    expect(await (await part('t-b1', w, 32768, 32768)).json()).toEqual({ ok: true, committed: true });
    const { romUploadParts } = await import('@/db/schema/roms');
    expect((await getDb().select().from(romUploadParts)).length).toBe(0);   // the parts go at the commit
    // the same ROM copied back again later (offset 0 starts it over): existed
    expect(await (await sendAll('t-b1', w)).json()).toEqual({ romId: fj.romId, existed: true });
  });
  it('a part sent twice (a retry) is taken once; parts out of order are fine', async () => {
    const w = encodeWrom(makeTestRom({ ver: 40, rev: 64, size: 262144 }));   // 9 parts of 32 KB, the last 16 bytes
    const offs = [32768, 0, 0, 98304, 65536, 131072, 163840, 196608, 229376, 196608];
    for (const o of offs) expect((await part('t-b1', w, o, 32768)).status).toBe(200);
    const res = await part('t-b1', w, 262144, 16);
    expect(res.status).toBe(200);
    expect((await res.json()).existed).toBe(false);
  });
  it('the last part with one missing: 409 with how much is whole; sent, then the last again commits', async () => {
    const w = encodeWrom(makeTestRom({ ver: 40, rev: 65, size: 262144 }));
    for (let o = 0; o < 262144; o += 32768) if (o !== 65536) await part('t-b1', w, o, 32768);
    const miss = await part('t-b1', w, 262144, 16);
    expect(miss.status).toBe(409);
    expect(await miss.json()).toEqual({ error: 'parts_missing', have: 65536 });
    await part('t-b1', w, 65536, 32768);
    expect((await part('t-b1', w, 262144, 16)).status).toBe(200);
  });
  it('refuses a sha that does not match (and drops the parts), bad numbers, a part too big, a floppy board', async () => {
    const w = encodeWrom(makeTestRom({ ver: 40, rev: 66, size: 262144 }));
    const wrong = 'f'.repeat(64);
    for (let o = 0; o < 262144; o += 65536) await part('t-b1', w, o, 65536, wrong);
    const res = await part('t-b1', w, 262144, 16, wrong);
    expect(res.status).toBe(400);
    expect((await res.json()).error).toBe('sha_mismatch');
    const { romUploadSessions } = await import('@/db/schema/roms');
    expect((await getDb().select().from(romUploadSessions).where(eq(romUploadSessions.sha256, wrong))).length).toBe(0);
    expect((await part('t-b1', w, 0, 65536, 'xyz')).status).toBe(400);
    expect((await POST(new Request(`http://x/api/device/rom-upload?offset=${w.length - 10}&total=${w.length}&sha256=${sha(w)}`, {
      method: 'POST', headers: { authorization: 'Bearer t-b1' }, body: new Uint8Array(20) as unknown as BodyInit }))).status).toBe(400);   // past total
    expect((await part('t-b1', w, 0, 65536, sha(w), 700 * 1024)).status).toBe(400);      // total over a ROM's
    const big = encodeWrom(makeTestRom({ ver: 40, rev: 67, size: 524288 }));
    expect((await part('t-b1', big, 0, 70000)).status).toBe(413);                          // over 64 KB
    expect((await part('t-f1', w, 0, 65536)).status).toBe(404);
    expect((await part('t-b2', w, 0, 65536)).status).toBe(200);   // another org's board: its own session
  });
});

describe('POST /api/device/rom-upload in parts: bounded per board', () => {
  const part = (tok: string, w: Uint8Array, off: number, len: number, shaHex = sha(w), total = w.length) =>
    POST(new Request(`http://x/api/device/rom-upload?offset=${off}&total=${total}&sha256=${shaHex}`, {
      method: 'POST', headers: { authorization: `Bearer ${tok}` }, body: w.slice(off, off + len) as unknown as BodyInit }));
  const U = () => import('./upload-sessions');
  const S = async () => (await import('@/db/schema/roms')).romUploadSessions;
  const P = async () => (await import('@/db/schema/roms')).romUploadParts;
  beforeAll(async () => {
    await getDb().insert(devices).values([
      { id: 'bu', orgId: 'd1', name: 'Bounded', tokenHash: hashDeviceToken('t-bu'), kind: 'rom' },
      { id: 'bx', orgId: 'd1', name: 'Staged', tokenHash: hashDeviceToken('t-bx'), kind: 'combo' },
    ]);
  });
  it('two whole containers fit the real staged cap; a total over one container is refused', async () => {
    const { ROM_UPLOAD_OPEN_MAX, ROM_UPLOAD_TOTAL_MAX } = await U();
    expect(ROM_UPLOAD_OPEN_MAX * ROM_UPLOAD_TOTAL_MAX).toBeLessThanOrEqual(realStagedMax.v);
    const w = encodeWrom(makeTestRom({ ver: 40, rev: 70, size: 524288 }));
    expect(w.length).toBe(ROM_UPLOAD_TOTAL_MAX);
    expect((await part('t-bu', w, 0, 100, sha(w), ROM_UPLOAD_TOTAL_MAX + 1)).status).toBe(400);
    expect((await getDb().select().from(await S()).where(eq((await S()).deviceId, 'bu'))).length).toBe(0);
  });
  it('a third session opened drops the oldest open one and its parts; the others carry on', async () => {
    const [wa, wb, wc] = [71, 72, 73].map((rev) => encodeWrom(makeTestRom({ ver: 40, rev, size: 262144 })));
    for (const w of [wa, wb, wc]) expect((await part('t-bu', w, 0, 32768)).status).toBe(200);
    const sessions = await getDb().select().from(await S()).where(eq((await S()).deviceId, 'bu'));
    expect(sessions.map((x) => x.sha256).sort()).toEqual([sha(wb), sha(wc)].sort());
    const parts = await getDb().select().from(await P()).where(eq((await P()).deviceId, 'bu'));
    expect(parts.map((x) => x.sha256).sort()).toEqual([sha(wb), sha(wc)].sort());
    let last: Response | undefined;
    for (let o = 32768; o < wb.length; o += 32768) last = await part('t-bu', wb, o, Math.min(32768, wb.length - o));
    expect(last!.status).toBe(200);
    expect((await last!.json()).existed).toBe(false);
  });
  it('staged bytes past the cap: 413; a part replacing one already staged is still taken', async () => {
    const [wa, wb] = [74, 75].map((rev) => encodeWrom(makeTestRom({ ver: 40, rev, size: 524288 })));
    for (let o = 0; o < 9 * 32768; o += 32768) {
      expect((await part('t-bx', wa, o, 32768)).status).toBe(200);
      expect((await part('t-bx', wb, o, 32768)).status).toBe(200);
    }
    const over = await part('t-bx', wa, 9 * 32768, 32768);   // 589,824 staged + 32,768 > 600,000
    expect(over.status).toBe(413);
    expect(await over.json()).toEqual({ error: 'staged_too_large' });
    expect((await part('t-bx', wa, 32768, 32768)).status).toBe(200);
  });
  it('the last part failing on our side (503 blob_unavailable) keeps the parts: its retry commits', async () => {
    const w = encodeWrom(makeTestRom({ ver: 40, rev: 76, size: 262144 }));
    for (let o = 0; o < 262144; o += 32768) expect((await part('t-bu', w, o, 32768)).status).toBe(200);
    const put = vi.spyOn(diskStore, 'put').mockRejectedValueOnce(new Error('blob store down'));
    const down = await part('t-bu', w, 262144, 16);
    expect(down.status).toBe(503);
    expect(await down.json()).toEqual({ error: 'blob_unavailable' });
    put.mockRestore();
    const kept = await getDb().select().from(await P()).where(eq((await P()).sha256, sha(w)));
    expect(kept.length).toBe(9);
    const again = await part('t-bu', w, 262144, 16);
    expect(again.status).toBe(200);
    expect((await again.json()).existed).toBe(false);
    expect((await getDb().select().from(await P()).where(eq((await P()).sha256, sha(w)))).length).toBe(0);
  });
  it('the same container started over with other part sizes: the new tiling replaces the old, and commits', async () => {
    const w = encodeWrom(makeTestRom({ ver: 40, rev: 77, size: 262144 }));
    for (let o = 0; o < 196608; o += 65536) expect((await part('t-bu', w, o, 65536)).status).toBe(200);   // 64 KB parts, abandoned
    let last: Response | undefined;
    for (let o = 0; o < w.length; o += 32768) last = await part('t-bu', w, o, Math.min(32768, w.length - o));
    expect(last!.status).toBe(200);
    expect((await last!.json()).existed).toBe(false);
    // and back the other way (32 KB staged, then 64 KB parts), the same sha copied back again
    const v = encodeWrom(makeTestRom({ ver: 40, rev: 78, size: 262144 }));
    for (let o = 0; o < 131072; o += 32768) await part('t-bu', v, o, 32768);
    for (let o = 0; o < v.length; o += 65536) last = await part('t-bu', v, o, Math.min(65536, v.length - o));
    expect(last!.status).toBe(200);
    expect((await last!.json()).existed).toBe(false);
  });
  it('the sweep drops sessions past their 24 h and their parts', async () => {
    const { expireRomUploads } = await U();
    const before = await getDb().select().from(await P()).where(eq((await P()).deviceId, 'bx'));
    expect(before.length).toBeGreaterThan(0);
    expect(await expireRomUploads(getDb(), new Date())).toEqual({ sessions: 0, parts: 0 });
    const r = await expireRomUploads(getDb(), new Date(Date.now() + 25 * 3600 * 1000));
    expect(r.sessions).toBeGreaterThanOrEqual(3);
    expect(r.parts).toBeGreaterThanOrEqual(before.length);
    expect((await getDb().select().from(await P())).length).toBe(0);
    expect((await getDb().select().from(await S())).filter((x) => x.romId === null).length).toBe(0);
  });
});

describe('GET /api/device/rom/by-ref/<crc>-<size> (boot menu fetch)', () => {
  const crcOf = async (sha256: string) => (await getDb().select().from(roms).where(eq(roms.sha256, sha256)))[0];
  it('serves the same WROM body as the sha route, with X-Rom-Sha256, to a 16-bit board of the org', async () => {
    const row = await crcOf(s);
    expect(row.bus).toBe(16);
    const ref = `${row.crc32}-${row.size}`;
    const r = await getRef('t-r16', ref);
    expect(r.status).toBe(200);
    expect(r.headers.get('x-rom-sha256')).toBe(s);
    expect(r.headers.get('content-type')).toBe('application/octet-stream');
    expect(r.headers.get('cache-control')).toBe('no-store');
    const body = new Uint8Array(await r.arrayBuffer());
    expect(r.headers.get('content-length')).toBe(String(body.length));
    expect(body).toEqual(new Uint8Array(await (await get('t-r16', s)).arrayBuffer()));
    expect(decodeWrom(body).payload).toEqual(rom);
  });
  it('serves slices too, each with X-Rom-Sha256', async () => {
    const row = await crcOf(s);
    const ref = `${row.crc32}-${row.size}`;
    const whole = new Uint8Array(await (await get('t-r16', s)).arrayBuffer());
    const r = await getRefQ('t-r16', ref, '?offset=32768&length=65536');
    expect(r.status).toBe(200);
    expect(r.headers.get('x-rom-sha256')).toBe(s);
    expect(new Uint8Array(await r.arrayBuffer())).toEqual(whole.slice(32768, 32768 + 65536));
    expect((await getRefQ('t-r16', ref, '?offset=0&length=65537')).status).toBe(400);   // over WROM_SLICE_MAX
  });
  it('401 without a token, 400 on a malformed ref (upper case, bad size, no dash)', async () => {
    const row = await crcOf(s);
    expect((await getRef(null, `${row.crc32}-${row.size}`)).status).toBe(401);
    for (const bad of [`${row.crc32.toUpperCase()}-524288`, `${row.crc32}-1000`, row.crc32, `${row.crc32}-524288x`, '1234567-524288']) {
      expect((await getRef('t-r16', bad)).status).toBe(400);
    }
  });
  it("404: another org's board, a floppy board, a board with no report, a 32-bit board, a wrong size, an unknown crc", async () => {
    const row = await crcOf(s);
    const ref = `${row.crc32}-${row.size}`;
    expect((await getRef('t-o16', ref)).status).toBe(404);
    expect((await getRef('t-f16', ref)).status).toBe(404);
    expect((await getRef('t-b1', ref)).status).toBe(404);
    expect((await getRef('t-r32', ref)).status).toBe(404);
    expect((await getRef('t-r16', `${row.crc32}-262144`)).status).toBe(404);
    expect((await getRef('t-r16', '00000000-524288')).status).toBe(404);
  });
  it('404 for a library ROM of the other bus, even on a board of that bus (16-bit boards only)', async () => {
    await getDb().insert(blobs).values({ sha256: 'e'.repeat(64), sizeBytes: 524288, gzipSizeBytes: 1, storageKey: 'e' }).onConflictDoNothing();
    await getDb().insert(roms).values({
      id: 'rom-32', orgId: 'd1', sha256: 'e'.repeat(64), name: 'A1200', kind: 'kickstart', ver: 40, rev: 68, size: 524288, bus: 32, busConfirmed: true, crc32: 'eeeeeeee',
    });
    expect((await getRef('t-r16', 'eeeeeeee-524288')).status).toBe(404);
    expect((await getRef('t-r32', 'eeeeeeee-524288')).status).toBe(404);
  });
  it('the oldest of two ROMs sharing a crc + size wins', async () => {
    const row = await crcOf(s);
    const r7 = makeTestRom({ ver: 42, rev: 7, size: 524288 });
    await reg16('z.rom', r7);
    const s7 = sha(r7);
    // Pretend a collision: the second row takes the first one's crc, created later, then earlier.
    await getDb().update(roms).set({ crc32: row.crc32, createdAt: new Date(row.createdAt.getTime() + 60_000) }).where(eq(roms.sha256, s7));
    const ref = `${row.crc32}-${row.size}`;
    expect((await getRef('t-r16', ref)).headers.get('x-rom-sha256')).toBe(s);
    await getDb().update(roms).set({ createdAt: new Date(row.createdAt.getTime() - 60_000) }).where(eq(roms.sha256, s7));
    const r = await getRef('t-r16', ref);
    expect(r.headers.get('x-rom-sha256')).toBe(s7);
    expect(decodeWrom(new Uint8Array(await r.arrayBuffer())).payload).toEqual(r7);
    await getDb().delete(roms).where(eq(roms.sha256, s7));
  });
  it('404 once the ROM is deleted', async () => {
    const r6 = makeTestRom({ ver: 41, rev: 1, size: 262144 });
    const row = await reg16('y.rom', r6);
    const ref = `${row.crc32}-262144`;
    expect((await getRef('t-r16', ref)).status).toBe(200);
    await deleteRom('d1', row.id);
    expect((await getRef('t-r16', ref)).status).toBe(404);
  });
  it('404 for a ROM whose machine is not set, even when its guess is the board\'s bus', async () => {
    const r10 = makeTestRom({ ver: 41, rev: 2, size: 262144 });
    const { rom: row } = await registerRom('d1', null, { files: [{ name: 'w.rom', bytes: r10 }], sourceName: 'w.rom' });
    expect(row).toMatchObject({ bus: 16, busConfirmed: false });
    const ref = `${row.crc32}-262144`;
    const refused = await getRef('t-r16', ref);
    expect(refused.status).toBe(404);
    // Said so (the board logs the body), only to the org's own board; another org's board learns nothing.
    expect(await refused.json()).toEqual({ error: 'bus_unconfirmed' });
    expect(await (await getRef('t-o16', ref)).json()).toEqual({ error: 'not_found' });
    await setRomBus('d1', row.id, 16, { notify: false });
    expect((await getRef('t-r16', ref)).status).toBe(200);
    await deleteRom('d1', row.id, { notify: false });
  });
});
