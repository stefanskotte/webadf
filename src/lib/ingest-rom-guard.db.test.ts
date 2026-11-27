import { describe, it, expect, beforeAll, afterAll, vi } from 'vitest';
import { Client } from 'pg';
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { createHash } from 'node:crypto';
import { and, eq } from 'drizzle-orm';

// Disk ingest must not hand out a Kickstart ROM by its (public) sha256: a sha named by any roms row is only ever
// registered as a disk by an org that already has it.
const base = process.env.TEST_DATABASE_URL!;
const DB = 'webadf_ingest_rom_guard_test';
const url = new URL(base);
url.pathname = `/${DB}`;
process.env.DATABASE_URL = url.toString();
const storageDir = mkdtempSync(join(tmpdir(), 'webadf-ingest-rom-guard-'));
process.env.STORAGE_DIR = storageDir;
process.env.BLOB_READ_WRITE_TOKEN = '';

vi.mock('next/server', () => ({ after: () => {} }));
vi.mock('@/lib/tosec-sweep', () => ({ sweep: async () => {} }));
let session = { orgId: 'org-b', userId: 'u', email: 'b@x.test' };
vi.mock('@/lib/session', () => ({ requireOrg: async () => session }));

async function admin(stmt: string) {
  const c = new Client({ connectionString: base });
  await c.connect();
  try { await c.query(stmt); } finally { await c.end(); }
}

const { getDb, closeDb } = await import('@/db');
const { migrate } = await import('drizzle-orm/node-postgres/migrator');
const { entitlements, disks } = await import('@/db/schema/catalog');
const { diskStore } = await import('@/lib/storage');
const { registerUploads } = await import('./ingest-complete');
const { registerRom } = await import('@/lib/rom/library');
const { makeTestRom } = await import('@/lib/rom/test-rom');
const { POST: check } = await import('@/app/api/ingest/check/route');

const WORDS = 'This is a Kickstart ROM: add it under ROM:';
const A = 'org-a';
const B = 'org-b';

const sha = (b: Uint8Array) => createHash('sha256').update(b).digest('hex');
const entitled = async (org: string, s: string) =>
  (await getDb().select().from(entitlements).where(and(eq(entitlements.orgId, org), eq(entitlements.sha256, s)))).length > 0;
type Res = { rejected: string[]; rejectedReasons: Record<string, string> };
const send = async (org: string, f: { sha256: string; sizeBytes: number; filename: string }[]) => {
  const res = await registerUploads(org, f);
  return { status: res.status, body: (await res.json()) as Res };
};
const checkAs = async (org: string, hashes: string[]) => {
  session = { orgId: org, userId: 'u', email: 'x@x.test' };
  const res = await check(new Request('http://x/api/ingest/check', { method: 'POST', body: JSON.stringify({ hashes }) }));
  return (await res.json()) as { known: string[]; missing: string[]; refused?: Record<string, string> };
};

describe('disk ingest and Kickstart ROM shas', () => {
  const rom = makeTestRom({ ver: 47, rev: 111, size: 524288 });
  const romSha = sha(rom);
  const diskBytes = new Uint8Array(1024).fill(7);
  const diskSha = sha(diskBytes);
  const disk = { sha256: diskSha, sizeBytes: 1024, filename: 'Plain (1991)(X).adf' };
  const asDisk = { sha256: romSha, sizeBytes: rom.length, filename: 'Kick.adf' };

  beforeAll(async () => {
    await admin(`drop database if exists ${DB} with (force)`);
    await admin(`create database ${DB}`);
    await migrate(getDb(), { migrationsFolder: 'drizzle' });
    await registerRom(A, 'u', { files: [{ name: 'k.rom', bytes: rom }], sourceName: 'k.rom' });
    await diskStore.put(diskSha, diskBytes);
    expect((await send(A, [disk])).status).toBe(200); // org A holds the ordinary disk too
  });
  afterAll(async () => {
    await closeDb();
    await admin(`drop database if exists ${DB} with (force)`);
    rmSync(storageDir, { recursive: true, force: true });
  });

  it('refuses another org registering a ROM sha as a disk, and grants nothing', async () => {
    const r = await send(B, [asDisk]);
    expect(r.status).toBe(409);
    expect(r.body.rejected).toEqual([romSha]);
    expect(r.body.rejectedReasons[romSha]).toBe(WORDS);
    expect(await entitled(B, romSha)).toBe(false);
    expect(await diskStore.stat(romSha)).not.toBeNull(); // org A's bytes are untouched
  });

  it('refuses it inside a mixed batch and still registers the ordinary disk', async () => {
    const r = await send(B, [asDisk, disk]);
    expect(r.status).toBe(200);
    expect(r.body.rejected).toEqual([romSha]);
    expect(await entitled(B, diskSha)).toBe(true);
    expect(await entitled(B, romSha)).toBe(false);
  });

  it('leaves the org that holds the ROM alone', async () => {
    const r = await send(A, [asDisk]);
    expect(r.status).toBe(200);
    expect(r.body.rejected).toEqual([]);
    expect((await getDb().select().from(disks).where(and(eq(disks.orgId, A), eq(disks.sha256, romSha)))).length).toBe(1);
  });

  it('still dedupes an ordinary disk hash-only across orgs', async () => {
    const r = await send('org-c', [disk]);
    expect(r.status).toBe(200);
    expect(await entitled('org-c', diskSha)).toBe(true);
  });

  it('check does not call a ROM sha known to an org without it', async () => {
    const b = await checkAs(B, [romSha, diskSha]);
    expect(b.known).toEqual([diskSha]);
    expect(b.missing).toEqual([romSha]);
    expect(b.refused).toEqual({ [romSha]: WORDS });
    const a = await checkAs(A, [romSha]);
    expect(a.known).toEqual([romSha]);
    expect(a.refused ?? {}).toEqual({});
  });
});
