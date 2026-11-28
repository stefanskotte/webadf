import { describe, it, expect } from 'vitest';
import {
  buildMenuArgs, clampText, libraryMenuRoms, menuName, normaliseMenu, transliterate, validCountdown, DEFAULT_MENU, menuKey, type RomMenuConfig,
} from './menu-config';
import { romJobArgsSchemas } from './job-wire';
import type { RomState } from './state';
import type { RomRow } from './types';

const img = (crc: string, size: 262144 | 524288 = 524288, ver: number | null = 40, rev: number | null = 63) => ({ crc, size, ver, rev });
const st = (over: Partial<RomState> = {}): RomState => ({
  bus: 16, adapters: ['ok'], free: 1e6, running: 0, default: 0,
  images: [img('aaaaaaaa'), img('bbbbbbbb', 262144, 37, 175), img('cccccccc', 524288, null, null)], jobAck: 0, job: null, ...over,
});
const lib: RomRow[] = [{
  id: 'a', name: 'My Kickstart', detectedName: null, kind: 'kickstart', ver: 40, rev: 63, size: 524288, bus: 16, busConfirmed: true, crc32: 'aaaaaaaa',
  sha256: 'a'.repeat(64), createdAt: '2026-11-01T00:00:00Z',
}];

describe('menuName', () => {
  it('keeps names that fit', () => {
    expect(menuName('Kickstart 3.1 (A500/A600/A2000)')).toBe('Kickstart 3.1 (A500/A600/A2000)');
  });
  it('makes a dump file name fit: no year or publisher, "vX rev Y" as "X (Y)"', () => {
    expect(menuName('Kickstart v2.05 rev 37.300 (1991)(Commodore)(A600HD)')).toBe('Kickstart 2.05 (37.300) (A600HD)');
    expect(menuName('Kickstart v3.1 rev 40.63 (1993)(Commodore)(A500-A600-A2000)[!].rom')).toBe('Kickstart 3.1 (40.63)');
  });
  it('drops trailing tags, then cuts at a word, never mid-word', () => {
    expect(menuName('My very own Kickstart build (experimental)')).toBe('My very own Kickstart build');
    expect(menuName('Kickstart with a really rather long description')).toBe('Kickstart with a really rather');
    expect(menuName('x'.repeat(40))).toBe('x'.repeat(32));
    for (const n of ['a '.repeat(30), 'Ünïcödé ✓ '.repeat(5)]) expect([...menuName(n)].length).toBeLessThanOrEqual(32);
  });
});

describe('transliterate', () => {
  it('keeps ASCII and Latin-1, replaces the rest with ? (one per character)', () => {
    expect(transliterate('Größe ✓')).toBe('Größe ?');
    expect(transliterate('a\tb\u0080c\u009fd e')).toBe('a?b?c?d e');
    expect(transliterate('😀x')).toBe('?x');
    expect(transliterate('ÿ~ ')).toBe('ÿ~ ');
  });
  it('clamps after transliterating, by character', () => {
    expect(clampText('é'.repeat(40), 32)).toBe('é'.repeat(32));
    expect(clampText('😀'.repeat(40), 24)).toBe('?'.repeat(24));
  });
});

describe('buildMenuArgs', () => {
  it('sends a name for every ROM on the board: the custom name, else the name the card shows', () => {
    const cfg: RomMenuConfig = { ...DEFAULT_MENU, items: { [menuKey(img('bbbbbbbb', 262144)) ]: { name: 'Workbench 1.3', note: 'A500' } } };
    const a = buildMenuArgs(st(), lib, cfg);
    expect(a.i.map((x) => x.n)).toEqual(['My Kickstart', 'Workbench 1.3', 'Unknown ROM (cccccccc)']);
    expect(a.i[1]).toEqual({ c: 'bbbbbbbb', s: 262144, n: 'Workbench 1.3', o: 'A500', h: 0 });
    expect(a.i[0]).toEqual({ c: 'aaaaaaaa', s: 524288, n: 'My Kickstart', o: '', h: 0 });
  });
  it('defaults: title wifirom, countdown 10, start-up the right mouse button', () => {
    expect(buildMenuArgs(st(), lib, null)).toMatchObject({ t: 'wifirom', c: 10, k: 1 });
    expect(buildMenuArgs(st(), lib, { ...DEFAULT_MENU, title: '   ' }).t).toBe('wifirom');
  });
  it('transliterates and clamps title, names and notes', () => {
    const cfg = { ...DEFAULT_MENU, title: 'T'.repeat(40),
      items: { [menuKey(img('aaaaaaaa'))]: { name: 'Größe ✓' + 'x'.repeat(40), note: 'n'.repeat(40) } } };
    const a = buildMenuArgs(st(), lib, cfg);
    expect(a.t).toBe('T'.repeat(32));
    expect(a.i[0].n).toBe(('Größe ?' + 'x'.repeat(40)).slice(0, 32));
    expect(a.i[0].o).toBe('n'.repeat(24));
    expect(buildMenuArgs(st(), lib, { ...DEFAULT_MENU, items: { [menuKey(img('aaaaaaaa'))]: { name: 'Größe ✓' } } }).i[0].n).toBe('Größe ?');
  });
  it('never hides the default; hides another', () => {
    const items = { [menuKey(img('aaaaaaaa'))]: { hidden: true }, [menuKey(img('bbbbbbbb', 262144))]: { hidden: true } };
    const a = buildMenuArgs(st(), lib, { ...DEFAULT_MENU, items });
    expect(a.i.map((x) => x.h)).toEqual([0, 1, 0]);
  });
  it('ignores settings for ROMs that are not on the board', () => {
    expect(buildMenuArgs(st(), lib, { ...DEFAULT_MENU, items: { 'dddddddd:262144': { name: 'gone' } } }).i).toHaveLength(3);
  });
  it('produces what the job schema takes', () => {
    expect(romJobArgsSchemas.menu.safeParse(buildMenuArgs(st(), lib, null)).success).toBe(true);
  });
});

describe('buildMenuArgs: ROM: library items (boot menu fetch, 2026-11-28)', () => {
  const row = (crc: string, over: Partial<RomRow> = {}): RomRow => ({
    id: crc, name: `Kickstart ${crc}`, detectedName: null, kind: 'kickstart', ver: 40, rev: 63, size: 524288, bus: 16, busConfirmed: true, crc32: crc,
    sha256: crc.padEnd(64, '0'), createdAt: '2026-11-01T00:00:00Z', ...over,
  });
  it('lists the library ROMs for the board\'s bus that are not on it, after the board\'s, in the library\'s order', () => {
    const library = [row('aaaaaaaa'), row('11111111', { name: 'Kickstart v3.2 rev 47.96 (2020)(Hyperion)(A500).rom' }),
      row('22222222', { bus: 32, name: 'A1200 32-bit' }), row('33333333', { size: 262144, name: '1.3' }),
      row('bbbbbbbb', { size: 524288, name: 'same crc, other size' })];
    const a = buildMenuArgs(st(), library, null);
    expect(a.i.slice(0, 3).every((x) => x.l === undefined)).toBe(true);
    expect(a.i.slice(3)).toEqual([
      { c: '11111111', s: 524288, n: 'Kickstart 3.2 (47.96) (A500)', o: '', h: 0, l: 1 },
      { c: '33333333', s: 262144, n: '1.3', o: '', h: 0, l: 1 },
      { c: 'bbbbbbbb', s: 524288, n: 'same crc, other size', o: '', h: 0, l: 1 },
    ]);
    expect(romJobArgsSchemas.menu.safeParse(a).success).toBe(true);
  });
  it('never lists one already on the board (crc + size), nor one twice', () => {
    const a = buildMenuArgs(st(), [row('aaaaaaaa'), row('bbbbbbbb', { size: 262144 }), row('44444444'), row('44444444', { id: 'dup' })], null);
    expect(a.i.filter((x) => x.l).map((x) => x.c)).toEqual(['44444444']);
  });
  it('none on a 32-bit board, even of its bus', () => {
    const a = buildMenuArgs(st({ bus: 32 }), [row('55555555', { bus: 32 }), row('66666666')], null);
    expect(a.i).toHaveLength(3);
    expect(a.i.some((x) => x.l)).toBe(false);
  });
  it('caps the items at 32 in all, the board\'s first', () => {
    const many = Array.from({ length: 40 }, (_, n) => row((0x70000000 + n).toString(16)));
    const a = buildMenuArgs(st(), many, null);
    expect(a.i).toHaveLength(32);
    expect(a.i.slice(0, 3).map((x) => x.c)).toEqual(['aaaaaaaa', 'bbbbbbbb', 'cccccccc']);
    expect(a.i.slice(3).map((x) => x.c)).toEqual(many.slice(0, 29).map((r) => r.crc32));
    const full = st({ images: Array.from({ length: 32 }, (_, n) => img((0x60000000 + n).toString(16))) });
    expect(buildMenuArgs(full, many, null).i.some((x) => x.l)).toBe(false);
    expect(romJobArgsSchemas.menu.safeParse(a).success).toBe(true);
  });
  it('leaves out one that cannot fit, as the Boot once picker does (free room, else the once images dropped first)', () => {
    const library = [row('11111111'), row('22222222', { size: 262144 })];
    expect(buildMenuArgs(st({ free: 300000 }), library, null).i.filter((x) => x.l).map((x) => x.c)).toEqual(['22222222']);
    expect(buildMenuArgs(st({ free: 100000 }), library, null).i.some((x) => x.l)).toBe(false);
    // A once image (not running) the adapter drops before the upload makes the room.
    const withOnce = st({ free: 100000, images: [img('aaaaaaaa'), { ...img('bbbbbbbb'), once: true }] });
    expect(buildMenuArgs(withOnce, library, null).i.filter((x) => x.l).map((x) => x.c)).toEqual(['11111111', '22222222']);
  });
  it('the job schema takes l: 1 only', () => {
    const it0 = { c: 'abcdef01', s: 262144, n: 'n', o: '', h: 0 };
    expect(romJobArgsSchemas.menu.safeParse({ t: 'x', c: 10, k: 1, i: [{ ...it0, l: 1 }] }).success).toBe(true);
    expect(romJobArgsSchemas.menu.safeParse({ t: 'x', c: 10, k: 1, i: [{ ...it0, l: 2 }] }).success).toBe(false);
    expect(romJobArgsSchemas.menu.safeParse({ t: 'x', c: 10, k: 1, i: [{ ...it0, l: 0 }] }).success).toBe(false);
  });
});

describe('buildMenuArgs: only ROMs whose machine is set are offered from ROM:', () => {
  const row = (crc: string, over: Partial<RomRow> = {}): RomRow => ({
    id: crc, name: `Kickstart ${crc}`, detectedName: null, kind: 'kickstart', ver: 40, rev: 63, size: 524288, bus: 16, busConfirmed: true, crc32: crc,
    sha256: crc.padEnd(64, '0'), createdAt: '2026-11-01T00:00:00Z', ...over,
  });
  it('an unconfirmed ROM is never a library item, whatever its guessed bus', () => {
    const lib = [row('11111111'), row('22222222', { busConfirmed: false }), row('33333333', { bus: 32, busConfirmed: false })];
    expect(libraryMenuRoms(st({ images: [] }), lib).map((r) => r.crc32)).toEqual(['11111111']);
    expect(buildMenuArgs(st({ images: [] }), lib, null).i.map((x) => x.c)).toEqual(['11111111']);
  });
});

describe('normaliseMenu / validCountdown', () => {
  it('drops empty items and false flags, makes text Latin-1', () => {
    const n = normaliseMenu({ title: ' Hi ✓ ', countdown: 5, items: { 'aaaaaaaa:524288': { name: ' ', hidden: false }, 'bbbbbbbb:262144': { note: 'ok', hidden: true } } });
    expect(n).toEqual({ title: 'Hi ?', countdown: 5, startup: 1, items: { 'bbbbbbbb:262144': { note: 'ok', hidden: true } } });
  });
  it('countdown is 0 or 3..60', () => {
    expect([0, 3, 10, 60].every(validCountdown)).toBe(true);
    expect([1, 2, 61, -1, 2.5, '10', null].some(validCountdown)).toBe(false);
  });
});

describe('the job schema', () => {
  const ok = { t: 'x', c: 10, k: 1, i: [{ c: 'ABCDEF01', s: 262144, n: 'n', o: '', h: 0 }] };
  it('lower-cases the crc and refuses bad values', () => {
    expect(romJobArgsSchemas.menu.parse(ok).i[0].c).toBe('abcdef01');
    for (const bad of [{ ...ok, c: 2 }, { ...ok, c: 61 }, { ...ok, k: 4 }, { ...ok, t: 'x'.repeat(33) },
      { ...ok, i: Array.from({ length: 33 }, () => ok.i[0]) }, { ...ok, i: [{ ...ok.i[0], n: 'x'.repeat(33) }] },
      { ...ok, i: [{ ...ok.i[0], o: 'x'.repeat(25) }] }, { ...ok, i: [{ ...ok.i[0], h: 2 }] }]) {
      expect(romJobArgsSchemas.menu.safeParse(bad).success).toBe(false);
    }
  });
});
