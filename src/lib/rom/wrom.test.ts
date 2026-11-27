import { describe, it, expect } from 'vitest';
import { encodeWrom, decodeWrom } from './wrom';
import { crc32 } from '../crc32';
import { pseudoRandom } from './test-rom';

describe('WROM container', () => {
  const payload = pseudoRandom(262144);
  it('round-trips with a little-endian 16-byte header', () => {
    const c = encodeWrom(payload);
    expect(c.length).toBe(16 + payload.length);
    const dv = new DataView(c.buffer, c.byteOffset);
    expect(dv.getUint32(0, true)).toBe(0x4d4f5257);
    expect([...c.slice(0, 4)]).toEqual([0x57, 0x52, 0x4f, 0x4d]);
    expect(dv.getUint32(4, true)).toBe(1);
    expect(dv.getUint32(8, true)).toBe(payload.length);
    expect(dv.getUint32(12, true)).toBe(parseInt(crc32(payload), 16));
    expect(decodeWrom(c).payload).toEqual(payload);
  });
  it('rejects bad magic, version, size, crc, short input', () => {
    const mk = () => encodeWrom(payload);
    const bad = (f: (c: Uint8Array, dv: DataView) => void) => {
      const c = mk(); f(c, new DataView(c.buffer)); return () => decodeWrom(c);
    };
    expect(bad((_c, dv) => dv.setUint32(0, 1, true))).toThrow(/magic/);
    expect(bad((_c, dv) => dv.setUint32(4, 2, true))).toThrow(/version/);
    expect(bad((_c, dv) => dv.setUint32(8, payload.length - 1, true))).toThrow(/size/);
    expect(bad((_c, dv) => dv.setUint32(12, 0, true))).toThrow(/crc/);
    expect(bad((c) => { c[100] ^= 1; })).toThrow(/crc/);
    expect(() => decodeWrom(new Uint8Array(8))).toThrow(/short/);
    expect(() => decodeWrom(mk().slice(0, 1000))).toThrow(/size/);
  });
});
