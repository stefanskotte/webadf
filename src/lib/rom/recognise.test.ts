import { describe, expect, it } from 'vitest';
import { KNOWN_ROMS } from './known-roms';
import { busFromName, crc32, machineFromName, recogniseRom } from './recognise';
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

  it('knows the official 32-bit Kickstarts (WinUAE list) and the 16-bit ones', () => {
    expect(KNOWN_ROMS['6c9b07d2']).toEqual({ name: 'Kickstart 3.0 (A1200)', bus: 32 });   // 3.0 A1200
    expect(KNOWN_ROMS['2b653371'].bus).toBe(32);                                            // 3.2.1 A1200
    expect(KNOWN_ROMS['1e62d4a5'].bus).toBe(32);                                            // CD32 3.1
    expect(KNOWN_ROMS['e0f37258'].bus).toBe(32);                                            // 1.3 A3000 (SK)
    expect(KNOWN_ROMS['43b0df7b'].bus).toBe(16);                                            // 2.05 A600HD
    expect(KNOWN_ROMS['fc24ae0d']).toEqual({ name: 'Kickstart 3.1 (A500/A600/A2000)', bus: 16 });
  });

  it('takes an unknown ROM\'s bus from its file name, else 16', () => {
    const img = makeTestRom({ ver: 46, rev: 143, size: 524288 });
    expect(recogniseRom(img, 'kick.a1200.46.rom').bus).toBe(32);
    expect(recogniseRom(img, 'Kickstart v3.1 rev 40.70 (1993)(Commodore)(A4000T).rom').bus).toBe(32);
    expect(recogniseRom(img, 'cd32-kick.rom').bus).toBe(32);
    expect(recogniseRom(img, 'my-a500-build.rom').bus).toBe(16);
    expect(recogniseRom(img).bus).toBe(16);
    expect(busFromName('A12000')).toBeNull();          // a whole token only
    expect(busFromName('xa4000y')).toBeNull();
    expect(machineFromName('Kickstart 3.1 (A4000T).rom')).toEqual({ bus: 32, machine: 'A4000T' });
    expect(machineFromName('kick.cd32')).toEqual({ bus: 32, machine: 'CD32' });
    expect(machineFromName('A500 build')).toBeNull();
    expect(machineFromName(null)).toBeNull();
  });

  it('a known crc\'s bus is certain (busKnown); a name\'s or the default is only a suggestion', () => {
    const img = makeTestRom({ ver: 46, rev: 143, size: 524288 });
    expect(recogniseRom(img, 'kick.a1200.46.rom')).toMatchObject({ bus: 32, busKnown: false });
    expect(recogniseRom(img)).toMatchObject({ bus: 16, busKnown: false });
    KNOWN_ROMS[crc32(img)] = { name: 'Test ROM', bus: 32 };
    try {
      // The official list wins over whatever the file is called.
      expect(recogniseRom(img, 'my-a500.rom')).toMatchObject({ bus: 32, busKnown: true });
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
