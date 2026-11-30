import { describe, it, expect, beforeAll, afterAll, vi } from 'vitest';
import { Client } from 'pg';
import { createHash } from 'node:crypto';
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { crc32 } from 'node:zlib';
import { eq, inArray } from 'drizzle-orm';

// A database of its own (the shared one is the live one): the queue writes devices and transfers rows.
const base = process.env.TEST_DATABASE_URL!;
const DB = 'webadf_transfers_test';
const url = new URL(base);
url.pathname = `/${DB}`;
process.env.DATABASE_URL = url.toString();
const storageDir = mkdtempSync(join(tmpdir(), 'webadf-transfers-'));
process.env.STORAGE_DIR = storageDir;
process.env.BLOB_READ_WRITE_TOKEN = '';

async function admin(stmt: string) {
  const c = new Client({ connectionString: base });
  await c.connect();
  try { await c.query(stmt); } finally { await c.end(); }
}

const { getDb, closeDb } = await import('@/db');
const { migrate } = await import('drizzle-orm/node-postgres/migrator');
const { devices } = await import('@/db/schema/devices');
const { transfers } = await import('@/db/schema/transfers');
const { diskStore } = await import('@/lib/storage');
const T = await import('./transfers');
const { SEND_QUEUE_MAX_FILES, SEND_QUEUE_MAX_BYTES } = await import('./send-limits');

const sha = (b: Uint8Array) => createHash('sha256').update(b).digest('hex');
async function blob(b: Uint8Array) { const s = sha(b); if (!(await diskStore.stat(s))) await diskStore.put(s, b); return s; }
let n = 0;
async function device(orgId = 'org-a') {
  const id = `dev-${++n}`;
  await getDb().insert(devices).values({ id, orgId, name: id, tokenHash: `hash-${id}` });
  return id;
}
/** Waiting rows put straight into a board's queue (a thousand through the API would take minutes), `size` bytes each. */
async function fill(deviceId: string, count: number, size = 1, orgId = 'org-a') {
  const rows = Array.from({ length: count }, (_, i) => ({ id: crypto.randomUUID(), orgId, deviceId, createdByUserId: 'u1', path: `fill${i}`,
    sizeBytes: size, crc32: 0, protection: 0, comment: '', blobSha256: 'f'.repeat(64), expiresAt: new Date(Date.now() + 3600_000) }));
  for (let k = 0; k < rows.length; k += 500) await getDb().insert(transfers).values(rows.slice(k, k + 500));
}
const version = async (id: string) => (await getDb().select({ v: devices.sendVersion }).from(devices).where(eq(devices.id, id)))[0].v;
const row = async (id: string) => (await getDb().select().from(transfers).where(eq(transfers.id, id)))[0];
const q = (deviceId: string, sha256: string, extra: Partial<Parameters<typeof T.queueTransferFromBlob>[1]> = {}) =>
  T.queueTransferFromBlob(getDb(), { orgId: 'org-a', deviceId, userId: 'u1', path: 'File.bin', sha256, ...extra });

describe('transfers', () => {
  beforeAll(async () => {
    await admin(`drop database if exists ${DB} with (force)`);
    await admin(`create database ${DB}`);
    await migrate(getDb(), { migrationsFolder: 'drizzle' });
  });
  afterAll(async () => {
    await closeDb();
    await admin(`drop database if exists ${DB} with (force)`);
    rmSync(storageDir, { recursive: true, force: true });
  });

  it('queues a blob with its size and CRC-32 and bumps the board cursor', async () => {
    const d = await device(); const b = new TextEncoder().encode('hello');
    const r = await q(d, await blob(b), { path: '../x/Café.txt' });
    expect(r.ok).toBe(true);
    const t = await row((r as { id: string }).id);
    expect(t).toMatchObject({ sizeBytes: 5, crc32: crc32(b) >>> 0, path: 'x/Café.txt', status: 'queued' });
    expect(await version(d)).toBe(1);
  });

  it('refuses another org, an unknown blob, an oversized blob and a bad name', async () => {
    const d = await device();
    expect(await T.queueTransferFromBlob(getDb(), { orgId: 'org-b', deviceId: d, userId: 'u', path: 'x', sha256: await blob(new Uint8Array([1])) }))
      .toEqual({ ok: false, reason: 'no_device' });
    expect(await q(d, 'f'.repeat(64))).toEqual({ ok: false, reason: 'no_blob' });
    expect(await q(d, await blob(new Uint8Array(T.SEND_FILE_MAX + 1)))).toEqual({ ok: false, reason: 'too_large' });
    expect(await q(d, await blob(new Uint8Array([2])), { path: '../..' })).toEqual({ ok: false, reason: 'bad_name' });
  });

  it('keeps a board to SEND_QUEUE_MAX_FILES files and SEND_QUEUE_MAX_BYTES', async () => {
    const d = await device();
    await fill(d, SEND_QUEUE_MAX_FILES - 1);
    expect((await q(d, await blob(new Uint8Array([10, 1])))).ok).toBe(true);
    expect(await q(d, await blob(new Uint8Array([11])))).toEqual({ ok: false, reason: 'queue_full' });
    const d2 = await device();
    await fill(d2, 1, SEND_QUEUE_MAX_BYTES - T.SEND_FILE_MAX);
    expect((await q(d2, await blob(new Uint8Array(T.SEND_FILE_MAX).fill(1)))).ok).toBe(true);
    expect(await q(d2, await blob(new Uint8Array(T.SEND_FILE_MAX).fill(9)))).toEqual({ ok: false, reason: 'queue_full' });
  });

  it('does not count rows past their expiry against the limits, before the cron marks them (final review I1)', async () => {
    const d = await device(); const t0 = new Date('2026-10-16T10:00:00Z');
    for (let i = 0; i < 32; i++) expect((await q(d, await blob(new Uint8Array([12, i])), { now: t0 })).ok).toBe(true);
    const later = new Date(t0.getTime() + T.SEND_EXPIRE_MS + 1000);
    expect(await T.queueLoad(getDb(), d, later)).toEqual({ files: 0, bytes: 0 });
    expect((await q(d, await blob(new Uint8Array([13])), { now: later })).ok).toBe(true);
  });

  it('puts the oldest queued or sending row first and leaves expired rows out', async () => {
    const d = await device(); const t0 = new Date('2026-10-16T10:00:00Z');
    const a = await q(d, await blob(new Uint8Array([20])), { path: 'A', now: t0 });
    const b = await q(d, await blob(new Uint8Array([21])), { path: 'B', now: new Date(t0.getTime() + 1000) });
    const ida = (a as { id: string }).id, idb = (b as { id: string }).id;
    let text = await T.sendQueueText(getDb(), d, new Date(t0.getTime() + 2000));
    expect(text.startsWith(`NEXT ${ida} `)).toBe(true);
    expect(text).toContain('LIST 2\n');
    await T.recordChunk(getDb(), d, ida, 0);
    text = await T.sendQueueText(getDb(), d, new Date(t0.getTime() + 2000));
    expect(text.startsWith(`NEXT ${ida} `)).toBe(true);
    text = await T.sendQueueText(getDb(), d, new Date(t0.getTime() + T.SEND_EXPIRE_MS + 1500));
    expect(text).toBe('NEXT -\nLIST 0\n');
    expect(idb).toBeTruthy();
  });

  it('records a chunk only for this board and an active row', async () => {
    const d = await device(), other = await device();
    const r = await q(d, await blob(new Uint8Array([30, 1, 2])));
    const id = (r as { id: string }).id;
    expect(await T.recordChunk(getDb(), other, id, 0)).toEqual({ ok: false, status: 404 });
    expect(await T.recordChunk(getDb(), d, id, 2)).toMatchObject({ ok: true, sizeBytes: 3 });
    expect((await row(id)).bytesSent).toBe(2);
    await T.cancelTransfer(getDb(), 'org-a', id);
    expect(await T.recordChunk(getDb(), d, id, 0)).toEqual({ ok: false, status: 409 });
  });

  it('finishes once, delivered or failed', async () => {
    const d = await device();
    const a = (await q(d, await blob(new Uint8Array([40]))) as { id: string }).id;
    const v0 = await version(d);
    expect(await T.finishTransfer(getDb(), d, a, { ok: true, savedAs: 'File_2.bin' })).toBe(true);
    expect(await row(a)).toMatchObject({ status: 'delivered', savedAs: 'File_2.bin' });
    expect(await version(d)).toBe(v0 + 1);
    expect(await T.finishTransfer(getDb(), d, a, { ok: false, code: 'crc', text: 'x' })).toBe(false);
    const b = (await q(d, await blob(new Uint8Array([41]))) as { id: string }).id;
    await T.finishTransfer(getDb(), d, b, { ok: false, code: 'space', text: 'n'.repeat(300) });
    expect(await row(b)).toMatchObject({ status: 'failed', errorCode: 'space' });
    expect((await row(b)).errorText!.length).toBe(120);
  });

  it('a file the board had in hand when it was cancelled: delivered is true and counts; a failure stays cancelled', async () => {
    const d = await device();
    const mk = async (n: number) => (await q(d, await blob(new Uint8Array([n]))) as { id: string }).id;
    const arrived = await mk(45); const lost = await mk(46); const never = await mk(47);
    for (const id of [arrived, lost, never]) await T.cancelTransfer(getDb(), 'org-a', id);
    expect(await T.finishTransfer(getDb(), d, arrived, { ok: true, savedAs: 'Arrived.bin' })).toBe(true);
    expect(await row(arrived)).toMatchObject({ status: 'delivered', savedAs: 'Arrived.bin' });
    expect(await T.finishTransfer(getDb(), d, arrived, { ok: true, savedAs: 'Arrived.bin' })).toBe(false);   // a repeat stays refused
    expect(await T.finishTransfer(getDb(), d, lost, { ok: false, code: 'crc', text: 'x' })).toBe(false);
    expect((await row(lost)).status).toBe('cancelled');
    expect((await row(never)).status).toBe('cancelled');
  });
  it('cancels only an active row', async () => {
    const d = await device();
    const a = (await q(d, await blob(new Uint8Array([50]))) as { id: string }).id;
    const v0 = await version(d);
    expect(await T.cancelTransfer(getDb(), 'org-a', a)).toBe(true);
    expect(await version(d)).toBe(v0 + 1);
    expect(await T.cancelTransfer(getDb(), 'org-a', a)).toBe(false);
  });

  it('expires waiting rows after 24 h and deletes finished rows after 7 days', async () => {
    const d = await device(); const t0 = new Date('2026-10-01T00:00:00Z');
    const a = (await q(d, await blob(new Uint8Array([60])), { now: t0 }) as { id: string }).id;
    const r1 = await T.expireTransfers(getDb(), new Date(t0.getTime() + 25 * 3600_000));
    expect(r1.expired).toBeGreaterThanOrEqual(1);
    expect((await row(a)).status).toBe('expired');
    const r2 = await T.expireTransfers(getDb(), new Date(t0.getTime() + 25 * 3600_000 + T.SEND_KEEP_FINISHED_MS + 1000));
    expect(r2.deleted).toBeGreaterThanOrEqual(1);
    expect(await row(a)).toBeUndefined();
  });

  it('expires a row stuck in sending (the board vanished mid-file), so it stops counting against the limits', async () => {
    const d = await device(); const t0 = new Date('2026-10-02T00:00:00Z');
    const a = (await q(d, await blob(new Uint8Array([70])), { now: t0 }) as { id: string }).id;
    await T.recordChunk(getDb(), d, a, 0);
    await T.expireTransfers(getDb(), new Date(t0.getTime() + 25 * 3600_000));
    expect((await row(a)).status).toBe('expired');
  });

  it('never turns a cancelled row back into sending, and refuses an offset past the end before marking', async () => {
    const d = await device();
    const a = (await q(d, await blob(new Uint8Array([71, 72, 73]))) as { id: string }).id;
    await T.cancelTransfer(getDb(), 'org-a', a);
    expect(await T.recordChunk(getDb(), d, a, 0)).toEqual({ ok: false, status: 409 });
    expect((await row(a)).status).toBe('cancelled');
    const b = (await q(d, await blob(new Uint8Array([74, 75]))) as { id: string }).id;
    expect(await T.recordChunk(getDb(), d, b, 2)).toEqual({ ok: false, status: 400 });
    expect((await row(b)).status).toBe('queued');
  });

  it('writes the receiver state only on a change or after 30 s', async () => {
    const d = await device(); const t0 = new Date('2026-10-16T12:00:00Z');
    const at = async () => (await getDb().select({ rx: devices.sendRx, at: devices.sendRxAt }).from(devices).where(eq(devices.id, d)))[0];
    await T.recordSendRx(getDb(), d, 'c', t0);
    await T.recordSendRx(getDb(), d, 'c', new Date(t0.getTime() + 10_000));
    expect((await at()).at!.getTime()).toBe(t0.getTime());
    await T.recordSendRx(getDb(), d, 'r', new Date(t0.getTime() + 11_000));
    expect(await at()).toMatchObject({ rx: 'r' });
  });
  it('a served chunk proves Receive is running: it refreshes send_rx, a refused one does not', async () => {
    const d = await device(), other = await device();
    const stale = new Date(Date.now() - 5 * 60_000);
    for (const x of [d, other]) await getDb().update(devices).set({ sendRx: 'c', sendRxAt: stale }).where(eq(devices.id, x));
    const at = async (x: string) => (await getDb().select({ rx: devices.sendRx, at: devices.sendRxAt }).from(devices).where(eq(devices.id, x)))[0];
    const id = ((await q(d, await blob(new Uint8Array([40, 1, 2])))) as { id: string }).id;
    expect(await T.recordChunk(getDb(), other, id, 0)).toEqual({ ok: false, status: 404 });
    expect((await at(other)).at!.getTime()).toBe(stale.getTime());
    expect((await at(d)).at!.getTime()).toBe(stale.getTime());
    expect(await T.recordChunk(getDb(), d, id, 0)).toMatchObject({ ok: true });
    expect(Date.now() - (await at(d)).at!.getTime()).toBeLessThan(5_000);
    expect((await at(d)).rx).toBe('c');
    await T.cancelTransfer(getDb(), 'org-a', id);
    await getDb().update(devices).set({ sendRxAt: stale }).where(eq(devices.id, d));
    expect(await T.recordChunk(getDb(), d, id, 0)).toEqual({ ok: false, status: 409 });
    expect((await at(d)).at!.getTime()).toBe(stale.getTime());
  });
  it('takes the bytes it is given instead of reading the blob again', async () => {
    const d = await device(); const b = new TextEncoder().encode('given');
    const r = await T.queueTransferFromBlob(getDb(), { orgId: 'org-a', deviceId: d, userId: 'u1', path: 'G', sha256: await blob(b), bytes: b });
    expect((await row((r as { id: string }).id)).crc32).toBe(crc32(b) >>> 0);
  });

  it('queueLoad counts what waits or moves, not what finished', async () => {
    const d = await device();
    const a = await q(d, await blob(new Uint8Array(100)));
    await q(d, await blob(new Uint8Array(200)));
    await T.finishTransfer(getDb(), d, (a as { id: string }).id, { ok: true, savedAs: 'File.bin' });
    expect(await T.queueLoad(getDb(), d)).toEqual({ files: 1, bytes: 200 });
  });

  it('listTransfers is this org\'s rows for the board, newest first', async () => {
    const d = await device();
    await q(d, await blob(new Uint8Array([1])), { path: 'first' });
    await q(d, await blob(new Uint8Array([2])), { path: 'second' });
    expect((await T.listTransfers(getDb(), 'org-a', d)).map((r) => r.path)).toEqual(['second', 'first']);
    expect(await T.listTransfers(getDb(), 'org-b', d)).toEqual([]);
  });

  it('M-3: past the cap the row moving now is still shown, first, and the cap holds', async () => {
    const d = await device();
    await fill(d, 150);
    const t0 = Date.now();
    const rows = await getDb().select({ id: transfers.id }).from(transfers).where(eq(transfers.deviceId, d));
    const [oldest, lapsed] = rows;
    await getDb().update(transfers).set({ status: 'sending', createdAt: new Date(t0 - 60_000) }).where(eq(transfers.id, oldest.id));
    await getDb().update(transfers).set({ status: 'sending', createdAt: new Date(t0 - 90_000), expiresAt: new Date(t0 - 1000) }).where(eq(transfers.id, lapsed.id));
    const list = await T.listTransfers(getDb(), 'org-a', d);
    expect(list).toHaveLength(T.QUEUE_LIST_MAX);
    expect(list[0].id).toBe(oldest.id);
    expect(list.filter((r) => r.id === oldest.id)).toHaveLength(1);
    expect(list.some((r) => r.id === lapsed.id)).toBe(false);   // past its expiry it never moves again: not pinned
    expect(await T.listTransfers(getDb(), 'org-b', d)).toEqual([]);
  });

  it('I-3: LIST carries the next 32 rows, the most Transfer keeps; NEXT and the order are as before', async () => {
    const d = await device();
    const t0 = Date.now();
    await fill(d, 40);
    const all = await getDb().select({ id: transfers.id }).from(transfers).where(eq(transfers.deviceId, d));
    for (const [k, r] of all.entries()) await getDb().update(transfers).set({ createdAt: new Date(t0 - 100_000 + k) }).where(eq(transfers.id, r.id));
    const text = await T.sendQueueText(getDb(), d);
    const lines = text.trimEnd().split('\n');
    expect(T.SEND_LIST_MAX).toBe(32);
    expect(lines[0]).toContain(`NEXT ${all[0].id} `);
    expect(lines[1]).toBe('LIST 32');
    expect(lines.slice(2).map((l) => l.split(' ')[0])).toEqual(all.slice(0, 32).map((r) => r.id));
  });

  it('clearFinishedTransfers deletes this board\'s finished and lapsed rows only, and leaves the board\'s queue and cursor alone', async () => {
    const d = await device(); const other = await device();
    const mk = async (dev: string, p: string) => (await q(dev, await blob(new TextEncoder().encode(`clear-${dev}-${p}`)), { path: p }) as { id: string }).id;
    const delivered = await mk(d, 'delivered'); const failed = await mk(d, 'failed'); const cancelled = await mk(d, 'cancelled');
    const expired = await mk(d, 'expired'); const lapsedQ = await mk(d, 'lapsedQ'); const lapsedS = await mk(d, 'lapsedS');
    const waiting = await mk(d, 'waiting'); const sending = await mk(d, 'sending');
    const otherBoard = await mk(other, 'otherBoard'); const otherOrg = await mk(d, 'otherOrg');
    await T.finishTransfer(getDb(), d, delivered, { ok: true, savedAs: 'delivered' });
    await T.finishTransfer(getDb(), d, failed, { ok: false, code: 'crc', text: 'x' });
    await T.cancelTransfer(getDb(), 'org-a', cancelled);
    await T.finishTransfer(getDb(), other, otherBoard, { ok: true, savedAs: 'otherBoard' });
    await getDb().update(transfers).set({ status: 'expired', finishedAt: new Date() }).where(eq(transfers.id, expired));
    await T.recordChunk(getDb(), d, lapsedS, 0);
    await T.recordChunk(getDb(), d, sending, 0);
    await getDb().update(transfers).set({ expiresAt: new Date(Date.now() - 60_000) }).where(inArray(transfers.id, [lapsedQ, lapsedS]));
    await getDb().update(transfers).set({ orgId: 'org-b', status: 'delivered', finishedAt: new Date() }).where(eq(transfers.id, otherOrg));
    const textBefore = await T.sendQueueText(getDb(), d); const v = await version(d);

    expect(await T.clearFinishedTransfers(getDb(), 'org-b', other)).toBe(0);
    expect(await T.clearFinishedTransfers(getDb(), 'org-a', d)).toBe(6);

    const left = await getDb().select({ id: transfers.id }).from(transfers)
      .where(inArray(transfers.id, [delivered, failed, cancelled, expired, lapsedQ, lapsedS, waiting, sending, otherBoard, otherOrg]));
    expect(left.map((r) => r.id).sort()).toEqual([waiting, sending, otherBoard, otherOrg].sort());
    expect(await T.sendQueueText(getDb(), d)).toBe(textBefore);
    expect(await version(d)).toBe(v);
    expect(await T.clearFinishedTransfers(getDb(), 'org-a', d)).toBe(0);
  });

  it('sendSummaries counts per board: waiting, sending, and what finished in the last 24 h', async () => {
    const d = await device('org-s');
    const mk = async (p: string) => (await T.queueTransferFromBlob(getDb(), { orgId: 'org-s', deviceId: d, userId: 'u',
      path: p, sha256: await blob(new TextEncoder().encode(p)) }) as { id: string }).id;
    const a = await mk('a'); const b = await mk('b'); await mk('c'); const old = await mk('old');
    await T.recordChunk(getDb(), d, a, 0);
    await T.finishTransfer(getDb(), d, b, { ok: true, savedAs: 'b' });
    await T.finishTransfer(getDb(), d, old, { ok: false, code: 'crc', text: 'x' }, new Date(Date.now() - 25 * 3600_000));
    expect((await T.sendSummaries(getDb(), 'org-s'))[d]).toEqual({ waiting: 1, sending: 1, delivered: 1, failed: 0 });
  });

  it('sendSummaries counts a queued or sending row past its expiry as failed, though the cron has not marked it', async () => {
    const d = await device('org-lapse');
    const mk = async (p: string) => (await T.queueTransferFromBlob(getDb(), { orgId: 'org-lapse', deviceId: d, userId: 'u',
      path: p, sha256: await blob(new TextEncoder().encode(p)) }) as { id: string }).id;
    const q = await mk('q'); const s = await mk('s'); await mk('live');
    await T.recordChunk(getDb(), d, s, 0);
    await getDb().update(transfers).set({ expiresAt: new Date(Date.now() - 60_000) }).where(inArray(transfers.id, [q, s]));
    expect((await T.sendSummaries(getDb(), 'org-lapse'))[d]).toEqual({ waiting: 1, sending: 0, delivered: 0, failed: 2 });
  });

  // queueTransfers (Files increment 3, R3): a copy into NET:/<board> queues every file or none.
  const file = async (path: string, body: string, extra: Partial<Parameters<typeof T.queueTransfers>[1]['files'][number]> = {}) => {
    const b = new TextEncoder().encode(body);
    return { path, sha256: await blob(b), sizeBytes: b.length, protection: 0, comment: '', ...extra };
  };
  const qs = (deviceId: string, files: Parameters<typeof T.queueTransfers>[1]['files'], orgId = 'org-a') =>
    T.queueTransfers(getDb(), { orgId, deviceId, userId: 'u1', files });

  it('queueTransfers queues every file with its cleaned path, CRC, bits and comment, and bumps the cursor once', async () => {
    const d = await device();
    const r = await qs(d, [await file('../a/One.txt', 'one', { protection: 5, comment: 'c1' }), await file('Two:x.txt', 'two-two')]);
    expect(r.ok).toBe(true);
    const ids = (r as { ids: string[] }).ids;
    expect(ids).toHaveLength(2);
    const rows = await Promise.all(ids.map(row));
    expect(rows.map((x) => [x.path, x.sizeBytes, x.crc32, x.protection, x.comment, x.status, x.createdByUserId])).toEqual([
      ['a/One.txt', 3, crc32(new TextEncoder().encode('one')) >>> 0, 5, 'c1', 'queued', 'u1'],
      ['Two_x.txt', 7, crc32(new TextEncoder().encode('two-two')) >>> 0, 0, '', 'queued', 'u1'],
    ]);
    expect(await version(d)).toBe(1);
    // The board is handed them in the order given.
    expect((await T.sendQueueText(getDb(), d)).split('\n')[0]).toContain(`NEXT ${ids[0]} `);
  });

  it('queueTransfers queues nothing when one file cannot go, and says which', async () => {
    const d = await device();
    const good = await file('Good.txt', 'good');
    const none = async () => (await getDb().select().from(transfers).where(eq(transfers.deviceId, d))).length;
    expect(await qs(d, [good, await file('../..', 'x')])).toEqual({ ok: false, reason: 'bad_name', path: '../..' });
    expect(await qs(d, [good, await file('Big.bin', '', { sha256: await blob(new Uint8Array(T.SEND_FILE_MAX + 1)), sizeBytes: T.SEND_FILE_MAX + 1 })]))
      .toEqual({ ok: false, reason: 'too_large', path: 'Big.bin' });
    expect(await qs(d, [good, { path: 'Gone.txt', sha256: 'e'.repeat(64), sizeBytes: 3, protection: 0, comment: '' }]))
      .toEqual({ ok: false, reason: 'no_blob', path: 'Gone.txt' });
    expect(await qs(d, [good, await file('Empty.txt', '')])).toEqual({ ok: false, reason: 'empty', path: 'Empty.txt' });
    expect(await qs(d, [good], 'org-b')).toEqual({ ok: false, reason: 'no_device' });
    expect(await none()).toBe(0);
    expect(await version(d)).toBe(0);
  });

  it('queueTransfers holds a board to the queue limits counting what already waits, all or nothing', async () => {
    const d = await device();
    await fill(d, SEND_QUEUE_MAX_FILES - 2);
    expect(await qs(d, [await file('a', 'qa'), await file('b', 'qb'), await file('c', 'qc')])).toEqual({ ok: false, reason: 'queue_full' });
    expect(await T.queueLoad(getDb(), d)).toEqual({ files: SEND_QUEUE_MAX_FILES - 2, bytes: SEND_QUEUE_MAX_FILES - 2 });
    expect((await qs(d, [await file('a', 'qa'), await file('b', 'qb')])).ok).toBe(true);
    const d2 = await device();
    await fill(d2, 1, SEND_QUEUE_MAX_BYTES - 4 * T.SEND_FILE_MAX);
    const files = await Promise.all([1, 2, 3, 4, 5].map(async (n) => ({ path: `big${n}`, protection: 0, comment: '',
      sha256: await blob(new Uint8Array(T.SEND_FILE_MAX).fill(30 + n)), sizeBytes: T.SEND_FILE_MAX })));
    expect(await qs(d2, files)).toEqual({ ok: false, reason: 'queue_full' });
    expect((await qs(d2, files.slice(0, 4))).ok).toBe(true);
  });

  it('queueTransfers: a file that comes with its bytes is not stat-ed again; one without is, and a missing blob is no_blob', async () => {
    const d = await device();
    const present = await file('P.txt', 'present', { bytes: new TextEncoder().encode('present') });
    const spy = vi.spyOn(diskStore, 'stat');
    try {
      expect((await qs(d, [present])).ok).toBe(true);
      expect(spy).not.toHaveBeenCalled();
      const absent = { path: 'Gone.txt', sha256: 'd'.repeat(64), sizeBytes: 3, protection: 0, comment: '' };
      expect(await qs(d, [absent])).toEqual({ ok: false, reason: 'no_blob', path: 'Gone.txt' });
      expect(spy).toHaveBeenCalled();
    } finally { spy.mockRestore(); }
  });

  it('queueTransfers with no files queues nothing and leaves the cursor', async () => {
    const d = await device();
    expect(await qs(d, [])).toEqual({ ok: true, ids: [] });
    expect(await version(d)).toBe(0);
  });

  it('clearTransfer deletes one finished or lapsed row of the org, never a waiting or sending one', async () => {
    const d = await device();
    const mk = async (p: string) => (await q(d, await blob(new TextEncoder().encode(`one-clear-${d}-${p}`)), { path: p }) as { id: string }).id;
    const waitingId = await mk('w'); const sendingId = await mk('s'); const delivered = await mk('d'); const lapsed = await mk('l');
    await T.recordChunk(getDb(), d, sendingId, 0);
    await T.finishTransfer(getDb(), d, delivered, { ok: true, savedAs: 'd' });
    await getDb().update(transfers).set({ expiresAt: new Date(Date.now() - 60_000) }).where(eq(transfers.id, lapsed));
    const v = await version(d);
    expect(await T.clearTransfer(getDb(), 'org-a', waitingId)).toBe(false);
    expect(await T.clearTransfer(getDb(), 'org-a', sendingId)).toBe(false);
    expect(await T.clearTransfer(getDb(), 'org-b', delivered)).toBe(false);
    expect(await T.clearTransfer(getDb(), 'org-a', 'no-such-row')).toBe(false);
    expect(await T.clearTransfer(getDb(), 'org-a', delivered)).toBe(true);
    expect(await T.clearTransfer(getDb(), 'org-a', lapsed)).toBe(true);
    expect(await T.clearTransfer(getDb(), 'org-a', delivered)).toBe(false);
    const left = await getDb().select({ id: transfers.id }).from(transfers).where(inArray(transfers.id, [waitingId, sendingId, delivered, lapsed]));
    expect(left.map((x) => x.id).sort()).toEqual([waitingId, sendingId].sort());
    expect(await version(d)).toBe(v);
  });

  // NET: volumes phase 2 (spec 2026-10-31 §3, §4.1-4.3; plan W1-W3): copies onto a volume, and the write switch.
  const writable = (d: string, on = true) => getDb().update(devices).set({ rxProto: 4, browseOn: true, writeOn: on }).where(eq(devices.id, d));
  const flags = async (d: string) => (await getDb().select({ p: devices.rxProto, b: devices.browseOn, w: devices.writeOn }).from(devices).where(eq(devices.id, d)))[0];

  // Plan 2026-11-01-net-consistency R8 (final review): Clear finished keeps a running job's finished rows; Delete of one
  // such row, asked for by name, still deletes it.
  it('Clear finished keeps the finished rows of a running job; Delete of one of them still deletes it', async () => {
    const d = await device();
    const later = new Date(Date.now() + 3600_000);
    const row = (id: string, status: string) => ({ id, orgId: 'org-a', deviceId: d, createdByUserId: 'u1', path: id, sizeBytes: 1, crc32: 0,
      blobSha256: 'a'.repeat(64), expiresAt: later, amigaDest: `Work:${id}`, onClash: 'keep', jobId: `job-${d}`, status, finishedAt: status === 'queued' ? null : new Date() });
    await getDb().insert(transfers).values([row(`f-${d}`, 'failed'), row(`ok-${d}`, 'delivered'), row(`q-${d}`, 'queued')]);
    expect(await T.clearFinishedTransfers(getDb(), 'org-a', d)).toBe(0);
    expect(await T.clearTransfer(getDb(), 'org-a', `f-${d}`)).toBe(true);
  });

  // Plan 2026-11-01-net-consistency, item 12: rx=c with no rxv is a Transfer the board reports no protocol for (older than
  // protocol 2, or a firmware that does not say): it can neither browse nor write.
  it('a poll with rx=c and no rxv clears browse and write; a chunk\'s report (rx c, no poll) leaves them', async () => {
    const d = await device();
    await writable(d);
    await T.recordSendRx(getDb(), d, 'c', new Date());
    expect(await flags(d)).toMatchObject({ b: true, w: true });
    await T.recordSendRx(getDb(), d, 'c', new Date(), undefined, { poll: true });
    expect(await flags(d)).toMatchObject({ b: false, w: false });
  });

  it('records the write switch from a protocol 4 report, and clears browse and write when Transfer goes', async () => {
    const d = await device(); const t0 = new Date('2026-10-31T12:00:00Z');
    await T.recordSendRx(getDb(), d, 'c', t0, { proto: 4, browse: true, write: true });
    expect(await flags(d)).toEqual({ p: 4, b: true, w: true });
    await T.recordSendRx(getDb(), d, 'c', new Date(t0.getTime() + 1000), { proto: 4, browse: true, write: false });
    expect(await flags(d)).toEqual({ p: 4, b: true, w: false });
    // write=1 without browsing, or on an older protocol, is no write.
    await T.recordSendRx(getDb(), d, 'c', new Date(t0.getTime() + 2000), { proto: 4, browse: false, write: true });
    expect(await flags(d)).toEqual({ p: 4, b: false, w: false });
    await T.recordSendRx(getDb(), d, 'c', new Date(t0.getTime() + 3000), { proto: 3, browse: true, write: true });
    expect(await flags(d)).toEqual({ p: 3, b: true, w: false });
    await T.recordSendRx(getDb(), d, 'c', new Date(t0.getTime() + 4000), { proto: 4, browse: true, write: true });
    await T.recordSendRx(getDb(), d, 'u', new Date(t0.getTime() + 5000));
    expect(await flags(d)).toMatchObject({ b: false, w: false });
  });

  it('queues a copy onto a volume with its absolute path, clash mode, job and move source; the name stays its path', async () => {
    const d = await device();
    const r = await T.queueTransfers(getDb(), { orgId: 'org-a', deviceId: d, userId: 'u1', jobId: 'job1', files: [
      { ...(await file('ignored', 'vol-one')), dest: 'Work:Würfel/One.txt', onClash: 'replace', moveSource: 'STASH:/One.txt' },
      { ...(await file('ignored', 'vol-two')), dest: 'DF1:Two.txt', onClash: 'skip' },
    ] });
    const ids = (r as { ids: string[] }).ids;
    const rows = await Promise.all(ids.map(row));
    expect(rows.map((x) => [x.path, x.amigaDest, x.onClash, x.jobId, x.moveSource])).toEqual([
      ['One.txt', 'Work:Würfel/One.txt', 'replace', 'job1', 'STASH:/One.txt'],
      ['Two.txt', 'DF1:Two.txt', 'skip', 'job1', null],
    ]);
    for (const dest of ['Work', 'Work:', 'Work:a/../b', 'Work:a:b', 'Wo/rk:x', `Work:${'x'.repeat(31)}`]) {
      expect(await T.queueTransfers(getDb(), { orgId: 'org-a', deviceId: d, userId: 'u1', files: [{ ...(await file('x', `bad-${dest}`)), dest, onClash: 'keep' }] }))
        .toMatchObject({ ok: false, reason: 'bad_name' });
    }
  });

  it('offers a copy onto a volume only to a board that can write; it waits meanwhile, the queue goes on', async () => {
    const d = await device();
    const vol = ((await T.queueTransfers(getDb(), { orgId: 'org-a', deviceId: d, userId: 'u1', files: [
      { ...(await file('x', 'offered-vol')), dest: 'Work:x.txt', onClash: 'keep' }] })) as { ids: string[] }).ids[0];
    const plain = ((await q(d, await blob(new TextEncoder().encode('offered-plain')), { path: 'p.txt' })) as { id: string }).id;
    const text = await T.sendQueueText(getDb(), d);
    expect(text).toMatch(new RegExp(`^NEXT ${plain} `));
    expect(text).not.toContain(vol);
    await writable(d);
    const now = await T.sendQueueText(getDb(), d);
    expect(now.split('\n')[0]).toBe(`NEXT ${vol} 11 ${(crc32(new TextEncoder().encode('offered-vol')) >>> 0).toString(16)} 0 10:Work:x.txt 0: keep`);
    expect(now).toContain(`${vol} 11 10:Work:x.txt\n`);
  });

  // A500 bench 2026-11-01: a copy queued while the Amiga's network was down (rx 'u': no writes) was hidden from the
  // queue; Transfer then connected with writing on, the queue now offered it, but nothing moved the cursor -- the board
  // had already fetched at that version and sat in READY until an unrelated bump.
  it('moves the cursor when the board starts or stops being able to write while a copy onto a volume waits', async () => {
    const d = await device(); const t0 = new Date('2026-11-01T20:00:00Z');
    await T.recordSendRx(getDb(), d, 'u', t0);
    await T.queueTransfers(getDb(), { orgId: 'org-a', deviceId: d, userId: 'u1', files: [
      { ...(await file('x', 'cursor-vol')), dest: 'Work:x.txt', onClash: 'keep' }] });
    expect(await T.sendQueueText(getDb(), d)).toMatch(/^NEXT -/);
    const v = await version(d);
    await T.recordSendRx(getDb(), d, 'c', new Date(t0.getTime() + 60_000), { proto: 5, browse: true, write: true });
    expect(await T.sendQueueText(getDb(), d)).toMatch(/^NEXT [0-9a-f-]+ /);
    expect(await version(d)).toBe(v + 1);
    // Unchanged ability, no move; a report 30 s on rewrites the row, still no move.
    await T.recordSendRx(getDb(), d, 'c', new Date(t0.getTime() + 61_000), { proto: 5, browse: true, write: true });
    await T.recordSendRx(getDb(), d, 'c', new Date(t0.getTime() + 95_000), { proto: 5, browse: true, write: true });
    expect(await version(d)).toBe(v + 1);
    // Transfer gone again: the copy leaves the queue text, and the cursor says so.
    await T.recordSendRx(getDb(), d, 'u', new Date(t0.getTime() + 96_000));
    expect(await T.sendQueueText(getDb(), d)).toMatch(/^NEXT -/);
    expect(await version(d)).toBe(v + 2);
  });

  it('leaves the cursor alone when the ability to write changes and no copy onto a volume waits', async () => {
    const d = await device(); const t0 = new Date('2026-11-01T21:00:00Z');
    await T.recordSendRx(getDb(), d, 'u', t0);
    await q(d, await blob(new TextEncoder().encode('cursor-plain')), { path: 'p.txt' });
    const v = await version(d);
    await T.recordSendRx(getDb(), d, 'c', new Date(t0.getTime() + 1000), { proto: 5, browse: true, write: true });
    await T.recordSendRx(getDb(), d, 'u', new Date(t0.getTime() + 2000));
    expect(await version(d)).toBe(v);
  });

  it('writing switched off fails what waits to be written (readonly); an ordinary send and Transfer merely gone wait', async () => {
    const { remoteRequests } = await import('@/db/schema/remote-requests');
    const d = await device();
    await writable(d);
    const vol = ((await T.queueTransfers(getDb(), { orgId: 'org-a', deviceId: d, userId: 'u1', files: [
      { ...(await file('x', 'off-vol')), dest: 'Work:x.txt', onClash: 'keep' }] })) as { ids: string[] }).ids[0];
    const plain = ((await q(d, await blob(new TextEncoder().encode('off-plain')), { path: 'p.txt' })) as { id: string }).id;
    await getDb().insert(remoteRequests).values([
      { id: `w-${d}`, orgId: 'org-a', deviceId: d, kind: 'mkdir', amigaPath: 'Work:New' },
      { id: `l-${d}`, orgId: 'org-a', deviceId: d, kind: 'dir', amigaPath: 'Work:' },
    ]);
    // As the poll found it: Transfer 2.5 connected, writing switched off (plan 2026-11-01-net-consistency item 11: the
    // words are the board row's reason).
    await getDb().update(devices).set({ firmwareVersion: '1.23.1+gabc', sendRx: 'c', writeOn: false }).where(eq(devices.id, d));
    const v = await version(d);
    expect(await T.failWritesWhenOff(getDb(), d)).toEqual({ rows: 1, requests: 1 });
    expect(await row(vol)).toMatchObject({ status: 'failed', errorCode: 'readonly', errorText: 'Writing is off in Transfer' });
    expect((await row(plain)).status).toBe('queued');
    const reqs = await getDb().select().from(remoteRequests).where(eq(remoteRequests.deviceId, d));
    expect(Object.fromEntries(reqs.map((x) => [x.kind, [x.status, x.errorCode]]))).toEqual({ mkdir: ['failed', 'readonly'], dir: ['waiting', null] });
    expect(await version(d)).toBe(v + 1);
    expect(await T.failWritesWhenOff(getDb(), d)).toEqual({ rows: 0, requests: 0 });
    expect(await version(d)).toBe(v + 1);
  });

  it('a wifirom main board (kind rom, 0.x firmware) with writing off: its writes fail for Transfer\'s reason, not the firmware (romnet phase 5)', async () => {
    const d = await device();
    await writable(d);
    const vol = ((await T.queueTransfers(getDb(), { orgId: 'org-a', deviceId: d, userId: 'u1', files: [
      { ...(await file('x', 'rom-off-vol')), dest: 'Work:x.txt', onClash: 'keep' }] })) as { ids: string[] }).ids[0];
    await getDb().update(devices).set({ kind: 'rom', firmwareVersion: '0.2.2+g922269c', sendRx: 'c', writeOn: false }).where(eq(devices.id, d));
    expect(await T.failWritesWhenOff(getDb(), d)).toEqual({ rows: 1, requests: 0 });
    expect(await row(vol)).toMatchObject({ status: 'failed', errorCode: 'readonly', errorText: 'Writing is off in Transfer' });
  });

  it('a Skip answered by Transfer finishes the row skipped, not failed', async () => {
    const d = await device();
    const id = ((await q(d, await blob(new TextEncoder().encode('skip-me')), { path: 's.txt' })) as { id: string }).id;
    expect(await T.finishTransfer(getDb(), d, id, { ok: false, code: 'skipped', text: '' })).toBe(true);
    expect(await row(id)).toMatchObject({ status: 'skipped', errorCode: null });
  });
});
