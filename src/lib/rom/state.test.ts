import { describe, it, expect } from 'vitest';
import { romStateSchema } from './state';

const good = {
  bus: 16,
  adapters: ['ok', 'ok'],
  free: 3,
  running: 0,
  default: 0,
  images: [
    { size: 524288, crc: 'fc24ae0d', ver: 40, rev: 68 },
    { size: 262144, crc: '00000000', ver: null, rev: null },
  ],
  jobAck: 4,
  job: { seq: 4, ok: false, error: 'bus', index: null },
};

describe('romStateSchema', () => {
  it('parses a full report', () => {
    expect(romStateSchema.parse(good)).toEqual(good);
  });
  it('takes the adapters\' firmware versions, null where unknown, and works without them', () => {
    const fw = ['0.2.0+g1a2b3c4-dirty', null];
    expect(romStateSchema.parse({ ...good, adapterFw: fw }).adapterFw).toEqual(fw);
    expect(romStateSchema.parse(good).adapterFw).toBeUndefined();
    expect(romStateSchema.safeParse({ ...good, adapterFw: ['not a version'] }).success).toBe(false);
    expect(romStateSchema.safeParse({ ...good, adapterFw: ['0.2.0', '0.2.0', '0.2.0'] }).success).toBe(false);
  });
  it('takes the adapters\' firmware update states, null where there is nothing to say, and works without them', () => {
    const st = ['staged 0.2.1+gabc1234', null];
    expect(romStateSchema.parse({ ...good, adapterFwState: ['updating 40%', 'due'] }).adapterFwState).toEqual(['updating 40%', 'due']);
    expect(romStateSchema.parse({ ...good, adapterFwState: st }).adapterFwState).toEqual(st);
    expect(romStateSchema.parse({ ...good, adapterFwState: ['failed: the new firmware did not start', 'needs SWD install'] })
      .adapterFwState).toEqual(['failed: the new firmware did not start', 'needs SWD install']);
    expect(romStateSchema.parse(good).adapterFwState).toBeUndefined();
    expect(romStateSchema.safeParse({ ...good, adapterFwState: ['x'.repeat(65)] }).success).toBe(false);
    expect(romStateSchema.safeParse({ ...good, adapterFwState: ['current', 'current', 'current'] }).success).toBe(false);
  });
  it('accepts no job', () => {
    expect(romStateSchema.parse({ ...good, job: null }).job).toBeNull();
  });
  it('takes an empty board: -1 for running and default', () => {
    const empty = { ...good, images: [], running: -1, default: -1, job: { seq: 5, ok: true, error: null, index: null } };
    expect(romStateSchema.parse(empty)).toEqual(empty);
    expect(romStateSchema.safeParse({ ...good, running: -2 }).success).toBe(false);
  });
  it('rejects more than 32 images', () => {
    const images = Array.from({ length: 33 }, () => ({ size: 262144, crc: 'abcdef01', ver: null, rev: null }));
    expect(romStateSchema.safeParse({ ...good, images }).success).toBe(false);
    expect(romStateSchema.safeParse({ ...good, images: images.slice(0, 32) }).success).toBe(true);
  });
  it('lower-cases an upper-case crc', () => {
    const r = romStateSchema.parse({ ...good, images: [{ size: 262144, crc: 'FC24AE0D', ver: null, rev: null }] });
    expect(r.images[0].crc).toBe('fc24ae0d');
  });
  it('rejects a malformed crc or size', () => {
    expect(romStateSchema.safeParse({ ...good, images: [{ size: 262144, crc: 'xyz', ver: null, rev: null }] }).success).toBe(false);
    expect(romStateSchema.safeParse({ ...good, images: [{ size: 1048576, crc: 'fc24ae0d', ver: null, rev: null }] }).success).toBe(false);
  });
  it('takes "o":1 as a once image, absent as a kept one, and keeps once when a stored state is parsed again', () => {
    const r = romStateSchema.parse({ ...good, images: [{ size: 262144, crc: 'abcdef01', ver: null, rev: null, o: 1 }, good.images[0]] });
    expect(r.images[0]).toEqual({ size: 262144, crc: 'abcdef01', ver: null, rev: null, once: true });
    expect(r.images[1]).toEqual(good.images[0]);
    expect('once' in r.images[1]).toBe(false);
    expect(romStateSchema.parse(r).images[0].once).toBe(true);
    expect(romStateSchema.safeParse({ ...good, images: [{ ...good.images[0], o: 2 }] }).success).toBe(false);
  });
  it('rejects an unknown adapter word or bus', () => {
    expect(romStateSchema.safeParse({ ...good, adapters: ['ok', 'bogus'] }).success).toBe(false);
    expect(romStateSchema.safeParse({ ...good, bus: 8 }).success).toBe(false);
  });
});
