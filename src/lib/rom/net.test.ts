// romnet from the web app (2026-12-02, src/lib/rom/net.ts): the control's value, the pending rule, the status words, and
// the store's one conditional UPDATE.
import { beforeEach, describe, expect, it, vi } from 'vitest';
import { PgDialect } from 'drizzle-orm/pg-core';
import type { SQL } from 'drizzle-orm';
import { romNetCapable, romNetPending, romNetPortValue, romNetStatus, romNetTwoPorts, romNetValue } from './net';
import type { RomState } from './state';

const base: RomState = { bus: 16, adapters: ['ok'], free: 0, running: -1, default: -1, images: [], jobAck: 0, job: null };
const withNet = (net: RomState['net']): RomState => ({ ...base, net });

describe('romnet switch rules', () => {
  it('is offered only to a board that reports net', () => {
    expect(romNetCapable({ romState: null })).toBe(false);
    expect(romNetCapable({ romState: base })).toBe(false);
    expect(romNetCapable({ romState: withNet({ on: true, port: 'A', ack: 0, live: true }) })).toBe(true);
  });
  it('starts from the board\'s own switch until a save here, then from the save', () => {
    const st = withNet({ on: true, port: 'A', ack: 0, live: true });
    expect(romNetValue({ romNet: false, romNetVersion: 0, romState: st })).toBe(true);
    expect(romNetValue({ romNet: false, romNetVersion: 2, romState: st })).toBe(false);
    expect(romNetValue({ romNet: false, romNetVersion: 0, romState: null })).toBe(false);
  });
  it('the port: the save here, else the board\'s; a choice only with two fitted ports', () => {
    const st = withNet({ on: true, port: 'B', ack: 0, live: true });
    expect(romNetPortValue({ romNet: true, romNetVersion: 0, romNetPort: 'A', romState: st })).toBe('B');
    expect(romNetPortValue({ romNet: true, romNetVersion: 2, romNetPort: 'A', romState: st })).toBe('A');
    expect(romNetTwoPorts({ romState: st })).toBe(false);
    expect(romNetTwoPorts({ romState: { ...st, diag: { ports: [{ fit: true }, { fit: false }] } } })).toBe(false);
    expect(romNetTwoPorts({ romState: { ...st, diag: { ports: [{ fit: true }, { fit: true }] } } })).toBe(true);
  });
  it('is pending until the board reports the saved cursor as its ack', () => {
    expect(romNetPending({ romNet: true, romNetVersion: 0, romState: withNet({ on: true, port: 'A', ack: 0, live: true }) })).toBe(false);
    expect(romNetPending({ romNet: true, romNetVersion: 3, romState: withNet({ on: false, port: 'A', ack: 2, live: false }) })).toBe(true);
    expect(romNetPending({ romNet: true, romNetVersion: 3, romState: withNet({ on: true, port: 'A', ack: 3, live: true }) })).toBe(false);
    expect(romNetPending({ romNet: true, romNetVersion: 3, romState: base })).toBe(true);
  });
  it('says what the board does now, both values', () => {
    expect(romNetStatus({ romState: null })).toBe('Not reported yet');
    expect(romNetStatus({ romState: withNet({ on: false, port: 'A', ack: 1, live: false }) })).toBe('Off');
    expect(romNetStatus({ romState: withNet({ on: true, port: 'B', ack: 1, live: true }) })).toMatch(/through adapter B/);
    expect(romNetStatus({ romState: withNet({ on: true, port: 'A', ack: 1, live: false }) })).toMatch(/^On, waiting for adapter A/);
  });
});

let updates: unknown[][] = [];
let selects: unknown[][] = [];
const sets: Record<string, unknown>[] = [];
const wheres: unknown[] = [];
function chain(result: () => unknown) {
  const c: Record<string, unknown> = {};
  c.from = () => c;
  c.where = (w: unknown) => { wheres.push(w); return c; };
  c.set = (s: Record<string, unknown>) => { sets.push(s); return c; };
  c.limit = () => Promise.resolve(result());
  c.returning = () => Promise.resolve(result());
  return c;
}
const fakeDb = { select: () => chain(() => selects.shift() ?? []), update: () => chain(() => updates.shift() ?? []) };
vi.mock('@/db', () => ({ getDb: () => fakeDb }));
const { saveRomNet } = await import('./net-store');
const render = (v: unknown) => new PgDialect().sqlToQuery(v as SQL);

beforeEach(() => { updates = []; selects = []; sets.length = 0; wheres.length = 0; });

describe('saveRomNet', () => {
  it('stores the switch and moves the cursor, only on a ROM-hosting board of this org', async () => {
    updates = [[{ version: 5 }]];
    expect(await saveRomNet('org-1', 'dev-1', true)).toEqual({ version: 5 });
    expect(sets[0].romNet).toBe(true);
    expect('romNetPort' in sets[0]).toBe(false);   // no port named: the saved one stays
    expect(render(sets[0].romNetVersion).sql).toContain('"rom_net_version" + 1');
    const w = render(wheres[0]);
    expect(w.sql).toContain('"kind" in');
    expect(w.params).toEqual(expect.arrayContaining(['dev-1', 'org-1', 'rom', 'combo']));
  });
  it('stores a port named with the switch', async () => {
    updates = [[{ version: 6 }]];
    await saveRomNet('org-1', 'dev-1', true, 'B');
    expect(sets[0].romNetPort).toBe('B');
  });
  it('says not_capable for a floppy board, not_found for none', async () => {
    updates = [[]]; selects = [[{ kind: 'floppy' }]];
    expect(await saveRomNet('org-1', 'dev-1', false)).toBe('not_capable');
    updates = [[]]; selects = [[]];
    expect(await saveRomNet('org-1', 'dev-x', false)).toBe('not_found');
  });
});
