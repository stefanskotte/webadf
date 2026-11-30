// The boot menu's built-in 8x8 font (wifi-rom/firmware/adapter/src/menu_font8.h) as TypeScript, for menu-render.ts.
// Pure: the header's text in, the module's text out. scripts/menu-font8.ts writes it; menu-font8.test.ts checks the
// checked-in menu-font8.ts is what this makes of the header now (a change to the font must regenerate it).

export const MENU_FONT8_HEADER = 'wifi-rom/firmware/adapter/src/menu_font8.h';
export const MENU_FONT8_TS = 'src/lib/rom/menu-font8.ts';

/** The header's glyph rows, in its order (0x20-0x7E, then 0xA0-0xFF): 8 bytes a character. */
export function parseFont8(header: string): number[][] {
  const body = /menu_font8\[MENU_FONT8_N\]\[8\]\s*=\s*\{([\s\S]*?)\n\};/.exec(header);
  if (!body) throw new Error('menu_font8.h: the font table was not found');
  const table = body[1].replace(/\/\/[^\n]*/g, '');   // the comments name each glyph, braces included
  const rows = [...table.matchAll(/\{([^}]*)\}/g)].map((m) => m[1].split(',').map((v) => Number.parseInt(v.trim(), 16)));
  const n = /#define MENU_FONT8_N\s+\((\d+) \+ (\d+)\)/.exec(header);
  const want = n ? Number(n[1]) + Number(n[2]) : 191;
  if (rows.length !== want) throw new Error(`menu_font8.h: ${rows.length} glyphs, expected ${want}`);
  for (const r of rows) if (r.length !== 8 || r.some((v) => !Number.isInteger(v) || v < 0 || v > 255)) throw new Error('menu_font8.h: a bad glyph');
  return rows;
}

export function font8Module(header: string): string {
  const rows = parseFont8(header);
  const hex = (v: number) => v.toString(16).padStart(2, '0');
  const lines = rows.map((r, i) => {
    const code = i < 95 ? 0x20 + i : 0xa0 + i - 95;
    return `  '${r.map(hex).join('')}', // 0x${code.toString(16).toUpperCase().padStart(2, '0')}`;
  });
  return `// GENERATED from ${MENU_FONT8_HEADER} by scripts/menu-font8.ts (npm run wifirom:menu-font). Do not edit.
// The boot menu's built-in 8x8 font: characters 0x20-0x7E then 0xA0-0xFF (Latin-1), 8 rows each, leftmost pixel in bit 7.

const GLYPHS = [
${lines.join('\n')}
];

/** 8 bytes a glyph, in the header's order. */
export const MENU_FONT8: Uint8Array = Uint8Array.from(GLYPHS.flatMap((g) => g.match(/../g)!.map((b) => Number.parseInt(b, 16))));

/** Row y (0-7) of character c (a Latin-1 code); anything the font lacks shows as '?' (menu_font8_row). */
export function menuFont8Row(c: number, y: number): number {
  if ((c >= 0x7f && c < 0xa0) || c < 0x20 || c > 0xff) c = 0x3f;
  return MENU_FONT8[(c < 0x7f ? c - 0x20 : c - 0xa0 + 95) * 8 + y];
}
`;
}
