// The WROM container a ROM board downloads and uploads: a 16-byte little-endian header, then the canonical image.
//   u32 magic 'WROM' (0x4D4F5257), u32 version (1), u32 payload size, u32 crc32 of the payload.
import { crc32 } from '../crc32';

export const WROM_MAGIC = 0x4d4f5257;
export const WROM_VERSION = 1;
export const WROM_HEADER = 16;

const crcOf = (b: Uint8Array) => parseInt(crc32(b), 16) >>> 0;

export function encodeWrom(payload: Uint8Array): Uint8Array {
  const out = new Uint8Array(WROM_HEADER + payload.length);
  const dv = new DataView(out.buffer);
  dv.setUint32(0, WROM_MAGIC, true);
  dv.setUint32(4, WROM_VERSION, true);
  dv.setUint32(8, payload.length, true);
  dv.setUint32(12, crcOf(payload), true);
  out.set(payload, WROM_HEADER);
  return out;
}

export function decodeWrom(bytes: Uint8Array): { payload: Uint8Array } {
  if (bytes.length < WROM_HEADER) throw new Error('wrom: short header');
  const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  if (dv.getUint32(0, true) !== WROM_MAGIC) throw new Error('wrom: bad magic');
  if (dv.getUint32(4, true) !== WROM_VERSION) throw new Error('wrom: bad version');
  const size = dv.getUint32(8, true);
  if (bytes.length - WROM_HEADER !== size) throw new Error('wrom: size mismatch');
  const payload = bytes.subarray(WROM_HEADER);
  if (crcOf(payload) !== dv.getUint32(12, true)) throw new Error('wrom: bad crc');
  return { payload };
}
