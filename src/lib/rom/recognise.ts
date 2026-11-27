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
  bus: 16 | 32;
};

export function recogniseRom(image: Uint8Array): RomInfo {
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
    bus: known?.bus ?? 16,
  };
}
