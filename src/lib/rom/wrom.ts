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

/**
 * A slice of a ROM board's download (?offset=&length= on /api/device/rom/<sha256> and /by-ref/<ref>): the board takes a
 * 512 KB ROM in pieces, its loop running between them (wifi-rom mainboard rom_jobs.c "the run"), as it takes a file it
 * sends to the Amiga (/api/device/send/<id>). Both or neither: null for neither (the whole container, as before),
 * 'bad' for anything else -- one missing, not whole numbers, a length of 0 or over WROM_SLICE_MAX.
 */
export const WROM_SLICE_MAX = 65536;
export function wromSliceParams(url: string): { offset: number; length: number } | null | 'bad' {
  const q = new URL(url).searchParams;
  const o = q.get('offset'), l = q.get('length');
  if (o === null && l === null) return null;
  const int = (v: string | null) => (v !== null && /^\d{1,10}$/.test(v) ? Number(v) : null);
  const offset = int(o), length = int(l);
  if (offset === null || length === null || length === 0 || length > WROM_SLICE_MAX) return 'bad';
  return { offset, length };
}

/**
 * Bytes [offset, offset + length) of the WROM container of a payload of `size` bytes whose CRC-32 is crc32Hex, cut at
 * the container's end; the header made here, the payload read only where the slice covers it (read: the store's ranged
 * read, payload offsets). null for an offset at or past the end.
 */
export async function wromSlice(
  read: (offset: number, length: number) => Promise<Uint8Array>, crc32Hex: string, size: number,
  offset: number, length: number,
): Promise<Uint8Array | null> {
  const total = WROM_HEADER + size;
  if (offset >= total) return null;
  const end = Math.min(total, offset + length);
  const out = new Uint8Array(end - offset);
  if (offset < WROM_HEADER) {
    const head = new Uint8Array(WROM_HEADER);
    const dv = new DataView(head.buffer);
    dv.setUint32(0, WROM_MAGIC, true);
    dv.setUint32(4, WROM_VERSION, true);
    dv.setUint32(8, size, true);
    dv.setUint32(12, parseInt(crc32Hex, 16) >>> 0, true);
    out.set(head.subarray(offset, Math.min(WROM_HEADER, end)), 0);
  }
  const from = Math.max(offset, WROM_HEADER);
  if (from < end) {
    const bytes = await read(from - WROM_HEADER, end - from);
    if (bytes.length !== end - from) throw new Error('wrom: short read');
    out.set(bytes, from - offset);
  }
  return out;
}
