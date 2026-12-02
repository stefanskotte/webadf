import { describe, it, expect } from 'vitest';
import { encodeWrom, decodeWrom, wromSlice, wromSliceParams, WROM_SLICE_MAX } from './wrom';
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

describe('WROM slices (a board downloading a ROM in pieces)', () => {
  const payload = pseudoRandom(524288);
  const whole = encodeWrom(payload);
  const crc = crc32(payload);
  const reads: [number, number][] = [];
  const read = async (o: number, l: number) => { reads.push([o, l]); return payload.slice(o, o + l); };
  it('reads the query: both or neither', () => {
    expect(wromSliceParams('http://x/api/device/rom/abc')).toBeNull();
    expect(wromSliceParams('http://x/a?offset=0&length=32768')).toEqual({ offset: 0, length: 32768 });
    expect(wromSliceParams(`http://x/a?offset=524288&length=${WROM_SLICE_MAX}`)).toEqual({ offset: 524288, length: WROM_SLICE_MAX });
    for (const q of ['offset=0', 'length=5', 'offset=-1&length=5', 'offset=1.5&length=5', 'offset=0&length=0',
      `offset=0&length=${WROM_SLICE_MAX + 1}`, 'offset=x&length=5', 'offset=12345678901&length=5']) {
      expect(wromSliceParams(`http://x/a?${q}`)).toBe('bad');
    }
  });
  it('every slice is the whole container\'s bytes, the header made, the payload read only where covered', async () => {
    const out: Uint8Array[] = [];
    for (let o = 0; o < whole.length; o += 32768) {
      reads.length = 0;
      const s = await wromSlice(read, crc, payload.length, o, 32768);
      expect(s).not.toBeNull();
      out.push(s!);
      for (const [ro, rl] of reads) expect(ro + rl).toBeLessThanOrEqual(payload.length);
    }
    const joined = new Uint8Array(out.reduce((n, s) => n + s.length, 0));
    let k = 0;
    for (const s of out) { joined.set(s, k); k += s.length; }
    expect(joined).toEqual(whole);
    expect(out.length).toBe(17);
    expect(out[16].length).toBe(16);   // cut at the end
  });
  it('a slice inside the header reads nothing; one past the end is null', async () => {
    reads.length = 0;
    expect(await wromSlice(read, crc, payload.length, 4, 8)).toEqual(whole.slice(4, 12));
    expect(reads).toEqual([]);
    expect(await wromSlice(read, crc, payload.length, 10, 10)).toEqual(whole.slice(10, 20));
    expect(await wromSlice(read, crc, payload.length, whole.length, 10)).toBeNull();
    expect(await wromSlice(read, crc, payload.length, whole.length - 3, 10)).toEqual(whole.slice(whole.length - 3));
  });
  it('a store that answers short is an error, not a short slice', async () => {
    await expect(wromSlice(async () => new Uint8Array(3), crc, payload.length, 100, 10)).rejects.toThrow(/short/);
  });
});
