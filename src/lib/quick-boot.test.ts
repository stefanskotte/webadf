import { describe, it, expect } from 'vitest';
import { parseQuickBoot, quickBootCapable, quickBootMounted, quickBootRow, type QuickBootView } from './quick-boot';

const Q = 'ab'.repeat(32);
const p = (qs: string) => parseQuickBoot(new URLSearchParams(qs));

describe('parseQuickBoot (THE CONTRACT: qb, qbAck, qbOn, qbT)', () => {
  it('absent qb: no quick boot firmware', () => {
    expect(p('since=1&qbAck=3&qbOn=1')).toBeNull();
  });
  it('qb=0 is an empty slot; a lowercase sha256 is what the slot holds', () => {
    expect(p('qb=0&qbAck=0')).toEqual({ slot: '', ack: 0, on: false, timing: null });
    expect(p(`qb=${Q}&qbAck=12&qbOn=1&qbT=812.1430`)).toEqual({ slot: Q, ack: 12, on: true, timing: '812.1430' });
  });
  it('a malformed qb is ignored whole, never guessed', () => {
    for (const bad of [Q.toUpperCase(), Q.slice(1), `${Q}0`, '00', '1', '', 'null']) expect(p(`qb=${bad}`)).toBeNull();
  });
  it('a missing or malformed qbAck is absent (never woken), not 0', () => {
    expect(p('qb=0')?.ack).toBeNull();
    for (const bad of ['', '-1', '1a', '1.5', ' 1', '99999999999']) expect(p(`qb=0&qbAck=${encodeURIComponent(bad)}`)?.ack).toBeNull();
    expect(p('qb=0&qbAck=2147483647')?.ack).toBe(2147483647);
  });
  it('qbOn only as 1; qbT only with qbOn and as <digits>.<digits>', () => {
    expect(p('qb=0&qbOn=true')?.on).toBe(false);
    expect(p(`qb=${Q}&qbT=1.2`)?.timing).toBeNull();
    expect(p(`qb=${Q}&qbOn=1&qbT=812`)?.timing).toBeNull();
    expect(p(`qb=${Q}&qbOn=1&qbT=812.0`)?.timing).toBe('812.0');
    expect(p(`qb=${Q}&qbOn=1&qbT=a.b`)?.timing).toBeNull();
  });
});

const view = (over: Partial<QuickBootView> = {}): QuickBootView => ({
  quickBootReported: '', quickBootOn: false, quickBootSha256: null, quickBootDiskId: null, quickBootTitle: null,
  quickBootDiskNo: null, quickBootBootSha256: null, quickBootNewer: false, desiredSha256: null, ...over,
});

describe('the card', () => {
  it('capable once the board has said what its slot holds', () => {
    expect(quickBootCapable(view({ quickBootReported: null }))).toBe(false);
    expect(quickBootCapable(view({ quickBootReported: '' }))).toBe(true);
  });
  it('the row: empty, saving until the board names the disk, then stored; a newer version', () => {
    expect(quickBootRow(view())).toEqual({ kind: 'empty' });
    const set = view({ quickBootSha256: Q, quickBootTitle: 'ATK', quickBootDiskNo: 1 });
    expect(quickBootRow(set)).toEqual({ kind: 'set', title: 'ATK · disk 1', state: 'saving', stateText: 'Saving to board…', newer: false });
    expect(quickBootRow({ ...set, quickBootReported: Q, quickBootNewer: true }))
      .toEqual({ kind: 'set', title: 'ATK · disk 1', state: 'stored', stateText: 'Stored on board', newer: true });
  });
  it('DF0 is "from quick boot" only while the board used the slot AND DF0 is asked for the sha it loaded at the boot', () => {
    expect(quickBootMounted(view({ quickBootOn: true, quickBootBootSha256: Q, desiredSha256: Q }))).toBe(true);
    expect(quickBootMounted(view({ quickBootOn: false, quickBootBootSha256: Q, desiredSha256: Q }))).toBe(false);
    expect(quickBootMounted(view({ quickBootOn: true, quickBootBootSha256: Q, desiredSha256: 'c'.repeat(64) }))).toBe(false);
    expect(quickBootMounted(view({ quickBootOn: true, quickBootBootSha256: null, desiredSha256: null }))).toBe(false);
    // An Update (or a Remove) during the session moves the pin, not what the board loaded and still write-protects.
    expect(quickBootMounted(view({ quickBootOn: true, quickBootSha256: 'c'.repeat(64), quickBootBootSha256: Q, desiredSha256: Q })))
      .toBe(true);
    expect(quickBootMounted(view({ quickBootOn: true, quickBootSha256: null, quickBootBootSha256: Q, desiredSha256: Q }))).toBe(true);
  });
});
