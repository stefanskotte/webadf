import { describe, it, expect, beforeAll, afterAll } from 'vitest';
import { Client } from 'pg';

const base = process.env.TEST_DATABASE_URL!;
const DB = 'webadf_amiga_link_test';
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
const { devices } = await import('@/db/schema/devices');
const L = await import('./amiga-link');
const { listSendTargets } = await import('./send-targets');
const { recordStatus } = await import('./mount');

const NOW = Date.now();
async function board(id: string, orgId: string, extra: Partial<typeof devices.$inferInsert> = {}) {
  await getDb().insert(devices).values({ id, orgId, name: id, tokenHash: `h-${id}`, lastSeenAt: new Date(NOW - 1000),
    sendRx: 'c', sendRxAt: new Date(NOW - 1000), ...extra });
}
const row = async (id: string) => (await getDb().select().from(devices).where(eq(devices.id, id)))[0];

// romnet spec phase 5, rule 2: one Amiga, a WiFiFloppy and a wifirom, linked by the person.
describe('one Amiga, two boards', () => {
  beforeAll(async () => {
    await admin(`drop database if exists ${DB} with (force)`);
    await admin(`create database ${DB}`);
    await migrate(getDb(), { migrationsFolder: 'drizzle' });
    await board('flo', 'org-a', { name: 'A500 floppy', firmwareVersion: '1.23.1+gabc' });
    await board('rom', 'org-a', { name: 'wifirom', kind: 'rom', firmwareVersion: '0.2.2+g922269c' });
    await board('flo2', 'org-a', { name: 'Other floppy', firmwareVersion: '1.23.1+gabc' });
    await board('theirs', 'org-b', { name: 'Theirs', firmwareVersion: '1.23.1+gabc' });
  });
  afterAll(async () => { await closeDb(); await admin(`drop database if exists ${DB} with (force)`); });

  it('linking needs one wifirom and one floppy of this org', async () => {
    expect(await L.linkBoards(getDb(), 'org-a', 'flo', 'rom', 'auto')).toBe(false);    // the floppy as the rom
    expect(await L.linkBoards(getDb(), 'org-a', 'rom', 'theirs', 'auto')).toBe(false); // another org's
    expect(await L.linkBoards(getDb(), 'org-b', 'rom', 'flo', 'auto')).toBe(false);    // not this org's rom
    expect((await row('rom')).sameAmigaAs).toBeNull();
  });

  it('linked: one target for the Amiga, the wifirom by default, saying the floppy stands by; the floppy stands back', async () => {
    const v = (await row('flo')).sendVersion;
    expect(await L.linkBoards(getDb(), 'org-a', 'rom', 'flo', 'auto')).toBe(true);
    expect((await row('flo')).sameAmigaAs).toBe('rom');
    expect((await row('rom')).sameAmigaAs).toBe('flo');
    expect((await row('flo')).sendVersion).toBe(v + 1);   // its poll carries the news
    const ts = await listSendTargets(getDb(), 'org-a', NOW);
    expect(ts.map((t) => t.id).sort()).toEqual(['flo2', 'rom']);
    expect(ts.find((t) => t.id === 'rom')!.linkNote).toBe('A500 floppy standing by');
    expect((await L.standbyOf(getDb(), 'flo', NOW)).standby).toBe(true);
    expect((await L.standbyOf(getDb(), 'rom', NOW)).standby).toBe(false);
    expect((await L.standbyOf(getDb(), 'flo2', NOW)).standby).toBe(false);
  });

  it('the person prefers the floppy: it serves, the wifirom stands back', async () => {
    expect(await L.linkBoards(getDb(), 'org-a', 'rom', 'flo', 'floppy')).toBe(true);
    const ts = await listSendTargets(getDb(), 'org-a', NOW);
    expect(ts.map((t) => t.id).sort()).toEqual(['flo', 'flo2']);
    expect(ts.find((t) => t.id === 'flo')!.linkNote).toBe('wifirom standing by');
    expect((await L.standbyOf(getDb(), 'rom', NOW)).standby).toBe(true);
  });

  it('the preferred board offline: the other serves', async () => {
    await getDb().update(devices).set({ lastSeenAt: new Date(NOW - 86_400_000) }).where(eq(devices.id, 'flo'));
    expect((await L.standbyOf(getDb(), 'rom', NOW)).standby).toBe(false);
    expect((await listSendTargets(getDb(), 'org-a', NOW)).map((t) => t.id).sort()).toEqual(['flo2', 'rom']);
    await getDb().update(devices).set({ lastSeenAt: new Date(NOW - 1000) }).where(eq(devices.id, 'flo'));
  });

  it('relinking to another floppy lets the first go; unlinking makes two boards again', async () => {
    expect(await L.linkBoards(getDb(), 'org-a', 'rom', 'flo2', 'auto')).toBe(true);
    expect((await row('flo')).sameAmigaAs).toBeNull();
    expect((await row('flo2')).sameAmigaAs).toBe('rom');
    expect(await L.linkBoards(getDb(), 'org-a', 'rom', null, 'auto')).toBe(true);
    expect((await row('rom')).sameAmigaAs).toBeNull();
    expect((await row('flo2')).sameAmigaAs).toBeNull();
    expect((await listSendTargets(getDb(), 'org-a', NOW)).map((t) => t.id).sort()).toEqual(['flo', 'flo2', 'rom']);
  });

  // Review 2026-12-02 MEDIUM 4: a linked floppy that boots the combined firmware is one Amiga's both boards by itself.
  it('a linked floppy that becomes combo lets go of the link on both sides; the wifirom serves alone', async () => {
    expect(await L.linkBoards(getDb(), 'org-a', 'rom', 'flo', 'floppy')).toBe(true);
    await getDb().update(devices).set({ desiredFirmwareVersion: '1.26.0+gabc', desiredFirmwareSetAt: new Date() })
      .where(eq(devices.id, 'flo'));
    const romV = (await row('rom')).sendVersion, floV = (await row('flo')).sendVersion;
    expect(await recordStatus('flo', { mountedSha256: null, firmwareVersion: '1.26.0+gcombo', kind: 'combo' }))
      .toEqual({ kind: 'combo' });
    const f = await row('flo'), r = await row('rom');
    expect([f.kind, f.sameAmigaAs, f.linkPrefer, f.sendVersion]).toEqual(['combo', null, 'auto', floV + 1]);
    expect([r.sameAmigaAs, r.linkPrefer, r.sendVersion]).toEqual([null, 'auto', romV + 1]);
    // LOW 9a: the floppy release it was asked to run is not the combo line's
    expect([f.desiredFirmwareVersion, f.desiredFirmwareSetAt]).toEqual([null, null]);
    expect((await L.standbyOf(getDb(), 'rom', NOW)).standby).toBe(false);
    expect((await listSendTargets(getDb(), 'org-a', NOW)).map((t) => t.id).sort()).toEqual(['flo', 'flo2', 'rom']);
    // the next combo report moves nothing more
    await recordStatus('flo', { mountedSha256: null, firmwareVersion: '1.26.0+gcombo', kind: 'combo' });
    expect([(await row('flo')).sendVersion, (await row('rom')).sendVersion]).toEqual([floV + 1, romV + 1]);
    // and it can't be linked again while combo
    expect(await L.linkBoards(getDb(), 'org-a', 'rom', 'flo', 'auto')).toBe(false);
  });
});
