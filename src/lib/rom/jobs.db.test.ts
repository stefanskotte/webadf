import { describe, it, expect, beforeAll, afterAll } from 'vitest';
import { Client } from 'pg';

// A database of its own (the shared one is the live one).
const base = process.env.TEST_DATABASE_URL!;
const DB = 'webadf_rom_jobs_test';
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
const { and, eq } = await import('drizzle-orm');
const { JOB_WORDS } = await import('./job-words');
const { organization } = await import('@/db/schema/auth');
const { devices } = await import('@/db/schema/devices');
const { blobs } = await import('@/db/schema/catalog');
const { roms, romJobs } = await import('@/db/schema/roms');
const { hashDeviceToken } = await import('@/lib/device-token');
const { createRomJob, nextRomJob, listRomJobs, ROM_JOB_EXPIRY_MS } = await import('./jobs');

const NOW = new Date('2026-11-27T10:00:00Z');
const state = (over: Record<string, unknown> = {}) => ({
  bus: 16, adapters: ['ok'], free: 600000, running: 0, default: 0,
  images: [{ size: 524288, crc: 'aaaaaaaa', ver: 47, rev: 111 }, { size: 262144, crc: 'bbbbbbbb', ver: 37, rev: 175 }],
  jobAck: 0, job: null, ...over,
});
const dev = (id: string, over: Record<string, unknown> = {}) => ({
  id, orgId: 'jo1', name: id, tokenHash: hashDeviceToken(`tok-${id}`), kind: 'rom',
  lastSeenAt: NOW, romState: state(), romStateAt: NOW, ...over,
}) as typeof devices.$inferInsert;
const version = async (id: string) => (await getDb().select().from(devices).where(eq(devices.id, id)))[0].romJobVersion;
const sha = (c: string) => c.repeat(64);

beforeAll(async () => {
  await admin(`drop database if exists ${DB} with (force)`);
  await admin(`create database ${DB}`);
  await migrate(getDb(), { migrationsFolder: 'drizzle' });
  const db = getDb();
  await db.insert(organization).values([
    { id: 'jo1', name: 'jo1', slug: 'jo1', createdAt: new Date() },
    { id: 'jo2', name: 'jo2', slug: 'jo2', createdAt: new Date() },
  ]);
  await db.insert(devices).values([
    dev('b16'), dev('b32', { romState: state({ bus: 32 }) }),
    dev('boff', { lastSeenAt: new Date(NOW.getTime() - 120_000) }),
    dev('bnoreport', { romState: null, romStateAt: null }),
    dev('bamiga', { romState: state({ adapters: ['ok', 'absent'] }) }),
    dev('berror', { romState: state({ adapters: ['error'] }) }),
    dev('bfull', { romState: state({ free: 1000 }) }),
    dev('bseq'), dev('bq'), dev('bexp'), dev('bexp2'), dev('brs'), dev('bboot'), dev('bnob'), dev('bkind'),
    dev('bonce'), dev('bonce2'), dev('bonceboot'), dev('bwait'), dev('bwaitgo'), dev('bwaitexp'),
    // Adapter firmware (wifirom OTA): one staged, one up to date, a 32-bit pair with only B due.
    dev('bfwst', { romState: state({ adapterFw: ['0.2.0+ga'], adapterFwState: ['staged 0.2.1+gb'] }) }),
    dev('bfwcur', { romState: state({ adapterFw: ['0.2.1+gb'], adapterFwState: ['current'] }) }),
    dev('bfwpair', { romState: state({ bus: 32, adapters: ['ok', 'ok'], adapterFwState: ['current', 'due'] }) }),
    // Full, but holding a once image the adapter drops before a once upload (not the running one).
    dev('boncefull', { romState: state({ free: 1000, images: [
      { size: 524288, crc: 'aaaaaaaa', ver: 47, rev: 111 }, { size: 524288, crc: 'eeeeeeee', ver: null, rev: null, once: true },
    ] }) }),
    { id: 'floppy1', orgId: 'jo1', name: 'f', tokenHash: hashDeviceToken('tok-f') },
  ]);
  await db.insert(blobs).values([
    { sha256: sha('a'), sizeBytes: 524288, gzipSizeBytes: 1, storageKey: 'a' },
    { sha256: sha('b'), sizeBytes: 524288, gzipSizeBytes: 1, storageKey: 'b' },
  ]);
  await db.insert(roms).values([
    { id: 'r16', orgId: 'jo1', sha256: sha('a'), name: 'k16', kind: 'kickstart', size: 524288, bus: 16, busConfirmed: true, crc32: 'cccccccc' },
    { id: 'r32', orgId: 'jo1', sha256: sha('b'), name: 'k32', kind: 'kickstart', size: 524288, bus: 32, busConfirmed: true, crc32: 'dddddddd' },
  ]);
});
afterAll(async () => {
  await closeDb();
  await admin(`drop database if exists ${DB} with (force)`);
});

const add16 = { sha256: sha('a'), size: 524288, bus: 16 };
const create = (dev: string, kind: Parameters<typeof createRomJob>[3], args: unknown, org = 'jo1') =>
  createRomJob(org, 'u1', dev, kind, args, NOW);

describe('createRomJob refusals', () => {
  it('unknown board, another org, and a floppy board', async () => {
    expect(await create('nope', 'restart', { menu: true })).toEqual({ ok: false, reason: 'not_found' });
    expect(await create('b16', 'restart', { menu: true }, 'jo2')).toEqual({ ok: false, reason: 'not_found' });
    expect(await create('floppy1', 'restart', { menu: true })).toEqual({ ok: false, reason: 'not_rom' });
  });
  it('offline and amiga_off', async () => {
    expect(await create('boff', 'add', add16)).toEqual({ ok: false, reason: 'offline' });
    expect(await create('bamiga', 'add', add16)).toEqual({ ok: false, reason: 'amiga_off' });
  });
  it('no_report: online but nothing reported yet', async () => {
    expect(await create('bnoreport', 'add', add16)).toEqual({ ok: false, reason: 'no_report' });
    expect(JOB_WORDS.no_report).toBe("The board hasn't reported its ROMs yet");
  });
  it('adapter_error: an adapter answers but not properly', async () => {
    expect(await create('berror', 'add', add16)).toEqual({ ok: false, reason: 'adapter_error' });
    expect(JOB_WORDS.adapter_error).toBe("An adapter isn't answering properly");
  });
  it('bad args', async () => {
    expect(await create('b16', 'add', { sha256: 'x' })).toEqual({ ok: false, reason: 'bad_args' });
    expect(await create('b16', 'restart', {})).toEqual({ ok: false, reason: 'bad_args' });
    expect(await create('b16', 'remove', { crc: 'zz', size: 1 })).toEqual({ ok: false, reason: 'bad_args' });
  });
  it('bus mismatch both ways', async () => {
    expect(await create('b16', 'add', { sha256: sha('b'), size: 524288, bus: 32 })).toEqual({ ok: false, reason: 'bus_mismatch' });
    expect(await create('b32', 'add', add16)).toEqual({ ok: false, reason: 'bus_mismatch' });
  });
  it('bus_unconfirmed: a ROM whose machine is not set reaches no board, add or Boot once, whatever its guessed bus', async () => {
    const db = getDb();
    await db.insert(blobs).values({ sha256: sha('f'), sizeBytes: 524288, gzipSizeBytes: 1, storageKey: 'f' });
    await db.insert(roms).values({ id: 'ru', orgId: 'jo1', sha256: sha('f'), name: 'own build', kind: 'kickstart', size: 524288, bus: 16, crc32: '0badf00d' });
    const u = { sha256: sha('f'), size: 524288, bus: 16 };
    expect(await create('b16', 'add', u)).toEqual({ ok: false, reason: 'bus_unconfirmed' });
    expect(await create('bonce', 'boot', { ...u, crc: '0badf00d' })).toEqual({ ok: false, reason: 'bus_unconfirmed' });
    // Once the user says it is for a 16-bit Amiga, it goes.
    await db.update(roms).set({ busConfirmed: true }).where(eq(roms.id, 'ru'));
    expect((await create('b16', 'add', u)).ok).toBe(true);
    await db.delete(romJobs).where(eq(romJobs.deviceId, 'b16'));
    await db.delete(roms).where(eq(roms.id, 'ru'));
  });
  it('no room', async () => {
    expect(await create('bfull', 'add', add16)).toEqual({ ok: false, reason: 'no_room' });
  });
  it('removing the running image', async () => {
    expect(await create('b16', 'remove', { crc: 'aaaaaaaa', size: 524288 })).toEqual({ ok: false, reason: 'running' });
    expect((await create('b16', 'remove', { crc: 'bbbbbbbb', size: 262144 })).ok).toBe(true);
  });
  it('restart on a 32-bit board', async () => {
    expect(await create('b32', 'restart', { menu: true })).toEqual({ ok: false, reason: 'restart_32_later' });
    expect((await create('b32', 'fetch', { crc: 'aaaaaaaa', size: 524288 })).ok).toBe(true);
  });
  it('refusals leave no row and no version bump', async () => {
    expect(await listRomJobs('jo1', 'boff')).toHaveLength(0);
    expect(await version('boff')).toBe(0);
  });
});

describe('createRomJob boot (Boot once)', () => {
  const boot16 = { sha256: sha('a'), size: 524288, bus: 16 };
  it('a ROM of the library for the board\'s bus: the args carry the library row\'s crc', async () => {
    const r = await create('bonce', 'boot', boot16);
    expect(r.ok && r.job).toMatchObject({ kind: 'boot', state: 'pending', args: { ...boot16, crc: 'cccccccc' } });
    // The crc sent along must be the library's; upper case reads as lower.
    const upper = await create('bonce', 'boot', { ...boot16, crc: 'CCCCCCCC' });
    expect(upper.ok && upper.job.args).toEqual({ ...boot16, crc: 'cccccccc' });
    const [stored] = await getDb().select().from(romJobs).where(eq(romJobs.id, upper.ok ? upper.job.id : ''));
    expect(stored.args).toEqual({ ...boot16, crc: 'cccccccc' });
    expect(await create('bonce', 'boot', { ...boot16, crc: 'deadbeef' })).toEqual({ ok: false, reason: 'bad_args' });
  });
  it('not in the library (or another org\'s), or the wrong size: bad_args', async () => {
    expect(await create('bonce', 'boot', { ...boot16, sha256: sha('f') })).toEqual({ ok: false, reason: 'bad_args' });
    expect(await create('bonce', 'boot', { ...boot16, size: 262144 })).toEqual({ ok: false, reason: 'bad_args' });
    expect(await create('bonce', 'boot', { sha256: sha('a') })).toEqual({ ok: false, reason: 'bad_args' });
  });
  it('bus_mismatch: a 32-bit ROM on a 16-bit board, a 16-bit ROM on a 32-bit board', async () => {
    expect(await create('bonce', 'boot', { sha256: sha('b'), size: 524288, bus: 32 })).toEqual({ ok: false, reason: 'bus_mismatch' });
    expect(await create('bonce', 'boot', { ...boot16, bus: 32 })).toEqual({ ok: false, reason: 'bus_mismatch' });
    expect(await create('b32', 'boot', boot16)).toEqual({ ok: false, reason: 'bus_mismatch' });
  });
  it('restart_32_later: a 32-bit ROM on a 32-bit board', async () => {
    expect(await create('b32', 'boot', { sha256: sha('b'), size: 524288, bus: 32 })).toEqual({ ok: false, reason: 'restart_32_later' });
  });
  it('a board that cannot take jobs', async () => {
    expect(await create('boff', 'boot', boot16)).toEqual({ ok: false, reason: 'offline' });
    expect(await create('bamiga', 'boot', boot16)).toEqual({ ok: false, reason: 'amiga_off' });
    expect(await create('bnoreport', 'boot', boot16)).toEqual({ ok: false, reason: 'no_report' });
  });
  it('room: needed only when the board lacks it, counting the once images the adapter drops', async () => {
    expect(await create('bfull', 'boot', boot16)).toEqual({ ok: false, reason: 'no_room' });
    expect((await create('boncefull', 'boot', boot16)).ok).toBe(true);
    // Running the once image: it stays, so it gives no room.
    await getDb().update(devices).set({ romState: state({ free: 1000, running: 1, images: [
      { size: 524288, crc: 'aaaaaaaa', ver: 47, rev: 111 }, { size: 524288, crc: 'eeeeeeee', ver: null, rev: null, once: true },
    ] }) as never }).where(eq(devices.id, 'bonce2'));
    expect(await create('bonce2', 'boot', boot16)).toEqual({ ok: false, reason: 'no_room' });
    // A full table (32 images) with a once image to drop: free says nothing, the board decides (as rom_jobs.c has_room).
    const full = [...Array.from({ length: 31 }, (_, i) => ({ size: 262144, crc: `f${i.toString(16).padStart(7, '0')}`, ver: null, rev: null })),
      { size: 262144, crc: 'eeeeeeee', ver: null, rev: null, once: true }];
    await getDb().update(devices).set({ romState: state({ free: 0, images: full }) as never }).where(eq(devices.id, 'bonce2'));
    expect((await create('bonce2', 'boot', boot16)).ok).toBe(true);
    // On the board already: it just restarts into it, nothing to fit.
    await getDb().update(devices).set({ romState: state({ free: 0, images: [{ size: 524288, crc: 'cccccccc', ver: 47, rev: 111 }] }) as never })
      .where(eq(devices.id, 'bonce2'));
    expect((await create('bonce2', 'boot', boot16)).ok).toBe(true);
  });
  // Review 2026-12-02 round 2 item 4a: a combined board's Boot once that waited for the image buffer (jobWait) while its
  // firmware update rebooted it was never started: it goes out again to the next boot; once the board said jobGo (it
  // starts only after that report is accepted), never.
  it('a boot the board was still waiting on goes out again to its next boot, once', async () => {
    const { recordRomState } = await import('./board');
    expect((await create('bwait', 'boot', boot16)).ok).toBe(true);
    await create('bwait', 'arrange', { order: [], default: null });
    expect(await nextRomJob('bwait', 0, NOW, '0a1b2c3d')).toMatchObject({ seq: 1, kind: 'boot' });
    await recordRomState('bwait', state({ jobWait: { seq: 1, why: 'memory' } }) as never, NOW);
    let [row] = await getDb().select().from(romJobs).where(eq(romJobs.deviceId, 'bwait'));
    expect(row).toMatchObject({ seq: 1, state: 'sent', result: { sentBoot: '0a1b2c3d', waiting: true } });
    // The update rebooted it: the new boot's first report knows nothing of the wait, and leaves the mark.
    await recordRomState('bwait', state() as never, NOW);
    expect(await nextRomJob('bwait', 0, NOW, 'ffffffff')).toMatchObject({ seq: 1, kind: 'boot', args: { ...boot16 } });
    [row] = await getDb().select().from(romJobs).where(eq(romJobs.deviceId, 'bwait'));
    expect(row.result).toEqual({ sentBoot: 'ffffffff' });   // sent to that boot now, the mark off
    expect(await nextRomJob('bwait', 0, NOW, 'ffffffff')).toMatchObject({ seq: 1, kind: 'boot' });   // same-boot rule
    expect(await nextRomJob('bwait', 0, NOW, '12345678')).toMatchObject({ seq: 2, kind: 'arrange' });   // never a third
    expect(await nextRomJob('bwait', 0, NOW)).toMatchObject({ seq: 2, kind: 'arrange' });
  });
  it('a boot still marked waiting past the 5-minute expiry is expired, never sent again', async () => {
    const { recordRomState } = await import('./board');
    expect((await create('bwaitexp', 'boot', boot16)).ok).toBe(true);
    expect(await nextRomJob('bwaitexp', 0, NOW, '0a1b2c3d')).toMatchObject({ seq: 1, kind: 'boot' });
    await recordRomState('bwaitexp', state({ jobWait: { seq: 1, why: 'memory' } }) as never, NOW);
    let [row] = await getDb().select().from(romJobs).where(eq(romJobs.deviceId, 'bwaitexp'));
    expect(row).toMatchObject({ state: 'sent', result: { waiting: true } });
    // The board rebooted and polls again past the expiry: the waiting row goes no further.
    const later = new Date(NOW.getTime() + ROM_JOB_EXPIRY_MS + 1000);
    expect(await nextRomJob('bwaitexp', 0, later, 'ffffffff')).toBeNull();
    [row] = await getDb().select().from(romJobs).where(eq(romJobs.deviceId, 'bwaitexp'));
    expect(row.state).toBe('expired');
    expect(row.result).toEqual({ sentBoot: '0a1b2c3d', waiting: true });   // never moved to the new boot
    expect(await nextRomJob('bwaitexp', 0, later, '0a1b2c3d')).toBeNull();
  });
  it('a boot the board said it takes (jobGo) never goes out again to another boot', async () => {
    const { recordRomState } = await import('./board');
    expect((await create('bwaitgo', 'boot', boot16)).ok).toBe(true);
    await create('bwaitgo', 'arrange', { order: [], default: null });
    expect(await nextRomJob('bwaitgo', 0, NOW, '0a1b2c3d')).toMatchObject({ seq: 1, kind: 'boot' });
    await recordRomState('bwaitgo', state({ jobWait: { seq: 1, why: 'memory' } }) as never, NOW);
    await recordRomState('bwaitgo', state({ jobGo: { seq: 1 } }) as never, NOW);
    const [row] = await getDb().select().from(romJobs).where(eq(romJobs.deviceId, 'bwaitgo'));
    expect(row.result).toEqual({ sentBoot: '0a1b2c3d' });
    expect(await nextRomJob('bwaitgo', 0, NOW, 'ffffffff')).toMatchObject({ seq: 2, kind: 'arrange' });
    // a waiting mark never sends a boot to a board with no boot id
    await getDb().update(romJobs).set({ result: { sentBoot: '0a1b2c3d', waiting: true } })
      .where(and(eq(romJobs.deviceId, 'bwaitgo'), eq(romJobs.seq, 1)));
    expect(await nextRomJob('bwaitgo', 0, NOW)).toMatchObject({ seq: 2, kind: 'arrange' });
  });
  it('a sent boot goes out again only to the same boot (it restarts the Amiga, as a restart does)', async () => {
    expect((await create('bonceboot', 'boot', boot16)).ok).toBe(true);
    await create('bonceboot', 'arrange', { order: [], default: null });
    expect(await nextRomJob('bonceboot', 0, NOW, '0a1b2c3d')).toMatchObject({ seq: 1, kind: 'boot', args: { ...boot16, crc: 'cccccccc' } });
    expect(await nextRomJob('bonceboot', 0, NOW, '0a1b2c3d')).toMatchObject({ seq: 1, kind: 'boot' });
    expect(await nextRomJob('bonceboot', 0, NOW, 'ffffffff')).toMatchObject({ seq: 2, kind: 'arrange' });
    expect(await nextRomJob('bonceboot', 0, NOW)).toMatchObject({ seq: 2, kind: 'arrange' });
  });
});

describe('createRomJob', () => {
  it('numbers jobs per device, bumps the version, stores {} for no args', async () => {
    const a = await create('bseq', 'restart', { menu: true });
    const b = await create('bseq', 'add', add16);
    const c = await create('bq', 'arrange', { order: [{ crc: 'aaaaaaaa', size: 524288 }], default: null });
    expect(a.ok && a.job.seq).toBe(1);
    expect(b.ok && b.job.seq).toBe(2);
    expect(c.ok && c.job.seq).toBe(1);
    expect(await version('bseq')).toBe(2);
    expect(b.ok && b.job).toMatchObject({ kind: 'add', state: 'pending', args: add16, error: null, result: null, doneAt: null });
    const rows = await listRomJobs('jo1', 'bseq');
    expect(rows.map((r) => r.seq)).toEqual([2, 1]);
    expect(await listRomJobs('jo2', 'bseq')).toEqual([]);
  });
  it('stores args as {} when a kind has none (restart menu keeps its own arg)', async () => {
    const rows = await getDb().select().from(romJobs).where(eq(romJobs.deviceId, 'bseq'));
    expect(rows.every((r) => r.args !== null)).toBe(true);
  });
});

describe('nextRomJob', () => {
  it('returns jobs in order, one at a time, marks sent, skips <= romAck', async () => {
    for (const n of [1, 2, 3]) await create('bq', 'restart', { menu: true });
    // bq has seq 1 (arrange) already, so seqs 1..4
    const first = await nextRomJob('bq', 0, NOW);
    expect(first).toMatchObject({ seq: 1, kind: 'arrange' });
    const [row] = await getDb().select().from(romJobs).where(eq(romJobs.deviceId, 'bq'));
    expect(row.state).toBe('sent');
    expect(row.sentAt?.toISOString()).toBe(NOW.toISOString());
    // not acked: delivered again, still seq 1
    expect((await nextRomJob('bq', 0, NOW))?.seq).toBe(1);
    expect((await nextRomJob('bq', 1, NOW))?.seq).toBe(2);
    expect((await nextRomJob('bq', 3, NOW))?.seq).toBe(4);
    expect(await nextRomJob('bq', 4, NOW)).toBeNull();
  });
  it('delivers a restart once only: a sent restart is not sent again, the next job is', async () => {
    expect((await create('brs', 'restart', { menu: true })).ok).toBe(true);
    await create('brs', 'arrange', { order: [], default: null });
    expect(await nextRomJob('brs', 0, NOW)).toMatchObject({ seq: 1, kind: 'restart' });
    // The board rebooted before acking: the restart stays sent, never delivered again.
    expect(await nextRomJob('brs', 0, NOW)).toMatchObject({ seq: 2, kind: 'arrange' });
    expect(await nextRomJob('brs', 0, NOW)).toMatchObject({ seq: 2, kind: 'arrange' });   // a sent non-restart is
    const rows = await getDb().select().from(romJobs).where(eq(romJobs.deviceId, 'brs'));
    expect(rows.find((r) => r.seq === 1)?.state).toBe('sent');
  });
  it('a sent restart goes out again to the same boot (the board never read it), never to another boot or none', async () => {
    expect((await create('bboot', 'restart', { menu: true })).ok).toBe(true);
    await create('bboot', 'arrange', { order: [], default: null });
    expect(await nextRomJob('bboot', 0, NOW, '0a1b2c3d')).toMatchObject({ seq: 1, kind: 'restart' });
    const [row] = await getDb().select().from(romJobs).where(eq(romJobs.deviceId, 'bboot'));
    expect(row).toMatchObject({ seq: 1, state: 'sent', result: { sentBoot: '0a1b2c3d' } });
    // Same boot polling again with romAck below it: the watch ended the poll before the answer was read.
    expect(await nextRomJob('bboot', 0, NOW, '0a1b2c3d')).toMatchObject({ seq: 1, kind: 'restart' });
    // A rebooted board (another boot id), none, or a garbled one: never restarted twice; the next job goes out.
    expect(await nextRomJob('bboot', 0, NOW, 'ffffffff')).toMatchObject({ seq: 2, kind: 'arrange' });
    expect(await nextRomJob('bboot', 0, NOW)).toMatchObject({ seq: 2, kind: 'arrange' });
    expect(await nextRomJob('bboot', 0, NOW, '0A1B2C3D')).toMatchObject({ seq: 2, kind: 'arrange' });
    // Acked: the same boot moves on.
    expect(await nextRomJob('bboot', 1, NOW, '0a1b2c3d')).toMatchObject({ seq: 2, kind: 'arrange' });
  });
  it('a restart first sent without a boot id is never sent again, even to a board that now sends one', async () => {
    expect((await create('bnob', 'restart', { menu: true })).ok).toBe(true);
    expect(await nextRomJob('bnob', 0, NOW)).toMatchObject({ seq: 1, kind: 'restart' });
    const [row] = await getDb().select().from(romJobs).where(eq(romJobs.deviceId, 'bnob'));
    expect(row.result).toBeNull();
    expect(await nextRomJob('bnob', 0, NOW, '0a1b2c3d')).toBeNull();
  });
  it('other kinds are unchanged: a sent job goes out again to any boot, or none', async () => {
    await create('bkind', 'arrange', { order: [], default: null });
    expect(await nextRomJob('bkind', 0, NOW, '11111111')).toMatchObject({ seq: 1, kind: 'arrange' });
    expect(await nextRomJob('bkind', 0, NOW, '22222222')).toMatchObject({ seq: 1, kind: 'arrange' });
    expect(await nextRomJob('bkind', 0, NOW)).toMatchObject({ seq: 1, kind: 'arrange' });
  });
  it('settling keeps sentBoot (the result merges)', async () => {
    const { recordRomState } = await import('./board');
    await recordRomState('bkind', state({ jobAck: 1, job: { seq: 1, ok: true, index: 0 } }) as never, NOW);
    const [row] = await getDb().select().from(romJobs).where(eq(romJobs.deviceId, 'bkind'));
    expect(row).toMatchObject({ state: 'done', result: { sentBoot: '11111111', index: 0 } });
  });
  it('does not deliver a settled job', async () => {
    await getDb().update(romJobs).set({ state: 'done' }).where(eq(romJobs.deviceId, 'bq'));
    expect(await nextRomJob('bq', 0, NOW)).toBeNull();
  });
  it('expires a 6-minute-old pending job and does not deliver it', async () => {
    const made = await create('bexp', 'restart', { menu: true });
    expect(made.ok).toBe(true);
    const later = new Date(NOW.getTime() + 6 * 60_000);
    await getDb().update(romJobs).set({ createdAt: NOW }).where(eq(romJobs.deviceId, 'bexp'));
    expect(await nextRomJob('bexp', 0, later)).toBeNull();
    const [row] = await getDb().select().from(romJobs).where(eq(romJobs.deviceId, 'bexp'));
    expect(row.state).toBe('expired');
    const views = await listRomJobs('jo1', 'bexp');
    expect(views[0].state).toBe('expired');
  });
});

describe('listRomJobs: expired read-side', () => {
  it('a pending or sent job older than the expiry reads as expired, without being changed in the table', async () => {
    const a = await create('bexp2', 'restart', { menu: true });
    const b = await create('bexp2', 'remove', { crc: 'bbbbbbbb', size: 262144 });
    if (!a.ok || !b.ok) throw new Error('not created');
    await getDb().update(romJobs).set({ state: 'sent' }).where(eq(romJobs.id, b.job.id));
    const later = new Date(NOW.getTime() + ROM_JOB_EXPIRY_MS + 1000);
    const views = await listRomJobs('jo1', 'bexp2', 20, later);
    expect(views.map((v) => v.state)).toEqual(['expired', 'expired']);
    // Before the expiry they read as they are.
    expect((await listRomJobs('jo1', 'bexp2', 20, NOW)).map((v) => v.state)).toEqual(['sent', 'pending']);
    const rows = await getDb().select().from(romJobs).where(eq(romJobs.deviceId, 'bexp2'));
    expect(rows.map((r) => r.state).sort()).toEqual(['pending', 'sent']);
  });
  it('a done or failed job stays as it is however old', async () => {
    await getDb().update(romJobs).set({ state: 'done' }).where(eq(romJobs.deviceId, 'bexp2'));
    const later = new Date(NOW.getTime() + 60 * 60_000);
    expect((await listRomJobs('jo1', 'bexp2', 20, later)).map((v) => v.state)).toEqual(['done', 'done']);
  });
});

describe('restarting into an image on the board (restart, a new default)', () => {
  it('refuses one the library holds unconfirmed or for the other bus; one only on the board goes as before', async () => {
    const db = getDb();
    const imgs = [
      { size: 524288, crc: 'aaaaaaaa', ver: 47, rev: 111 }, { size: 262144, crc: 'bbbbbbbb', ver: 37, rev: 175 },
      { size: 524288, crc: '12121212', ver: 40, rev: 68 }, { size: 524288, crc: '34343434', ver: 40, rev: 70 },
    ];
    await db.insert(devices).values(dev('brdef', { romState: state({ images: imgs }) }));
    await db.insert(blobs).values([
      { sha256: '1'.repeat(64), sizeBytes: 262144, gzipSizeBytes: 1, storageKey: '1' },
      { sha256: '2'.repeat(64), sizeBytes: 524288, gzipSizeBytes: 1, storageKey: '2' },
      { sha256: '3'.repeat(64), sizeBytes: 524288, gzipSizeBytes: 1, storageKey: '3' },
    ]);
    await db.insert(roms).values([
      // B went on under the old blanket 16-bit default: unconfirmed now.
      { id: 'rb', orgId: 'jo1', sha256: '1'.repeat(64), name: 'B', kind: 'kickstart', size: 262144, bus: 16, crc32: 'bbbbbbbb' },
      { id: 'r12', orgId: 'jo1', sha256: '2'.repeat(64), name: 'A4000', kind: 'kickstart', size: 524288, bus: 32, busConfirmed: true, crc32: '12121212' },
      { id: 'r34', orgId: 'jo1', sha256: '3'.repeat(64), name: 'ok', kind: 'kickstart', size: 524288, bus: 16, busConfirmed: true, crc32: '34343434' },
    ]);
    const B = { crc: 'bbbbbbbb', size: 262144 };
    const W = { crc: '12121212', size: 524288 };
    expect(await create('brdef', 'restart', B)).toEqual({ ok: false, reason: 'bus_unconfirmed' });
    expect(await create('brdef', 'restart', W)).toEqual({ ok: false, reason: 'bus_mismatch' });
    expect(await create('brdef', 'arrange', { order: imgs.map(({ crc, size }) => ({ crc, size })), default: B })).toEqual({ ok: false, reason: 'bus_unconfirmed' });
    expect(await create('brdef', 'arrange', { order: [], default: W })).toEqual({ ok: false, reason: 'bus_mismatch' });
    // Confirmed for this bus, or not in the library at all (only on the board): as before.
    expect((await create('brdef', 'restart', { crc: '34343434', size: 524288 })).ok).toBe(true);
    expect((await create('brdef', 'arrange', { order: [], default: { crc: '34343434', size: 524288 } })).ok).toBe(true);
    expect((await create('brdef', 'restart', { crc: 'aaaaaaaa', size: 524288 })).ok).toBe(true);
    // A reorder that keeps the board's default (A) is not a restart into anything new; the menu is not checked.
    expect((await create('brdef', 'arrange', { order: [], default: { crc: 'aaaaaaaa', size: 524288 } })).ok).toBe(true);
    expect((await create('brdef', 'restart', { menu: true })).ok).toBe(true);
    // Once B's machine is set to 16-bit it can be restarted into.
    await db.update(roms).set({ busConfirmed: true }).where(eq(roms.id, 'rb'));
    expect((await create('brdef', 'restart', B)).ok).toBe(true);
  });
});

// wifirom OTA (Task 5): "Update adapters now" queues the main board's fwadapter job, only while one is due or staged.
describe('fwadapter (Update adapters now)', () => {
  it('queues {} for a board with an adapter staged, and the poll delivers it', async () => {
    const r = await create('bfwst', 'fwadapter', {});
    expect(r.ok).toBe(true);
    if (!r.ok) return;
    expect(r.job).toMatchObject({ kind: 'fwadapter', args: {}, state: 'pending' });
    expect(await nextRomJob('bfwst', 0, NOW)).toEqual({ seq: r.job.seq, kind: 'fwadapter', args: {} });
  });
  it('refuses when no adapter has an update waiting', async () => {
    expect(await create('bfwcur', 'fwadapter', {})).toEqual({ ok: false, reason: 'fw_not_due' });
    expect(await create('b16', 'fwadapter', {})).toEqual({ ok: false, reason: 'fw_not_due' });   // an older board: no states
  });
  it('one port of a pair: only the one that is due', async () => {
    expect(await create('bfwpair', 'fwadapter', { port: 'a' })).toEqual({ ok: false, reason: 'fw_not_due' });
    expect((await create('bfwpair', 'fwadapter', { port: 'b' })).ok).toBe(true);
  });
  it('bad args, and the Amiga off, are refused as for every job', async () => {
    expect(await create('bfwst', 'fwadapter', { port: 'c' })).toEqual({ ok: false, reason: 'bad_args' });
    expect(await create('bamiga', 'fwadapter', {})).toEqual({ ok: false, reason: 'amiga_off' });
  });
});
