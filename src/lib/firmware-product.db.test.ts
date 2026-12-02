// wifirom OTA (Task 5): the registry's two firmware lines (firmware_releases.product, migration 0065). The migration on
// a registry that already holds the floppy's releases; every reader's product filter, both ways (a floppy never sees
// a rom release, a ROM board never a floppy's); the automatic main board offer; promote and import per line.
import { describe, it, expect, beforeAll, afterAll, vi } from 'vitest';
import { Client } from 'pg';
import { createHash, generateKeyPairSync, randomUUID, sign } from 'node:crypto';
import { cpSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

const base = process.env.TEST_DATABASE_URL!;
const DB = 'webadf_fw_product_test';
const url = new URL(base); url.pathname = `/${DB}`; process.env.DATABASE_URL = url.toString();
const storageDir = mkdtempSync(join(tmpdir(), 'webadf-fwproduct-'));
process.env.STORAGE_DIR = storageDir;
process.env.BLOB_READ_WRITE_TOKEN = '';
process.env.SUPERADMIN_EMAILS = 'admin@x.test';
process.env.FIRMWARE_BENCH_ORGS = 'org-bench';
async function admin(stmt: string) { const c = new Client({ connectionString: base }); await c.connect(); try { await c.query(stmt); } finally { await c.end(); } }

const requireSuperAdmin = vi.fn(async () => ({ userId: 'u-admin', email: 'admin@x.test' }));
vi.mock('@/lib/superadmin', () => ({ requireSuperAdmin: () => requireSuperAdmin() }));

const { getDb, closeDb } = await import('@/db');
const { migrate } = await import('drizzle-orm/node-postgres/migrator');
const { sql, eq } = await import('drizzle-orm');
const { devices } = await import('@/db/schema/devices');
const { firmwareReleases } = await import('@/db/schema/firmware');
const { user } = await import('@/db/schema/auth');
const { firmwareStore } = await import('@/lib/storage');
const { hashDeviceToken } = await import('@/lib/device-token');
const R = await import('./firmware-releases');
const { readFirmwareInstruction, recordStatus } = await import('./mount');
const { requestFirmwareUpdate } = await import('./firmware-update');
const { offerRomFirmware } = await import('./rom/fw-offer');
const Q = await import('./admin-queries');
const { firmwareSummary } = await import('./about/firmware-summary');
const { runFirmwareImport } = await import('./firmware-import');
const { firmwareManifest } = await import('./firmware-manifest');
const { romGithubReleasePlan } = await import('./rom-firmware-release');
const { signingKeyId } = await import('../../scripts/firmware-signing-key');
const { GET: download } = await import('@/app/api/device/firmware/[version]/route');
const { POST: promote } = await import('@/app/api/admin/firmware/[id]/promote/route');

const db = () => getDb();

/** The migrations folder as it was before 0065: the journal cut at 0064. */
function before0065(): string {
  const dir = mkdtempSync(join(tmpdir(), 'webadf-mig-'));
  cpSync('drizzle', dir, { recursive: true });
  const jp = join(dir, 'meta', '_journal.json');
  const j = JSON.parse(readFileSync(jp, 'utf8')) as { entries: { idx: number; tag: string }[] };
  expect(j.entries.some((e) => e.tag === '0065_firmware_product')).toBe(true);
  j.entries = j.entries.filter((e) => e.idx < 65);
  writeFileSync(jp, JSON.stringify(j));
  return dir;
}

type Line = 'floppy' | 'rom' | 'combo' | 'combo-revd';
async function release(product: Line, version: string, sequence: number, opts: { notes?: string | null; bytes?: Buffer } = {}) {
  const id = randomUUID();
  const bytes = opts.bytes ?? Buffer.from(`${product} image ${version}`);
  const blobPath = product === 'floppy' ? `firmware/${version}.bin` : `firmware/${product}/${version}.bin`;
  await firmwareStore.put(blobPath, bytes);
  await db().insert(firmwareReleases).values({
    id, product, version, sequence, semver: version.split('+')[0], sha256: createHash('sha256').update(bytes).digest('hex'),
    sizeBytes: bytes.length, blobPath, signature: `sig-${product}-${sequence}`, signingKeyId: 'k1', signatureFormat: 2,
    notes: opts.notes ?? null, publishedByUserId: 'u-admin',
  });
  return id;
}
async function device(id: string, kind: 'floppy' | 'rom' | 'combo', over: Partial<typeof devices.$inferInsert> = {}) {
  await db().insert(devices).values({
    id, orgId: 'org-a', name: `Board ${id}`, tokenHash: hashDeviceToken(`tok-${id}`), kind, lastSeenAt: new Date(), ...over,
  });
}
const dev = async (id: string) => (await db().select().from(devices).where(eq(devices.id, id)))[0];
const get = (id: string, version: string) => download(
  new Request(`http://test/api/device/firmware/${version}`, { headers: { authorization: `Bearer tok-${id}` } }),
  { params: Promise.resolve({ version }) },
);

beforeAll(async () => {
  await admin(`drop database if exists ${DB} with (force)`);
  await admin(`create database ${DB}`);
  // The registry as it was: the floppy's releases, before the column.
  await migrate(db(), { migrationsFolder: before0065() });
  await db().execute(sql`insert into firmware_releases (id, version, sequence, semver, sha256, size_bytes, blob_path, signature,
    signing_key_id, signature_format, published_by_user_id) values
    ('old1', '1.0.0+g1', 1, '1.0.0', ${'a'.repeat(64)}, 1, 'firmware/1.0.0+g1.bin', 's', 'k', 2, 'u-admin'),
    ('old2', '1.1.0+g2', 2, '1.1.0', ${'b'.repeat(64)}, 1, 'firmware/1.1.0+g2.bin', 's', 'k', 2, 'u-admin')`);
  await migrate(db(), { migrationsFolder: 'drizzle' });
  await db().insert(user).values({ id: 'u-admin', name: 'Admin', email: 'admin@x.test' });
});
afterAll(async () => {
  await closeDb();
  await admin(`drop database if exists ${DB} with (force)`);
  rmSync(storageDir, { recursive: true, force: true });
});

describe('0065_firmware_product', () => {
  it("every release before it is the floppy's", async () => {
    const r = await db().execute(sql`select id, product from firmware_releases order by id`);
    expect(r.rows).toEqual([{ id: 'old1', product: 'floppy' }, { id: 'old2', product: 'floppy' }]);
  });
  it('version and sequence are unique per line: wifirom counts its own from 1, and may share a version string', async () => {
    await release('rom', '1.0.0+g1', 1);   // the floppy's version AND sequence, in the other line
    await expect(release('rom', '1.0.0+g1', 9)).rejects.toThrow();
    await expect(release('rom', '9.9.9+g9', 1)).rejects.toThrow();
    await expect(release('floppy', '1.0.0+g1', 7)).rejects.toThrow();
    await db().delete(firmwareReleases).where(eq(firmwareReleases.product, 'rom'));
  });
  it('a product other than floppy or rom is refused', async () => {
    await expect(db().execute(sql`insert into firmware_releases (id, product, version, sequence, semver, sha256, size_bytes,
      blob_path, signature, signing_key_id, published_by_user_id) values ('x', 'toaster', '1.0.0+g1', 50, '1.0.0', 'a', 1, 'b',
      's', 'k', 'u')`)).rejects.toThrow();
  });
});

describe('the readers, both ways', () => {
  beforeAll(async () => {
    await release('floppy', '1.2.0+g3', 3);
    await release('rom', '0.2.0+gr1', 1);
    await release('rom', '0.2.1+gr2', 2);
    // The same version string in both lines: each board must get its own line's image.
    await release('floppy', '7.7.7+gsame', 4, { bytes: Buffer.from('floppy bytes') });
    await release('rom', '7.7.7+gsame', 3, { bytes: Buffer.from('rom bytes') });
    await device('fl1', 'floppy', { firmwareVersion: '1.1.0+g2', updateProtocol: 1 });
    await device('rm1', 'rom', { firmwareVersion: '0.2.0+gr1', updateProtocol: 1 });
  });

  it('listReleases and latestReleaseSequence read one line', async () => {
    expect((await R.listReleases('org-a', 'floppy')).map((r) => r.version)).toEqual(['7.7.7+gsame', '1.2.0+g3', '1.1.0+g2', '1.0.0+g1']);
    expect((await R.listReleases('org-a', 'rom')).map((r) => r.version)).toEqual(['7.7.7+gsame', '0.2.1+gr2', '0.2.0+gr1']);
    expect(await R.latestReleaseSequence('org-a', 'floppy')).toBe(4);
    expect(await R.latestReleaseSequence('org-a', 'rom')).toBe(3);
    expect(await R.latestReleaseMarker('org-a')).toBe('4/3/0/0');   // floppy/rom/combo/combo-revd
    expect((await R.readExistingReleases('rom')).map((r) => r.sequence).sort()).toEqual([1, 2, 3]);
    expect(await R.readCurrentRelease('rom')).toEqual({ version: '7.7.7+gsame', sequence: 3 });
    expect((await R.readCurrentReleases()).floppy).toEqual({ version: '7.7.7+gsame', sequence: 4 });
  });

  it("the poll's `update`: a floppy never gets a rom release, a ROM board never a floppy's", async () => {
    // Pointed (somehow) at the other line's only version: no instruction at all.
    await db().update(devices).set({ desiredFirmwareVersion: '0.2.1+gr2' }).where(eq(devices.id, 'fl1'));
    await db().update(devices).set({ desiredFirmwareVersion: '1.2.0+g3' }).where(eq(devices.id, 'rm1'));
    expect(await readFirmwareInstruction('fl1')).toBeNull();
    expect(await readFirmwareInstruction('rm1')).toBeNull();
    // A shared version string: each its own line's image.
    await db().update(devices).set({ desiredFirmwareVersion: '7.7.7+gsame' }).where(sql`${devices.id} in ('fl1', 'rm1')`);
    expect((await readFirmwareInstruction('fl1'))).toMatchObject({ sequence: 4, sha256: createHash('sha256').update('floppy bytes').digest('hex') });
    expect((await readFirmwareInstruction('rm1'))).toMatchObject({ sequence: 3, sha256: createHash('sha256').update('rom bytes').digest('hex') });
    await db().update(devices).set({ desiredFirmwareVersion: null }).where(sql`${devices.id} in ('fl1', 'rm1')`);
  });

  it('the download route serves a board its own line only', async () => {
    expect((await get('fl1', '0.2.1+gr2')).status).toBe(404);
    expect((await get('rm1', '1.2.0+g3')).status).toBe(404);
    const rom = await get('rm1', '0.2.1+gr2');
    expect(rom.status).toBe(200);
    expect(Buffer.from(await rom.arrayBuffer()).toString()).toBe('rom image 0.2.1+gr2');
    expect(Buffer.from(await (await get('rm1', '7.7.7+gsame')).arrayBuffer()).toString()).toBe('rom bytes');
    expect(Buffer.from(await (await get('fl1', '7.7.7+gsame')).arrayBuffer()).toString()).toBe('floppy bytes');
  });

  it("a request names a release of the board's own line, else other_product", async () => {
    expect(await requestFirmwareUpdate('org-a', 'u', ['fl1'], '0.2.1+gr2'))
      .toEqual({ ok: false, kind: 'refused', refusals: [{ deviceId: 'fl1', name: 'Board fl1', reason: 'other_product' }] });
    expect(await requestFirmwareUpdate('org-a', 'u', ['rm1'], '1.2.0+g3'))
      .toEqual({ ok: false, kind: 'refused', refusals: [{ deviceId: 'rm1', name: 'Board rm1', reason: 'other_product' }] });
    expect(await requestFirmwareUpdate('org-a', 'u', ['rm1'], '0.0.1+gnone')).toEqual({ ok: false, kind: 'unknown_version' });
  });

  it("the About summary measures each board against its own line", async () => {
    const s = await firmwareSummary('org-a');
    expect(s.latest?.version).toBe('7.7.7+gsame');
    // fl1 1.1.0 behind the floppy line; rm1 0.2.0 behind the rom line (never "unrecognised" in the floppy's).
    expect(s.behind).toBe(2);
  });

  it("the admin reads join each board's version in its own line", async () => {
    const dist = await Q.adminFirmwareDistribution();
    expect(dist.find((r) => r.version === '0.2.0+gr1')).toMatchObject({ product: 'rom', sequence: 1 });
    expect(dist.find((r) => r.version === '1.1.0+g2')).toMatchObject({ product: 'floppy', sequence: 2 });
    const attention = await Q.adminNeedsAttention();
    expect(attention.find((r) => r.deviceId === 'rm1')?.reasons[0].text).toBe('Behind: runs 0.2.0+gr1, current is 7.7.7+gsame');
    const boards = await Q.adminBoardsByVersion([{ product: 'rom', version: '0.2.0+gr1' }, { product: 'floppy', version: '0.2.0+gr1' }]);
    expect(boards.get(Q.boardsKey('rom', '0.2.0+gr1'))).toBe(1);
    expect(boards.get(Q.boardsKey('floppy', '0.2.0+gr1'))).toBeUndefined();
    const list = await R.listReleasesFull({ limit: 25, offset: 0 });
    expect(list.map((r) => `${r.product}:${r.sequence}`)).toEqual(['floppy:4', 'floppy:3', 'floppy:2', 'floppy:1', 'rom:3', 'rom:2', 'rom:1']);
    expect(list.filter((r) => r.isCurrent).map((r) => `${r.product}:${r.sequence}`)).toEqual(['floppy:4', 'rom:3']);
  });
});

describe('the automatic main board offer', () => {
  beforeAll(async () => {
    await db().delete(firmwareReleases).where(eq(firmwareReleases.product, 'rom'));
    await release('rom', '0.2.0+gr1', 1);
    await release('rom', '0.2.1+gr2', 2);
  });
  const report = (id: string, s: Omit<Parameters<typeof recordStatus>[1], 'mountedSha256'>) => recordStatus(id, { mountedSha256: null, ...s });

  it('offers the newest real release to a ROM board that is behind, with no request: target, cursor, clean state', async () => {
    await device('a1', 'rom', { firmwareVersion: '0.2.0+gr1', updateProtocol: 1 });
    expect((await offerRomFirmware('a1'))?.offer?.version).toBe('0.2.1+gr2');
    const d = await dev('a1');
    expect(d).toMatchObject({ desiredFirmwareVersion: '0.2.1+gr2', firmwareInstructionVersion: 1, desiredFirmwareSetByUserId: null });
    expect(await readFirmwareInstruction('a1')).toMatchObject({ version: '0.2.1+gr2', sequence: 2 });
    // A second report changes nothing: the cursor is not bumped again.
    expect((await offerRomFirmware('a1'))?.why).toBe('offered');
    expect((await dev('a1')).firmwareInstructionVersion).toBe(1);
  });

  it('the update runs, and the board reporting the version is done: nothing is offered again', async () => {
    await report('a1', { firmwareVersion: '0.2.0+gr1', firmwareUpdateState: 'downloading', firmwareInstructionAck: 1 });
    expect((await offerRomFirmware('a1'))?.offer).toBeNull();
    // The trial: the new version runs but is not kept ("applying"): still on its way.
    await report('a1', { firmwareVersion: '0.2.1+gr2', firmwareUpdateState: 'applying' });
    expect((await dev('a1')).desiredFirmwareVersion).toBe('0.2.1+gr2');
    await report('a1', { firmwareVersion: '0.2.1+gr2', firmwareUpdateState: null, firmwareUpdateError: null });
    expect((await dev('a1')).desiredFirmwareVersion).toBeNull();
    expect((await offerRomFirmware('a1'))?.why).toBe('current');
    expect((await dev('a1')).firmwareInstructionVersion).toBe(1);
  });

  it('a release that reverted is never offered again, across clean boots; the next release is', async () => {
    await device('a2', 'rom', { firmwareVersion: '0.2.0+gr1', updateProtocol: 1 });
    await offerRomFirmware('a2');
    await report('a2', { firmwareVersion: '0.2.0+gr1', firmwareUpdateState: 'failed', firmwareUpdateError: 'reverted: the new firmware did not confirm itself', firmwareInstructionAck: 1 });
    // A clean boot reports null: the failure stands while the target does (recordStatus failedStands).
    await report('a2', { firmwareVersion: '0.2.0+gr1', firmwareUpdateState: null, firmwareUpdateError: null });
    // ...never again, however long ago it was offered.
    await db().update(devices).set({ desiredFirmwareSetAt: new Date(Date.now() - 30 * 86_400_000) }).where(eq(devices.id, 'a2'));
    for (let i = 0; i < 3; i++) expect((await offerRomFirmware('a2'))?.why).toBe('failed_here');
    expect(await dev('a2')).toMatchObject({ firmwareUpdateState: 'failed', firmwareInstructionVersion: 1 });
    await release('rom', '0.2.2+gr3', 3);
    expect((await offerRomFirmware('a2'))?.offer?.version).toBe('0.2.2+gr3');
    expect(await dev('a2')).toMatchObject({ desiredFirmwareVersion: '0.2.2+gr3', firmwareUpdateState: null, firmwareInstructionVersion: 2 });
  });

  it('a download failure is offered again after an hour (a blob or network problem heals by itself)', async () => {
    await device('a8', 'rom', { firmwareVersion: '0.2.1+gr2', updateProtocol: 1 });
    expect((await offerRomFirmware('a8'))?.offer?.version).toBe('0.2.2+gr3');
    await report('a8', { firmwareVersion: '0.2.1+gr2', firmwareUpdateState: 'failed', firmwareUpdateError: 'download failed: HTTP 404', firmwareInstructionAck: 1 });
    expect((await offerRomFirmware('a8'))?.why).toBe('retry_later');
    expect((await dev('a8')).firmwareInstructionVersion).toBe(1);
    const t0 = (await dev('a8')).desiredFirmwareSetAt!;
    // An hour later the same release goes out again: a new cursor, the failure cleared.
    expect((await offerRomFirmware('a8', new Date(t0.getTime() + 60 * 60_000)))?.why).toBe('retry');
    expect(await dev('a8')).toMatchObject({
      desiredFirmwareVersion: '0.2.2+gr3', firmwareInstructionVersion: 2, firmwareUpdateState: null, firmwareUpdateError: null,
    });
    expect(await readFirmwareInstruction('a8')).toMatchObject({ version: '0.2.2+gr3' });
  });

  it("the board's own refusal of a release that failed on it holds it back even after a cancel", async () => {
    await device('a3', 'rom', { firmwareVersion: '0.2.0+gr1', updateProtocol: 1, firmwareUpdateState: 'failed', firmwareUpdateError: 'refused: release 0.2.2+gr3 failed on this board' });
    expect((await offerRomFirmware('a3'))?.why).toBe('failed_here');
    expect((await dev('a3')).desiredFirmwareVersion).toBeNull();
  });

  it('a TEST build is never offered by itself; a bench org may ask for it, and the release does not replace it', async () => {
    await release('rom', '0.2.3+gt4', 4, { notes: 'TEST build: bench' });
    await device('a4', 'rom', { orgId: 'org-bench', firmwareVersion: '0.2.2+gr3', updateProtocol: 1 });
    expect((await offerRomFirmware('a4'))?.why).toBe('current');
    expect((await dev('a4')).desiredFirmwareVersion).toBeNull();
    // Another org never sees it, so cannot ask for it.
    await device('a5', 'rom', { firmwareVersion: '0.2.2+gr3', updateProtocol: 1 });
    expect(await requestFirmwareUpdate('org-a', 'u', ['a5'], '0.2.3+gt4')).toEqual({ ok: false, kind: 'unknown_version' });
    expect(await requestFirmwareUpdate('org-bench', 'u', ['a4'], '0.2.3+gt4')).toEqual({ ok: true, count: 1 });
    expect((await offerRomFirmware('a4'))?.offer).toBeNull();
    expect((await dev('a4')).desiredFirmwareVersion).toBe('0.2.3+gt4');
    // Even on a board behind the real release, the TEST build asked for stands.
    await db().update(devices).set({ firmwareVersion: '0.2.0+gr1' }).where(eq(devices.id, 'a4'));
    expect((await offerRomFirmware('a4'))?.why).toBe('asked_newer');
    expect((await dev('a4')).desiredFirmwareVersion).toBe('0.2.3+gt4');
  });

  it('promoting the TEST build makes it the release every board is offered', async () => {
    const [t] = await db().select({ id: firmwareReleases.id }).from(firmwareReleases).where(eq(firmwareReleases.version, '0.2.3+gt4'));
    const res = await promote(new Request(`http://test/x`, { method: 'POST', headers: { 'content-type': 'application/json' }, body: JSON.stringify({ notes: 'Faster boot.' }) }),
      { params: Promise.resolve({ id: t.id }) });
    expect(res.status).toBe(200);
    expect((await offerRomFirmware('a5'))?.offer?.version).toBe('0.2.3+gt4');
  });

  it('never a floppy, never a board without updateProtocol, never mid-flash', async () => {
    await device('f9', 'floppy', { firmwareVersion: '1.0.0+g1', updateProtocol: 1 });
    expect(await offerRomFirmware('f9')).toBeNull();
    expect((await dev('f9')).firmwareInstructionVersion).toBe(0);
    await device('a6', 'rom', { firmwareVersion: '0.2.0+gr1' });
    expect((await offerRomFirmware('a6'))?.why).toBe('cannot_update');
    await device('a7', 'rom', { firmwareVersion: '0.2.0+gr1', updateProtocol: 1, desiredFirmwareVersion: '0.2.1+gr2', firmwareUpdateState: 'downloading' });
    expect((await offerRomFirmware('a7'))?.why).toBe('in_flight');
    expect((await dev('a7')).desiredFirmwareVersion).toBe('0.2.1+gr2');
  });
});

describe('import from GitHub: rom-X.Y.Z into its own line', () => {
  it('imports a signed rom release with its own sequence and blob path', async () => {
    const { publicKey, privateKey } = generateKeyPairSync('ed25519');
    const keyId = signingKeyId(publicKey);
    const keys = { [keyId]: Buffer.from(publicKey.export({ format: 'jwk' }).x!, 'base64url').toString('hex') };
    const version = '0.3.0+gabc0001';
    const bin = Buffer.from(`wifirom image ${version}`);
    const sha256 = createHash('sha256').update(bin).digest('hex');
    const sequence = 5;
    const signature = sign(null, Buffer.from(firmwareManifest({ version, sequence, sha256, sizeBytes: bin.length }), 'ascii'), privateKey).toString('base64');
    const plan = romGithubReleasePlan({ version, semver: '0.3.0', sequence, sha256, signature, signingKeyId: keyId, notes: 'Imported.', security: false });
    if (!plan.publish) throw new Error('no plan');
    const impl = (async (input: RequestInfo | URL) => {
      const u = String(input);
      if (u.includes('/releases?')) {
        return Response.json([{ tag_name: plan.tag, body: plan.body, draft: false, prerelease: false, assets: [
          { name: 'manifest.json', browser_download_url: 'https://dl.test/manifest.json' },
          { name: 'wifirom_main.bin', browser_download_url: 'https://dl.test/wifirom_main.bin' },
        ] }]);
      }
      if (u.endsWith('manifest.json')) return Response.json(plan.manifest);
      if (u.endsWith('wifirom_main.bin')) return new Response(new Uint8Array(bin));
      return new Response('nope', { status: 404 });
    }) as typeof fetch;
    const res = await runFirmwareImport({ repo: 'test/repo', fetchImpl: impl, keys, log: () => {} });
    expect(res.imported).toEqual([version]);
    const [row] = await db().select().from(firmwareReleases).where(eq(firmwareReleases.version, version));
    expect(row).toMatchObject({ product: 'rom', sequence: 5, blobPath: `firmware/rom/${version}.bin`, notes: 'Imported.' });
    // A second run knows it (per line) and downloads nothing.
    expect((await runFirmwareImport({ repo: 'test/repo', fetchImpl: impl, keys, log: () => {} })).imported).toEqual([]);
  });
});

// Review 2026-12-02 HIGH 2: the board keeps one installed sequence (fw_state.c) and refuses an offer at or below it
// (fw_verify.c); a WiFiFloppy becomes a combined board and back by its reports, so the two lines count one sequence.
describe('0068: the floppy and the combined board count one sequence', () => {
  it("a combo release may not take a floppy release's sequence; a rom release may", async () => {
    await expect(release('combo', '9.0.0+gcollide', 4)).rejects.toThrow();
    const top = (await db().select({ s: firmwareReleases.sequence }).from(firmwareReleases)).reduce((m, r) => Math.max(m, r.s), 0);
    const ok = await release('rom', '9.0.0+grfree', top + 100);
    await release('combo', '9.0.0+gcfree', top + 100);   // the rom line's number: another board, another space
    await db().delete(firmwareReleases).where(sql`${firmwareReleases.id} = ${ok} or ${firmwareReleases.version} = '9.0.0+gcfree'`);
  });
  it("readSpaceSequences reads the floppy's and combo's lines together, never wifirom's", async () => {
    await release('combo', '1.0.0+gcombo1', 40);
    const floppy = (await R.readSpaceSequences('floppy')).map((r) => r.sequence);
    const combo = (await R.readSpaceSequences('combo')).map((r) => r.sequence);
    expect(floppy.sort()).toEqual(combo.sort());
    expect(combo).toContain(40);
    expect(combo).toContain(4);   // the floppy's 7.7.7+gsame
    const rom = (await R.readSpaceSequences('rom')).map((r) => r.sequence);
    expect(rom).not.toContain(40);
  });
  it("publishRelease numbers a floppy release above the combo line's, and a combo one above the floppy's", async () => {
    const input = (product: Line, version: string) => ({
      product, version, semver: version.split('+')[0], sha256: 'c'.repeat(64), sizeBytes: 1, blobPath: `firmware/x/${version}.bin`,
      signature: 's', signingKeyId: 'k', notes: null, security: false, signatureFormat: 2,
    });
    const f = await R.publishRelease(input('floppy', '7.8.0+gf000001'), 'u-admin', 41);
    expect(f.sequence).toBe(41);
    const c = await R.publishRelease(input('combo', '1.0.1+gc000002'), 'u-admin', 42);
    expect(c.sequence).toBe(42);
    await expect(R.publishRelease(input('combo', '1.0.2+gc000003'), 'u-admin', 42)).rejects.toThrow(/sequence_moved/);
  });
});

// 2026-12-02: one combined line per board (migration 0071). A combined board reports its board; its line follows it
// (deviceProductSql, productOfDevice): the trial's image is never offered, served or asked for on a rev D, and the reverse.
describe('0071: a combined line per board', () => {
  it("combo-revd counts the floppy's one sequence too", async () => {
    await expect(release('combo-revd', '9.1.0+gcollide', 4)).rejects.toThrow();
    const space = (await R.readSpaceSequences('combo-revd')).map((r) => r.sequence).sort();
    expect(space).toEqual((await R.readSpaceSequences('floppy')).map((r) => r.sequence).sort());
  });
  it("the status's board moves the line: offer, download and request each the board's own image", async () => {
    const top = (await db().select({ s: firmwareReleases.sequence }).from(firmwareReleases)).reduce((m, r) => Math.max(m, r.s), 0);
    await release('combo', '2.0.0+gshared', top + 1, { bytes: Buffer.from('trial image') });
    await release('combo-revd', '2.0.0+gshared', top + 2, { bytes: Buffer.from('revd image') });
    await device('cb1', 'floppy', { updateProtocol: 2 });
    // a trial report: combo, board pim726
    await recordStatus('cb1', { mountedSha256: null, firmwareVersion: '1.0.0+gold', kind: 'combo', board: 'pim726' });
    expect(await dev('cb1')).toMatchObject({ kind: 'combo', board: 'pim726' });
    expect(Buffer.from(await (await get('cb1', '2.0.0+gshared')).arrayBuffer()).toString()).toBe('trial image');
    // rev D says so: its line is combo-revd; the person's earlier ask (the trial's) is dropped by the move
    await db().update(devices).set({ desiredFirmwareVersion: '2.0.0+gshared' }).where(eq(devices.id, 'cb1'));
    await recordStatus('cb1', { mountedSha256: null, firmwareVersion: '1.0.0+gold', kind: 'combo', board: 'revd' });
    expect(await dev('cb1')).toMatchObject({ kind: 'combo', board: 'revd', desiredFirmwareVersion: null });
    expect(Buffer.from(await (await get('cb1', '2.0.0+gshared')).arrayBuffer()).toString()).toBe('revd image');
    expect(await requestFirmwareUpdate('org-a', 'u', ['cb1'], '2.0.0+gshared')).toMatchObject({ ok: true });
    expect(await readFirmwareInstruction('cb1')).toMatchObject({ sha256: createHash('sha256').update('revd image').digest('hex') });
    // the same report again: no move, the ask stands
    await recordStatus('cb1', { mountedSha256: null, firmwareVersion: '1.0.0+gold', kind: 'combo', board: 'revd' });
    expect((await dev('cb1')).desiredFirmwareVersion).toBe('2.0.0+gshared');
    // a combined report without a board (firmware before it): no line to offer until it says -- no offer, no
    // download, a request refused (board_unknown); plain floppy firmware: no board
    await recordStatus('cb1', { mountedSha256: null, firmwareVersion: '1.0.0+gold', kind: 'combo' });
    expect(await dev('cb1')).toMatchObject({ kind: 'combo', board: null });
    await db().update(devices).set({ desiredFirmwareVersion: '2.0.0+gshared' }).where(eq(devices.id, 'cb1'));
    expect(await readFirmwareInstruction('cb1')).toBeNull();
    expect((await get('cb1', '2.0.0+gshared')).status).toBe(404);
    expect(await requestFirmwareUpdate('org-a', 'u', ['cb1'], '2.0.0+gshared')).toEqual({
      ok: false, kind: 'refused', refusals: [{ deviceId: 'cb1', name: 'Board cb1', reason: 'board_unknown' }] });
    // a board value this registry does not know: the same
    await db().update(devices).set({ board: 'revz' }).where(eq(devices.id, 'cb1'));
    expect(await readFirmwareInstruction('cb1')).toBeNull();
    expect((await get('cb1', '2.0.0+gshared')).status).toBe(404);
    await db().update(devices).set({ board: null, desiredFirmwareVersion: null }).where(eq(devices.id, 'cb1'));
    await recordStatus('cb1', { mountedSha256: null, firmwareVersion: '1.0.0+gold' });
    expect(await dev('cb1')).toMatchObject({ kind: 'floppy', board: null });
    expect((await get('cb1', '2.0.0+gshared')).status).toBe(404);
  });
  it('the admin distribution names the board line', async () => {
    await recordStatus('cb1', { mountedSha256: null, firmwareVersion: '2.0.0+gshared', kind: 'combo', board: 'revd' });
    const dist = await Q.adminFirmwareDistribution();
    expect(dist.find((r) => r.version === '2.0.0+gshared')).toMatchObject({ product: 'combo-revd' });
  });
});
