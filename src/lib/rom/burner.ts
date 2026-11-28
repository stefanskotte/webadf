// A ROM: image in the layouts EPROM burners want (wifirom#5). The library keeps one canonical form (big-endian, the
// whole image: layout.ts); these are made on download only.
//  - stored:  as kept, big-endian (emulators, flash tools).
//  - swapped: every 16-bit word's bytes swapped (27C400/27C800 burners that read the image little-endian).
//  - hi / lo: a 32-bit ROM (A1200, A4000, A3000) split for its two chips: hi = bytes 0-1 of every 4 (D31-D16, U6A on
//    an A1200), lo = bytes 2-3 (D15-D0, U6B). Only for a ROM whose machine is set to 32-bit.

export type BurnerLayout = 'stored' | 'swapped' | 'hi' | 'lo';
export const BURNER_LAYOUTS: readonly BurnerLayout[] = ['stored', 'swapped', 'hi', 'lo'];

export function burnerLayouts(bus: 16 | 32, busConfirmed: boolean): BurnerLayout[] {
  return bus === 32 && busConfirmed ? ['stored', 'swapped', 'hi', 'lo'] : ['stored', 'swapped'];
}

export const BURNER_WORDS: Record<BurnerLayout, { label: string; note: string }> = {
  stored: { label: 'As stored', note: 'Big-endian, the whole image: emulators and flash tools' },
  swapped: { label: 'Byte-swapped', note: 'For 27C400 / 27C800 burners that read words little-endian' },
  hi: { label: 'High half (U6A)', note: 'D31-D16: the first of the two chips of a 32-bit Amiga' },
  lo: { label: 'Low half (U6B)', note: 'D15-D0: the second chip' },
};

export function toBurnerLayout(b: Uint8Array, layout: BurnerLayout): Uint8Array {
  if (layout === 'stored') return b;
  if (layout === 'swapped') {
    const o = new Uint8Array(b.length);
    for (let i = 0; i + 1 < b.length; i += 2) { o[i] = b[i + 1]; o[i + 1] = b[i]; }
    return o;
  }
  const o = new Uint8Array(b.length >> 1), at = layout === 'hi' ? 0 : 2;
  for (let i = 0, j = 0; i + 3 < b.length; i += 4, j += 2) { o[j] = b[i + at]; o[j + 1] = b[i + at + 1]; }
  return o;
}

/** The download's file name: "Kickstart 3.1.rom", "Kickstart 3.1 (byte-swapped).bin", "... (hi).bin". */
export function burnerFileName(name: string, layout: BurnerLayout): string {
  const base = name.replace(/[\\/:*?"<>|\x00-\x1f]/g, '_').trim() || 'kickstart';
  return layout === 'stored' ? `${base}.rom` : `${base} (${layout === 'swapped' ? 'byte-swapped' : layout}).bin`;
}
