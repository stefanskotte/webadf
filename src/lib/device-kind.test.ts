import { describe, it, expect } from 'vitest';
import { asDeviceKind, hasFloppy, hasRom, isRomOnly, FLOPPY_KINDS, ROM_KINDS } from './device-kind';

describe('device kind helpers', () => {
  it('a floppy has a drive and no ROM host', () => {
    expect(hasFloppy('floppy')).toBe(true);
    expect(hasRom('floppy')).toBe(false);
    expect(isRomOnly('floppy')).toBe(false);
  });

  it('a ROM main board hosts ROMs and has no drive', () => {
    expect(hasFloppy('rom')).toBe(false);
    expect(hasRom('rom')).toBe(true);
    expect(isRomOnly('rom')).toBe(true);
  });

  it('a combined board is both, and not ONLY a ROM board', () => {
    expect(hasFloppy('combo')).toBe(true);
    expect(hasRom('combo')).toBe(true);
    expect(isRomOnly('combo')).toBe(false);
  });

  it('null, undefined and unknown kinds read as a floppy (the column default)', () => {
    for (const k of [null, undefined, '', 'wat']) {
      expect(asDeviceKind(k)).toBe('floppy');
      expect(hasFloppy(k)).toBe(true);
      expect(hasRom(k)).toBe(false);
    }
  });

  it('the SQL kind lists agree with the predicates', () => {
    expect([...FLOPPY_KINDS].every(hasFloppy)).toBe(true);
    expect([...ROM_KINDS].every(hasRom)).toBe(true);
    expect(FLOPPY_KINDS).toContain('combo');
    expect(ROM_KINDS).toContain('combo');
  });
});
