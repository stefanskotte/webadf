// Synthetic Kickstart images for tests (unit and e2e). Never commit real dumps.

/** Deterministic pseudo-random bytes (xorshift32). */
export function pseudoRandom(size: number, seed = 0x12345678): Uint8Array {
  const out = new Uint8Array(size);
  let s = seed >>> 0 || 1;
  for (let i = 0; i < size; i++) {
    s ^= s << 13;
    s >>>= 0;
    s ^= s >>> 17;
    s ^= s << 5;
    s >>>= 0;
    out[i] = s & 0xff;
  }
  return out;
}

/**
 * A synthetic image with the 68k reset signature (11 14 4E F9), ver/rev at
 * offsets 12/14 and a valid Kickstart checksum, stored in the word at
 * size - 24 as real Kickstarts do.
 */
export function makeTestRom(opts: { ver: number; rev: number; size: 262144 | 524288 }): Uint8Array {
  const { ver, rev, size } = opts;
  const rom = pseudoRandom(size, 0x9e3779b9 ^ (ver << 8) ^ rev);
  const dv = new DataView(rom.buffer);
  rom.set([0x11, 0x14, 0x4e, 0xf9], 0);
  dv.setUint16(12, ver);
  dv.setUint16(14, rev);
  dv.setUint32(size - 24, 0);
  let s = 0;
  for (let i = 0; i < size; i += 4) {
    s += dv.getUint32(i);
    if (s > 0xffffffff) s = (s % 0x100000000) + 1;
  }
  // s + w = 0xFFFFFFFF with no carry.
  dv.setUint32(size - 24, (0xffffffff - s) >>> 0);
  return rom;
}

export function swap16(b: Uint8Array): Uint8Array {
  const o = new Uint8Array(b.length);
  for (let i = 0; i + 1 < b.length; i += 2) {
    o[i] = b[i + 1];
    o[i + 1] = b[i];
  }
  return o;
}

/** ABCD -> CDAB */
export function swapWords32(b: Uint8Array): Uint8Array {
  const o = new Uint8Array(b.length);
  for (let i = 0; i + 3 < b.length; i += 4) {
    o[i] = b[i + 2];
    o[i + 1] = b[i + 3];
    o[i + 2] = b[i];
    o[i + 3] = b[i + 1];
  }
  return o;
}

/** ABCD -> DCBA */
export function reverse32(b: Uint8Array): Uint8Array {
  const o = new Uint8Array(b.length);
  for (let i = 0; i + 3 < b.length; i += 4) {
    o[i] = b[i + 3];
    o[i + 1] = b[i + 2];
    o[i + 2] = b[i + 1];
    o[i + 3] = b[i];
  }
  return o;
}

/** hi = bytes 0-1 of each longword, lo = bytes 2-3. */
export function splitWords(b: Uint8Array): [Uint8Array, Uint8Array] {
  const hi = new Uint8Array(b.length / 2);
  const lo = new Uint8Array(b.length / 2);
  for (let i = 0, j = 0; i < b.length; i += 4, j += 2) {
    hi[j] = b[i];
    hi[j + 1] = b[i + 1];
    lo[j] = b[i + 2];
    lo[j + 1] = b[i + 3];
  }
  return [hi, lo];
}

/** even = bytes 0 of each word, odd = bytes 1. */
export function splitBytes(b: Uint8Array): [Uint8Array, Uint8Array] {
  const even = new Uint8Array(b.length / 2);
  const odd = new Uint8Array(b.length / 2);
  for (let i = 0; i < b.length; i += 2) {
    even[i / 2] = b[i];
    odd[i / 2] = b[i + 1];
  }
  return [even, odd];
}
