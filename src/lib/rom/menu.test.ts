import { startupSummary } from '@/lib/rom/menu-config';
import { keyMark, startupKeyOf } from '@/lib/files/rom-files';
import { describe, it, expect } from 'vitest';
import {
  buildMenuArgs, clampText, menuName, normaliseMenu, transliterate, validCountdown, DEFAULT_MENU, menuKey, type RomMenuConfig,
  MENU_STARTUP_CHOICES, boardKeys, keyLabel, settleKeys, validStartup,
  MENU_COLOUR_PRESETS, MENU_LOOK_DEFAULT, colourCss, colourFromCss, colourHex, colourPresetOf, lookArgs, lookOf, lookSummary,
  normaliseLook, type MenuLook,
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

describe('buildMenuArgs: board items only (the ROM: folder, 2026-11-28)', () => {
  const row = (crc: string, over: Partial<RomRow> = {}): RomRow => ({
    id: crc, name: `Kickstart ${crc}`, detectedName: null, kind: 'kickstart', ver: 40, rev: 63, size: 524288, bus: 16, busConfirmed: true, crc32: crc,
    sha256: crc.padEnd(64, '0'), createdAt: '2026-11-01T00:00:00Z', ...over,
  });
  it('sends no library items: the library is the menu\'s ROM: folder, read from the server', () => {
    const library = [row('aaaaaaaa', { name: 'Kickstart v3.2 rev 47.96 (2020)(Hyperion)(A500).rom' }), row('11111111'), row('33333333', { size: 262144 })];
    const a = buildMenuArgs(st(), library, null);
    expect(a.i.map((x) => x.c)).toEqual(['aaaaaaaa', 'bbbbbbbb', 'cccccccc']);
    expect(a.i.every((x) => !('l' in x))).toBe(true);
    // A board ROM's name still comes from its library row, made to fit.
    expect(a.i[0].n).toBe('Kickstart 3.2 (47.96) (A500)');
    expect(buildMenuArgs(st({ images: [] }), library, null).i).toEqual([]);
    expect(buildMenuArgs(st({ bus: 32 }), library, null).i).toHaveLength(3);
    expect(romJobArgsSchemas.menu.safeParse(a).success).toBe(true);
  });
  it('caps the board\'s items at 32', () => {
    const full = st({ images: Array.from({ length: 40 }, (_, n) => img((0x60000000 + n).toString(16))) });
    const a = buildMenuArgs(full, [row('11111111')], null);
    expect(a.i).toHaveLength(32);
    expect(a.i.some((x) => 'l' in x)).toBe(false);
  });
  it('the job schema still takes an old l: 1 item (never made now), and nothing else for l', () => {
    const it0 = { c: 'abcdef01', s: 262144, n: 'n', o: '', h: 0 };
    expect(romJobArgsSchemas.menu.safeParse({ t: 'x', c: 10, k: 1, i: [{ ...it0, l: 1 }] }).success).toBe(true);
    expect(romJobArgsSchemas.menu.safeParse({ t: 'x', c: 10, k: 1, i: [{ ...it0, l: 2 }] }).success).toBe(false);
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
    for (const bad of [{ ...ok, c: 2 }, { ...ok, c: 61 }, { ...ok, k: 32 }, { ...ok, t: 'x'.repeat(33) },
      { ...ok, i: Array.from({ length: 33 }, () => ok.i[0]) }, { ...ok, i: [{ ...ok.i[0], n: 'x'.repeat(33) }] },
      { ...ok, i: [{ ...ok.i[0], o: 'x'.repeat(25) }] }, { ...ok, i: [{ ...ok.i[0], h: 2 }] }]) {
      expect(romJobArgsSchemas.menu.safeParse(bad).success).toBe(false);
    }
  });
});

describe('start-up triggers and ROM keys (2026-11-28)', () => {
  it('offers the eight trigger choices in order, right mouse button the default', () => {
    expect(MENU_STARTUP_CHOICES.map((c) => c.value)).toEqual([0, 1, 4, 2, 8, 3, 16, 17]);
    expect(MENU_STARTUP_CHOICES.map((c) => c.label)).toEqual([
      'Off', 'Right mouse button (default)', 'Left mouse button', 'Help key', 'Del key', 'Right mouse button or Help',
      'Long reset (hold Ctrl+Amiga+Amiga)', 'Right mouse button or long reset',
    ]);
    expect(DEFAULT_MENU.startup).toBe(1);
    expect([0, 1, 2, 3, 4, 8, 15, 16, 17, 31].every(validStartup)).toBe(true);
    expect([32, -1, 1.5, '1', null].some(validStartup)).toBe(false);
  });
  it('normaliseMenu keeps a key 1-10 and drops anything else', () => {
    const n = normaliseMenu({ items: { a: { key: 1 }, b: { key: 10 }, c: { key: 0 }, d: { key: 11 }, e: { key: 2.5 }, f: { name: 'x', key: -1 } } });
    expect(n.items).toEqual({ a: { key: 1 }, b: { key: 10 }, f: { name: 'x' } });
    expect(keyLabel(3)).toBe('F3');
  });
  it('sends f only for a ROM with a key, and a trigger bit set as k', () => {
    const cfg: RomMenuConfig = { ...DEFAULT_MENU, startup: 12, items: { [menuKey(img('bbbbbbbb', 262144))]: { key: 10 } } };
    const a = buildMenuArgs(st(), lib, cfg);
    expect(a.k).toBe(12);
    expect(a.i[1]).toMatchObject({ c: 'bbbbbbbb', f: 10 });
    expect(a.i[0]).not.toHaveProperty('f');
    expect(a.i[2]).not.toHaveProperty('f');
    expect(romJobArgsSchemas.menu.safeParse(a).success).toBe(true);
  });
  it('boardKeys: two ROMs sharing a key (one added back) -- the first in board order keeps it, on the card and the wire', () => {
    const items = { [menuKey(img('aaaaaaaa'))]: { key: 4 }, [menuKey(img('cccccccc', 524288, null, null))]: { key: 4 }, [menuKey(img('bbbbbbbb', 262144))]: { key: 2 } };
    const cfg = { ...DEFAULT_MENU, items };
    expect([...boardKeys(st(), cfg)]).toEqual([['aaaaaaaa:524288', 4], ['bbbbbbbb:262144', 2]]);
    expect(buildMenuArgs(st(), lib, cfg).i.map((x) => x.f)).toEqual([4, 2, undefined]);
  });
  it('Files shows the key the Amiga acts on: startupKeyOf per image, the shared key only on the first ROM', () => {
    const items = { [menuKey(img('aaaaaaaa'))]: { key: 4 }, [menuKey(img('cccccccc', 524288, null, null))]: { key: 4 }, [menuKey(img('bbbbbbbb', 262144))]: { key: 2 } };
    const b = { id: 'b', name: 'wifirom', lastSeenAt: null, romState: st(), romMenu: { ...DEFAULT_MENU, items } };
    expect(startupKeyOf(b, img('aaaaaaaa'))).toBe(4);
    expect(startupKeyOf(b, img('bbbbbbbb', 262144))).toBe(2);
    expect(startupKeyOf(b, img('cccccccc', 524288, null, null))).toBeNull();
    expect(startupKeyOf({ ...b, romMenu: null }, img('aaaaaaaa'))).toBeNull();
    expect(startupKeyOf({ ...b, romState: null }, img('aaaaaaaa'))).toBeNull();
    expect(keyMark(10)).toBe('F10');
  });
  it('startupSummary: the card says what opens the menu at start-up ', () => {
    expect(startupSummary(1)).toBe('Hold the right mouse button at start-up');
    expect(startupSummary(3)).toBe('Hold the right mouse button or Help at start-up');
    expect(startupSummary(4)).toBe('Hold the left mouse button at start-up');
    expect(startupSummary(8)).toBe('Hold Del at start-up');
    expect(startupSummary(0)).toBe('Not opened at start-up');
    expect(startupSummary(16)).toBe('Hold Ctrl+Amiga+Amiga for 1.5 s');
    expect(startupSummary(16, 30)).toBe('Hold Ctrl+Amiga+Amiga for 3 s');
    expect(startupSummary(17)).toBe('Hold the right mouse button at start-up, or Ctrl+Amiga+Amiga for 1.5 s');
  });
  it('settleKeys: refuses a key another ROM on the board holds, moves one only an absent ROM holds, never checks a kept key', () => {
    const A = 'aaaaaaaa:524288', B = 'bbbbbbbb:262144', GONE = 'dddddddd:262144';
    const stored = { ...DEFAULT_MENU, items: { [A]: { key: 3 }, [GONE]: { name: 'Old', key: 5 } } };
    expect(settleKeys(st(), stored, { ...stored, items: { ...stored.items, [B]: { key: 3 } } }, [B])).toBe('key_taken');
    expect(settleKeys(st(), stored, { ...stored, items: { ...stored.items, [B]: { key: 5 } } }, [B]))
      .toEqual({ ...stored, items: { [A]: { key: 3 }, [GONE]: { name: 'Old' }, [B]: { key: 5 } } });
    // A rename of A, which keeps its key 3, while a stale duplicate exists: not a clash.
    const dup = { ...stored, items: { ...stored.items, [B]: { key: 3 } } };
    expect(settleKeys(st(), dup, { ...dup, items: { ...dup.items, [A]: { name: 'A', key: 3 } } }, [A])).not.toBe('key_taken');
    // Clearing a key and a board-only save are never refused.
    expect(settleKeys(st(), stored, { ...stored, items: { ...stored.items, [A]: {} } }, [A])).not.toBe('key_taken');
    expect(settleKeys(st(), stored, { ...stored, title: 'x' }, [])).not.toBe('key_taken');
  });
  it('the long reset\'s hold: kept only when valid and not the default, sent as r only with the long reset on (2026-11-30)', () => {
    expect(normaliseMenu({ resetHold: 30 }).resetHold).toBe(30);
    for (const h of [15, 9, 101, 2.5, undefined]) expect(normaliseMenu({ resetHold: h })).not.toHaveProperty('resetHold');
    expect(buildMenuArgs(st(), lib, { ...DEFAULT_MENU, startup: 17, resetHold: 30 }).r).toBe(30);
    expect(buildMenuArgs(st(), lib, { ...DEFAULT_MENU, startup: 1, resetHold: 30 })).not.toHaveProperty('r');
    expect(buildMenuArgs(st(), lib, { ...DEFAULT_MENU, startup: 16 })).not.toHaveProperty('r');
    const ok = { t: 'x', c: 10, k: 16, i: [] };
    for (const r of [10, 15, 100]) expect(romJobArgsSchemas.menu.safeParse({ ...ok, r }).success).toBe(true);
    for (const r of [9, 101, 1.5, '20']) expect(romJobArgsSchemas.menu.safeParse({ ...ok, r }).success).toBe(false);
  });
  it('the job schema takes k 0-31 and f 0-10, and nothing else', () => {
    const it0 = { c: 'abcdef01', s: 262144, n: 'n', o: '', h: 0 };
    for (const k of [0, 3, 4, 8, 15, 16, 31]) expect(romJobArgsSchemas.menu.safeParse({ t: 'x', c: 10, k, i: [] }).success).toBe(true);
    for (const k of [32, -1, 1.5]) expect(romJobArgsSchemas.menu.safeParse({ t: 'x', c: 10, k, i: [] }).success).toBe(false);
    for (const f of [0, 1, 10]) expect(romJobArgsSchemas.menu.safeParse({ t: 'x', c: 10, k: 1, i: [{ ...it0, f }] }).success).toBe(true);
    for (const f of [11, -1, '1', 2.5]) expect(romJobArgsSchemas.menu.safeParse({ t: 'x', c: 10, k: 1, i: [{ ...it0, f }] }).success).toBe(false);
  });
});

describe('the look (wifirom#8, #7, 2026-11-30)', () => {
  const look = (over: Partial<MenuLook> = {}): MenuLook => ({ ...MENU_LOOK_DEFAULT, show: { ...MENU_LOOK_DEFAULT.show }, ...over });
  it('the default is the list, both shown, Kickstart 2.0\'s colours; the presets name theirs', () => {
    expect(MENU_LOOK_DEFAULT).toEqual({ layout: 'list', show: { notes: true, hints: true }, colours: [0xaaa, 0x000, 0xfff, 0x68b] });
    expect(MENU_COLOUR_PRESETS.map((p) => [p.label, p.colours])).toEqual([
      ['Kickstart 2.0', [0xaaa, 0x000, 0xfff, 0x68b]], ['Workbench 1.3', [0x05a, 0xfff, 0x002, 0xf80]], ['Dark', [0x222, 0xccc, 0xfff, 0x47c]],
    ]);
    expect(colourPresetOf([0x05a, 0xfff, 0x002, 0xf80])?.label).toBe('Workbench 1.3');
    expect(colourPresetOf([0x05a, 0xfff, 0x002, 0xf81])).toBeNull();
  });
  it('normalises: the default look and anything malformed are dropped, a copy is kept otherwise', () => {
    expect(normaliseLook(look())).toBeUndefined();
    expect(normaliseLook({ layout: 'list', show: { notes: true, hints: true }, colours: [0xaaa, 0, 0xfff, 0x68b] })).toBeUndefined();
    for (const bad of [null, 'icons', { ...look(), layout: 'grid' }, { ...look(), show: { notes: true } }, { ...look(), colours: [1, 2, 3] },
      { ...look(), colours: [0, 0, 0, 4096] }, { ...look(), colours: [0, 0, 0.5, 0] }]) expect(normaliseLook(bad)).toBeUndefined();
    const icons = look({ layout: 'icons' });
    expect(normaliseLook(icons)).toEqual(icons);
    expect(normaliseLook(icons)).not.toBe(icons);
    expect(normaliseMenu({ look: look() })).not.toHaveProperty('look');
    expect(normaliseMenu({ look: icons }).look).toEqual(icons);
    expect(lookOf(null)).toEqual(MENU_LOOK_DEFAULT);
    expect(lookOf({ look: icons })).toBe(icons);
  });
  it('sends L, S and P only for the parts that aren\'t the default, P always whole', () => {
    expect(buildMenuArgs(st(), lib, null)).not.toHaveProperty('L');
    const plain = buildMenuArgs(st(), lib, { ...DEFAULT_MENU, look: look() });
    for (const k of ['L', 'S', 'P']) expect(plain).not.toHaveProperty(k);
    expect(lookArgs(look({ layout: 'icons' }))).toEqual({ L: 1 });
    expect(lookArgs(look({ show: { notes: false, hints: true } }))).toEqual({ S: 2 });
    expect(lookArgs(look({ show: { notes: true, hints: false } }))).toEqual({ S: 1 });
    expect(lookArgs(look({ show: { notes: false, hints: false } }))).toEqual({ S: 0 });
    expect(lookArgs(look({ colours: [0x222, 0x000, 0xfff, 0x68b] }))).toEqual({ P: [0x222, 0x000, 0xfff, 0x68b] });
    const all = buildMenuArgs(st(), lib, { ...DEFAULT_MENU, look: { layout: 'icons', show: { notes: false, hints: false }, colours: [0x222, 0xccc, 0xfff, 0x47c] } });
    expect(all).toMatchObject({ L: 1, S: 0, P: [0x222, 0xccc, 0xfff, 0x47c] });
    expect(romJobArgsSchemas.menu.safeParse(all).success).toBe(true);
  });
  it('the job schema takes L 1, S 0-3, P four 0-4095, and refuses the rest', () => {
    const ok = { t: 'x', c: 10, k: 1, i: [] };
    for (const good of [{ L: 1 }, { S: 0 }, { S: 3 }, { P: [0, 4095, 0, 1] }]) expect(romJobArgsSchemas.menu.safeParse({ ...ok, ...good }).success).toBe(true);
    for (const bad of [{ L: 0 }, { L: 2 }, { S: 4 }, { S: -1 }, { P: [0, 0, 0] }, { P: [0, 0, 0, 0, 0] }, { P: [0, 0, 0, 4096] }, { P: [0, 0, 0, 1.5] }])
      expect(romJobArgsSchemas.menu.safeParse({ ...ok, ...bad }).success).toBe(false);
  });
  it('colours: $RGB words, CSS and back (rounded to 4 bits a channel)', () => {
    expect(colourHex(0x68b)).toBe('$68B');
    expect(colourHex(0x02)).toBe('$002');
    expect(colourCss(0x68b)).toBe('#6688bb');
    expect(colourFromCss('#6688bb')).toBe(0x68b);
    expect(colourFromCss('#6a8cb9')).toBe(0x68b);
    expect(colourFromCss('#6a99b9')).toBe(0x69b);
    expect(colourFromCss('#ffffff')).toBe(0xfff);
    expect(colourFromCss('#070707')).toBe(0x000);
    expect(colourFromCss('#090909')).toBe(0x111);
    expect(colourFromCss('red')).toBeNull();
  });
  it('the card\'s words: none for the default, else layout and colours (and what is hidden)', () => {
    expect(lookSummary(undefined)).toBeNull();
    expect(lookSummary(look())).toBeNull();
    expect(lookSummary(look({ layout: 'icons' }))).toBe('Icons, Kickstart 2.0 colours');
    expect(lookSummary(look({ colours: [0x222, 0xccc, 0xfff, 0x47c] }))).toBe('List, Dark colours');
    expect(lookSummary(look({ colours: [0x222, 0xccc, 0xfff, 0x47d], show: { notes: false, hints: false } }))).toBe('List, custom colours, no notes, no key hints');
  });
});
