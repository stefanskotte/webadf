import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { describe, it, expect } from 'vitest';
import { font8Module, parseFont8, MENU_FONT8_HEADER, MENU_FONT8_TS } from './menu-font8-gen';
import { MENU_FONT8, menuFont8Row } from './menu-font8';

const header = readFileSync(join(process.cwd(), MENU_FONT8_HEADER), 'utf8');

describe('the boot menu font (menu_font8.h as TypeScript)', () => {
  it('is current: menu-font8.ts is what the generator makes of menu_font8.h (else: npm run wifirom:menu-font)', () => {
    expect(readFileSync(join(process.cwd(), MENU_FONT8_TS), 'utf8')).toBe(font8Module(header));
  });
  it('holds the 191 glyphs, in code order, and maps what it lacks to ?', () => {
    expect(parseFont8(header)).toHaveLength(191);
    expect(MENU_FONT8).toHaveLength(191 * 8);
    expect([0, 1, 2, 3, 4, 5, 6, 7].map((y) => menuFont8Row(0x21, y))).toEqual([0x18, 0x3c, 0x3c, 0x18, 0x18, 0x00, 0x18, 0x00]);
    expect(menuFont8Row(0xff, 7)).toBe(0xf8);
    for (const c of [0x00, 0x1f, 0x7f, 0x9f, 0x100]) expect(menuFont8Row(c, 2)).toBe(menuFont8Row(0x3f, 2));
  });
});
