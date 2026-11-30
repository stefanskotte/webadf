import { describe, it, expect } from 'vitest';
import { DEFAULT_MENU, MENU_LOOK_DEFAULT, menuKey, type RomMenuConfig } from './menu-config';
import { menuPreview, previewPlanes } from './menu-preview';
import { menuRender, menuInit } from './menu-render';
import type { RomState } from './state';
import type { RomRow } from './types';

const img = (crc: string, size: 262144 | 524288 = 524288, ver: number | null = 40, rev: number | null = 63) => ({ crc, size, ver, rev });
const st = (over: Partial<RomState> = {}): RomState => ({
  bus: 16, adapters: ['ok'], free: 1e6, running: 1, default: 0,
  images: [img('aaaaaaaa'), img('bbbbbbbb', 262144, 34, 5), img('cccccccc', 524288, null, null)], jobAck: 0, job: null, ...over,
});
const lib: RomRow[] = [{
  id: 'a', name: 'My Kickstart', detectedName: null, kind: 'kickstart', ver: 40, rev: 63, size: 524288, bus: 16, busConfirmed: true, crc32: 'aaaaaaaa',
  sha256: 'a'.repeat(64), createdAt: '2026-11-01T00:00:00Z',
}];

describe('menuPreview: the menu as the board would open it, from what the job would send', () => {
  it('none without a report', () => {
    expect(menuPreview(null, lib, DEFAULT_MENU)).toBeNull();
  });
  it('the board\'s ROMs with the Amiga\'s names and notes, the default highlighted, the ROM: folder on a 16-bit board', () => {
    const cfg: RomMenuConfig = { ...DEFAULT_MENU, title: 'Mine', items: { [menuKey(img('bbbbbbbb', 262144))]: { name: 'WB 1.3', note: 'A500' } } };
    const p = menuPreview(st(), lib, cfg)!;
    expect(p.title).toBe('Mine');
    expect(p.colours).toEqual(MENU_LOOK_DEFAULT.colours);
    expect(p.model.c!.items.map((i) => [i.name, i.note])).toEqual([['My Kickstart', ''], ['WB 1.3', 'A500'], ['Unknown ROM (cccccccc)', '']]);
    expect(p.model.e.map((e) => e.kick)).toEqual([true, true, false]);
    expect(p.model).toMatchObject({ layout: 0, hl: 0, default_idx: 0, running_idx: 1, counting: true, remaining_ms: 10000, row: [0, 1, 2, 255] });
    expect(menuPreview(st({ bus: 32 }), lib, cfg)!.model.row).toEqual([0, 1, 2]);
    expect(menuPreview(st(), lib, { ...DEFAULT_MENU, title: '' })!.title).toBe('wifirom');
  });
  it('a hidden ROM is not a row; the look reaches the model and the palette', () => {
    const cfg: RomMenuConfig = {
      ...DEFAULT_MENU, countdown: 0, items: { [menuKey(img('cccccccc'))]: { hidden: true } },
      look: { layout: 'icons', show: { notes: false, hints: true }, colours: [0x222, 0xccc, 0xfff, 0x47c] },
    };
    const p = menuPreview(st({ bus: 32 }), lib, cfg)!;
    expect(p.model.row).toEqual([0, 1]);
    expect(p.model).toMatchObject({ layout: 1, counting: false });
    expect(p.model.c!.look).toEqual({ layout: 1, show: 2, colours: [0x222, 0xccc, 0xfff, 0x47c] });
    expect(p.colours).toEqual([0x222, 0xccc, 0xfff, 0x47c]);
  });
  it('draws: the icon layout differs from the list; colours alone leave the planes as they are', () => {
    const list = previewPlanes(menuPreview(st(), lib, DEFAULT_MENU)!);
    const icons = previewPlanes(menuPreview(st(), lib, { ...DEFAULT_MENU, look: { ...MENU_LOOK_DEFAULT, layout: 'icons' } })!);
    const dark = previewPlanes(menuPreview(st(), lib, { ...DEFAULT_MENU, look: { ...MENU_LOOK_DEFAULT, colours: [0x222, 0xccc, 0xfff, 0x47c] } })!);
    expect(Buffer.from(icons.buffer).equals(Buffer.from(list.buffer))).toBe(false);
    expect(Buffer.from(dark.buffer).equals(Buffer.from(list.buffer))).toBe(true);
    // An empty board: only the folder, and the render doesn't trip on it.
    expect(menuRender(menuInit([], null, -1, -1, 0, { lib: [], cap: 1 }), null)).toHaveLength(16000);
  });
});
