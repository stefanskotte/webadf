import { describe, it, expect, beforeAll, afterAll } from 'vitest';
import { Client } from 'pg';

// A database of its own (the shared one is the live one).
const base = process.env.TEST_DATABASE_URL!;
const DB = 'webadf_rom_board_test';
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
const { eq } = await import('drizzle-orm');
const { organization } = await import('@/db/schema/auth');
const { devices, pairingCodes } = await import('@/db/schema/devices');
const { romJobs } = await import('@/db/schema/roms');
const { hashDeviceToken } = await import('@/lib/device-token');
const { recordRomState, romBoardOnline } = await import('./board');
const { POST: register } = await import('@/app/api/device/register/route');
const { POST: status } = await import('@/app/api/device/status/route');

const stateOf = (over: Record<string, unknown> = {}) => ({
  bus: 16, adapters: ['ok'], free: 3, running: 0, default: 0,
  images: [{ size: 524288, crc: 'ABCDEF01', ver: 47, rev: 111 }],
  jobAck: 0, job: null, ...over,
});
const row = async (id: string) => (await getDb().select().from(devices).where(eq(devices.id, id)))[0];
const job = async (id: string) => (await getDb().select().from(romJobs).where(eq(romJobs.id, id)))[0];
const mkJob = (id: string, deviceId: string, seq: number, state: string, result: unknown = null, createdAt = new Date()) =>
  getDb().insert(romJobs).values({ id, orgId: 'ro1', deviceId, seq, kind: 'restart', args: {}, state, result, createdAt });
const regBody = (code: string, extra: Record<string, unknown> = {}) => new Request('http://x/api/device/register', {
  method: 'POST', headers: { 'content-type': 'application/json' },
  body: JSON.stringify({ pairingCode: code, firmwareVersion: '1.0.0', macAddress: 'AA:BB:CC:DD:EE:FF', ...extra }),
});
const report = (token: string, body: unknown) => status(new Request('http://x/api/device/status', {
  method: 'POST', headers: { 'content-type': 'application/json', authorization: `Bearer ${token}` }, body: JSON.stringify(body),
}));

beforeAll(async () => {
  await admin(`drop database if exists ${DB} with (force)`);
  await admin(`create database ${DB}`);
  await migrate(getDb(), { migrationsFolder: 'drizzle' });
  const db = getDb();
  await db.insert(organization).values({ id: 'ro1', name: 'ro1', slug: 'ro1', createdAt: new Date() });
  await db.insert(devices).values([
    { id: 'rb1', orgId: 'ro1', name: 'ROM', tokenHash: hashDeviceToken('rom-tok'), kind: 'rom' },
    { id: 'rf1', orgId: 'ro1', name: 'Floppy', tokenHash: hashDeviceToken('flop-tok') },
  ]);
});
afterAll(async () => {
  await closeDb();
  await admin(`drop database if exists ${DB} with (force)`);
});

describe('register', () => {
  const mint = (code: string) => getDb().insert(pairingCodes).values({ code, orgId: 'ro1', createdByUserId: 'u1', expiresAt: new Date(Date.now() + 60_000) });
  it('stores kind rom when asked, floppy otherwise', async () => {
    await mint('ROMCODE1'); await mint('FLOPCODE');
    const r = await (await register(regBody('ROMCODE1', { kind: 'rom' }))).json();
    const f = await (await register(regBody('FLOPCODE'))).json();
    expect((await row(r.deviceId)).kind).toBe('rom');
    expect((await row(f.deviceId)).kind).toBe('floppy');
  });
  it('refuses an unknown kind', async () => {
    await mint('BADKIND1');
    expect((await register(regBody('BADKIND1', { kind: 'toaster' }))).status).toBe(400);
  });
});

describe('recordRomState', () => {
  it('stores the state (crc lower-cased) and the time', async () => {
    const now = new Date('2026-11-27T10:00:00Z');
    await recordRomState('rb1', (await import('./state')).romStateSchema.parse(stateOf()), now);
    const d = await row('rb1');
    expect(d.romState?.images[0].crc).toBe('abcdef01');
    expect(d.romStateAt?.toISOString()).toBe(now.toISOString());
  });
  it('marks a sent job done with the index, merging into an existing result', async () => {
    await mkJob('j-done', 'rb1', 1, 'sent', { romId: 'r9' });
    const { romStateSchema } = await import('./state');
    await recordRomState('rb1', romStateSchema.parse(stateOf({ jobAck: 1, job: { seq: 1, ok: true, error: null, index: 2 } })));
    const j = await job('j-done');
    expect(j.state).toBe('done');
    expect(j.result).toEqual({ romId: 'r9', index: 2 });
    expect(j.doneAt).not.toBeNull();
  });
  it('marks a failed job with its error', async () => {
    await mkJob('j-fail', 'rb1', 2, 'pending');
    const { romStateSchema } = await import('./state');
    await recordRomState('rb1', romStateSchema.parse(stateOf({ job: { seq: 2, ok: false, error: 'no space', index: null } })));
    const j = await job('j-fail');
    expect(j.state).toBe('failed');
    expect(j.error).toBe('no space');
  });
  it('ignores a result for an expired job or an unknown seq', async () => {
    await mkJob('j-exp', 'rb1', 3, 'expired');
    const { romStateSchema } = await import('./state');
    await recordRomState('rb1', romStateSchema.parse(stateOf({ job: { seq: 3, ok: true, error: null, index: 0 } })));
    expect((await job('j-exp')).state).toBe('expired');
    await recordRomState('rb1', romStateSchema.parse(stateOf({ job: { seq: 99, ok: true, error: null, index: 0 } })));
  });
  it('expires a late result for a job older than the expiry instead of settling it', async () => {
    const now = new Date();
    await mkJob('j-late', 'rb1', 5, 'sent', null, new Date(now.getTime() - 6 * 60_000));
    const { romStateSchema } = await import('./state');
    await recordRomState('rb1', romStateSchema.parse(stateOf({ job: { seq: 5, ok: true, error: null, index: 0 } })), now);
    const j = await job('j-late');
    expect(j.state).toBe('expired');
    expect(j.result).toBeNull();
  });
  it('does not touch another device\'s job of the same seq', async () => {
    await mkJob('j-other', 'rf1', 1, 'sent');
    const { romStateSchema } = await import('./state');
    await recordRomState('rb1', romStateSchema.parse(stateOf({ job: { seq: 1, ok: true, error: null, index: 0 } })));
    expect((await job('j-other')).state).toBe('sent');
  });
});

describe('status route', () => {
  it('stores rom for a rom board and finishes its job', async () => {
    await mkJob('j-route', 'rb1', 4, 'sent');
    const res = await report('rom-tok', { mountedSha256: null, rom: stateOf({ job: { seq: 4, ok: true, error: null, index: 1 } }) });
    expect(res.status).toBe(204);
    expect((await row('rb1')).romState?.job?.seq).toBe(4);
    expect((await job('j-route')).state).toBe('done');
  });
  it('stores an empty board (running and default -1) and settles the job it reports', async () => {
    await mkJob('j-empty', 'rb1', 6, 'sent');
    const res = await report('rom-tok', { mountedSha256: null,
      rom: stateOf({ images: [], running: -1, default: -1, jobAck: 6, job: { seq: 6, ok: true, error: null, index: null } }) });
    expect(res.status).toBe(204);
    const d = await row('rb1');
    expect(d.romState?.images).toEqual([]);
    expect(d.romState?.running).toBe(-1);
    expect(d.romState?.default).toBe(-1);
    expect((await job('j-empty')).state).toBe('done');
  });
  it('ignores rom from a floppy device', async () => {
    const res = await report('flop-tok', { mountedSha256: null, rom: stateOf() });
    expect(res.status).toBe(204);
    expect((await row('rf1')).romState).toBeNull();
  });
  it('drops a malformed rom rather than failing the report', async () => {
    const res = await report('rom-tok', { mountedSha256: null, rom: { bus: 8 } });
    expect(res.status).toBe(204);
  });
});

describe('romBoardOnline', () => {
  const now = new Date('2026-11-27T10:00:00Z');
  const st = (adapters: string[]) => stateOf({ adapters }) as never;
  it('is ok when fresh and every adapter ok', () => {
    expect(romBoardOnline({ lastSeenAt: new Date(now.getTime() - 10_000), romState: st(['ok', 'ok']) }, now)).toEqual({ ok: true });
  });
  it('is amiga_off when an adapter is not ok', () => {
    expect(romBoardOnline({ lastSeenAt: now, romState: st(['unpowered']) }, now)).toEqual({ ok: false, reason: 'amiga_off' });
  });
  it('is adapter_error when an adapter answers wrongly (an error wins over unpowered)', () => {
    expect(romBoardOnline({ lastSeenAt: now, romState: st(['error']) }, now)).toEqual({ ok: false, reason: 'adapter_error' });
    expect(romBoardOnline({ lastSeenAt: now, romState: st(['ok', 'error']) }, now)).toEqual({ ok: false, reason: 'adapter_error' });
    expect(romBoardOnline({ lastSeenAt: now, romState: st(['unpowered', 'error']) }, now)).toEqual({ ok: false, reason: 'adapter_error' });
    expect(romBoardOnline({ lastSeenAt: now, romState: st(['ok', 'absent']) }, now)).toEqual({ ok: false, reason: 'amiga_off' });
    expect(romBoardOnline({ lastSeenAt: now, romState: st([]) }, now)).toEqual({ ok: false, reason: 'amiga_off' });
  });
  it('is offline when stale or never seen', () => {
    expect(romBoardOnline({ lastSeenAt: new Date(now.getTime() - 61_000), romState: st(['ok']) }, now)).toEqual({ ok: false, reason: 'offline' });
    expect(romBoardOnline({ lastSeenAt: null, romState: null }, now)).toEqual({ ok: false, reason: 'offline' });
  });
  it('is no_report when the board has not reported rom state yet', () => {
    expect(romBoardOnline({ lastSeenAt: now, romState: null }, now)).toEqual({ ok: false, reason: 'no_report' });
  });
});
