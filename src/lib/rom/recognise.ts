import { crc32 as crc32Hex } from '../crc32';
import { hasResetSignature } from './layout';
import { KNOWN_ROMS } from './known-roms';

/** 8 lowercase hex characters. */
export function crc32(bytes: Uint8Array): string {
  return crc32Hex(bytes);
}

export type RomInfo = {
  kind: 'kickstart' | 'other';
  ver: number | null;
  rev: number | null;
  name: string | null;
  /** Certain for a ROM in KNOWN_ROMS; otherwise a suggestion (busFromName, else 16) the user must confirm. */
  bus: 16 | 32;
  busKnown: boolean;
};

/**
 * The bus a ROM not in KNOWN_ROMS is for, from the name it was added under: one made for the A1200, A3000(T),
 * A4000(T) or CD32 (32-bit machines) says so in its file name as a rule ("kick.a1200.46", "A4000.47.102",
 * "Kickstart v3.1 rev 40.70 (1993)(Commodore)(A4000)"); null when the name says nothing.
 */
export function busFromName(name: string | undefined): 16 | 32 | null {
  if (!name) return null;
  return /(^|[^a-z0-9])(a1200|a3000t?|a4000t?|cd32)([^a-z0-9]|$)/i.test(name) ? 32 : null;
}

export function recogniseRom(image: Uint8Array, sourceName?: string): RomInfo {
  const known = KNOWN_ROMS[crc32(image)];
  const isKick = hasResetSignature(image) && image.length >= 16;
  let ver: number | null = null;
  let rev: number | null = null;
  if (isKick) {
    const dv = new DataView(image.buffer, image.byteOffset, image.byteLength);
    ver = dv.getUint16(12);
    rev = dv.getUint16(14);
  }
  return {
    kind: isKick ? 'kickstart' : 'other',
    ver,
    rev,
    name: known?.name ?? null,
    bus: known?.bus ?? busFromName(sourceName) ?? 16,
    busKnown: !!known,
  };
}
