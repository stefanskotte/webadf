// 0064_rom_bus_confirmed on a database that has ROMs already: the library as it was before (up to 0063), then 0064 on
// top. An official Kickstart's row gets its bus and is confirmed; every other row keeps its guessed bus, unconfirmed.
import { describe, it, expect, beforeAll, afterAll } from 'vitest';
import { cpSync, mkdtempSync, readFileSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { tmpdir } from 'node:os';
import { Client } from 'pg';

const base = process.env.TEST_DATABASE_URL!;
const DB = 'webadf_rom_bus_confirmed_test';
const url = new URL(base); url.pathname = `/${DB}`; process.env.DATABASE_URL = url.toString();
async function admin(stmt: string) { const c = new Client({ connectionString: base }); await c.connect(); try { await c.query(stmt); } finally { await c.end(); } }

const { getDb, closeDb } = await import('@/db');
const { migrate } = await import('drizzle-orm/node-postgres/migrator');
const { sql } = await import('drizzle-orm');
const { KNOWN_ROMS } = await import('./known-roms');

/** The migrations folder as it was before 0064: the journal cut at 0063. */
function before0064(): string {
  const dir = mkdtempSync(join(tmpdir(), 'webadf-mig-'));
  cpSync('drizzle', dir, { recursive: true });
  const jp = join(dir, 'meta', '_journal.json');
  const j = JSON.parse(readFileSync(jp, 'utf8')) as { entries: { idx: number; tag: string }[] };
  expect(j.entries.some((e) => e.tag === '0064_rom_bus_confirmed')).toBe(true);
  j.entries = j.entries.filter((e) => e.idx < 64);
  writeFileSync(jp, JSON.stringify(j));
  return dir;
}

const k32 = Object.entries(KNOWN_ROMS).find(([, v]) => v.bus === 32)![0];   // an official 32-bit Kickstart
const k16 = Object.entries(KNOWN_ROMS).find(([, v]) => v.bus === 16)![0];

beforeAll(async () => {
  await admin(`drop database if exists ${DB} with (force)`);
  await admin(`create database ${DB}`);
  await migrate(getDb(), { migrationsFolder: before0064() });
  const db = getDb();
  const rows: [string, string, number][] = [
    // id, crc32, bus as stored before (unknown ROMs defaulted to 16: a 32-bit Kickstart could sit there as 16)
    ['wrong32', k32, 16], ['right32', k32, 32], ['k16', k16, 32], ['own16', '0badf00d', 16], ['own32', '12345678', 32],
  ];
  for (const [n, [id, crc, bus]] of rows.entries()) {
    const sha = String(n + 1).repeat(64);
    await db.execute(sql`insert into blobs (sha256, size_bytes, gzip_size_bytes, storage_key) values (${sha}, 524288, 1, ${sha})`);
    await db.execute(sql`insert into roms (id, org_id, sha256, name, kind, size, bus, crc32) values (${id}, 'o1', ${sha}, ${id}, 'kickstart', 524288, ${bus}, ${crc})`);
  }
  await migrate(db, { migrationsFolder: 'drizzle' });
});
afterAll(async () => { await closeDb(); await admin(`drop database if exists ${DB} with (force)`); });

describe('0064_rom_bus_confirmed backfill', () => {
  it('confirms official Kickstarts with the list\'s bus and leaves the rest as they were, unconfirmed', async () => {
    const r = await getDb().execute(sql`select id, bus, bus_confirmed from roms order by id`);
    const by = Object.fromEntries((r.rows as { id: string; bus: number; bus_confirmed: boolean }[]).map((x) => [x.id, [x.bus, x.bus_confirmed]]));
    expect(by).toEqual({
      wrong32: [32, true], right32: [32, true], k16: [16, true],
      own16: [16, false], own32: [32, false],
    });
  });
  it('a row added after it defaults to unconfirmed', async () => {
    const sha = 'f'.repeat(64);
    await getDb().execute(sql`insert into blobs (sha256, size_bytes, gzip_size_bytes, storage_key) values (${sha}, 524288, 1, ${sha})`);
    await getDb().execute(sql`insert into roms (id, org_id, sha256, name, kind, size, bus, crc32) values ('later', 'o1', ${sha}, 'later', 'kickstart', 524288, 16, 'abcdef01')`);
    const r = await getDb().execute(sql`select bus_confirmed from roms where id = 'later'`);
    expect((r.rows[0] as { bus_confirmed: boolean }).bus_confirmed).toBe(false);
  });
});
