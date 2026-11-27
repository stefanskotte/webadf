import { describe, expect, it } from 'vitest';
import { KNOWN_ROMS } from './known-roms';
import { crc32, recogniseRom } from './recognise';
import { makeTestRom, pseudoRandom } from './test-rom';

describe('recogniseRom', () => {
  it('reads ver/rev from a Kickstart', () => {
    const r = recogniseRom(makeTestRom({ ver: 40, rev: 63, size: 524288 }));
    expect(r).toMatchObject({ kind: 'kickstart', ver: 40, rev: 63, bus: 16 });
  });

  it('names a known crc and takes its bus', () => {
    const img = makeTestRom({ ver: 39, rev: 106, size: 524288 });
    KNOWN_ROMS[crc32(img)] = { name: 'Test ROM', bus: 32 };
    try {
      expect(recogniseRom(img)).toMatchObject({ name: 'Test ROM', bus: 32 });
    } finally {
      delete KNOWN_ROMS[crc32(img)];
    }
  });

  it('is kind other without the reset signature', () => {
    const r = recogniseRom(pseudoRandom(262144, 3));
    expect(r).toMatchObject({ kind: 'other', ver: null, rev: null });
  });

  it('re-exports crc32 as 8 lowercase hex', () => {
    expect(crc32(new TextEncoder().encode('123456789'))).toBe('cbf43926');
  });
});
