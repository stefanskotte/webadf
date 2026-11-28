import { crc32 as crc32Hex } from '../crc32';
import { hasResetSignature } from './layout';
import { KNOWN_ROMS } from './known-roms';
import { busFromName } from './bus-name';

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

// The bus a ROM not in KNOWN_ROMS is for, from the name it was added under (a suggestion only): bus-name.ts.
export { busFromName, machineFromName } from './bus-name';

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
