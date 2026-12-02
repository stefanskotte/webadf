import { describe, expect, it } from 'vitest';
import { linkClockWords, linkStatusWord, romLinkDetails } from './link-details';
import type { RomState } from './state';

const base: RomState = { bus: 16, adapters: ['ok'], free: 0, running: -1, default: -1, images: [], jobAck: 0, job: null };

describe('ROM link details', () => {
  it('words the link statuses as the console does, and an unknown code by number', () => {
    expect(linkStatusWord(0)).toBe('ok');
    expect(linkStatusWord(101)).toBe('no answer');
    expect(linkStatusWord(104)).toBe('banner or boot menu up');
    expect(linkStatusWord(55)).toBe('status 55');
    expect(linkStatusWord(undefined)).toBe('not asked');
  });
  it('words the clock: fast, slow, fell back', () => {
    expect(linkClockWords(4_000_000, false)).toBe('4.0 MHz (fast)');
    expect(linkClockWords(1_000_000, true)).toMatch(/^1\.0 MHz \(fell back/);
    expect(linkClockWords(1_000_000, false)).toMatch(/^1\.0 MHz \(slow/);
    expect(linkClockWords(0, false)).toBe('not set');
  });
  it('is empty for a board that sends no diag', () => {
    expect(romLinkDetails(null)).toEqual([]);
    expect(romLinkDetails(base)).toEqual([]);
  });
  it('lists each port (a port not fitted says so), its firmware, then romnet', () => {
    const st: RomState = {
      ...base, adapterFw: ['0.3.0'], adapterFwState: ['current'],
      diag: {
        ports: [{ fit: true, pw: true, hello: 0, list: 0, miss: 0, sck: 4000000, fb: false, reads: 12345, late: 2, sw: 3 }, { fit: false }],
        rn: { on: true, open: true, port: 'A', polls: 10, up: 1, down: 2, drop: 0, refused: 0, err: 0, natOut: 5, natIn: 6, natDrop: 0, live: 2 },
      },
    };
    const g = romLinkDetails(st);
    expect(g.map((x) => x.title)).toEqual(['Port A', 'Port B', 'romnet']);
    const a = Object.fromEntries(g[0].rows.map((r) => [r.testId, r.value]));
    expect(a['rom-diag-a-answers']).toBe('ok / ok');
    expect(a['rom-diag-a-clock']).toBe('4.0 MHz (fast)');
    expect(a['rom-diag-a-bus']).toBe('12,345 reads, 2 late, 3 ROM switches');
    expect(a['rom-diag-a-fw']).toBe('0.3.0');
    expect(a['rom-diag-a-fwstate']).toBe('current');
    expect(g[1].rows[0].value).toBe('Not fitted on this board');
    const rn = Object.fromEntries(g[2].rows.map((r) => [r.testId, r.value]));
    expect(rn['rom-diag-rn-link']).toMatch(/^On, adapter A: the Amiga.s driver is talking/);
    expect(rn['rom-diag-rn-nat']).toBe('5 out, 6 in, 0 dropped, 2 live');
  });
  it('an unpowered port: no bus counters, no firmware line', () => {
    const st: RomState = { ...base, diag: { ports: [{ fit: true, pw: false, hello: 100, list: 100, miss: 0, sck: 1000000, fb: false }] } };
    const ids = romLinkDetails(st)[0].rows.map((r) => r.testId);
    expect(ids).not.toContain('rom-diag-a-bus');
    expect(ids).not.toContain('rom-diag-a-fw');
    expect(romLinkDetails(st)[0].rows[1].value).toBe('not powered / not powered');
  });
});
