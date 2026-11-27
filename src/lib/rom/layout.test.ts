import { describe, expect, it } from 'vitest';
import { RomLayoutError, hasResetSignature, kickChecksumOk, normaliseRom } from './layout';
import {
  makeTestRom,
  pseudoRandom,
  reverse32,
  splitBytes,
  splitWords,
  swap16,
  swapWords32,
} from './test-rom';

const rom = makeTestRom({ ver: 40, rev: 63, size: 524288 });

describe('normaliseRom', () => {
  it('makeTestRom is a valid Kickstart', () => {
    expect(kickChecksumOk(rom)).toBe(true);
    expect(hasResetSignature(rom)).toBe(true);
  });

  it('keeps a canonical image', () => {
    const r = normaliseRom([{ name: 'k.rom', bytes: rom }]);
    expect(r.image).toEqual(rom);
    expect(r.warnings).toEqual([]);
  });

  it('un-swaps a byte-swapped dump', () => {
    expect(normaliseRom([{ name: 'k.bin', bytes: swap16(rom) }]).image).toEqual(rom);
  });

  it('un-swaps word-swapped and byte-reversed 32-bit dumps', () => {
    expect(normaliseRom([{ name: 'a', bytes: swapWords32(rom) }]).image).toEqual(rom);
    expect(normaliseRom([{ name: 'b', bytes: reverse32(rom) }]).image).toEqual(rom);
  });

  it('joins a 32-bit hi/lo pair in either file order', () => {
    const [hi, lo] = splitWords(rom);
    expect(normaliseRom([{ name: 'hi', bytes: hi }, { name: 'lo', bytes: lo }]).image).toEqual(rom);
    expect(normaliseRom([{ name: 'lo', bytes: lo }, { name: 'hi', bytes: hi }]).image).toEqual(rom);
  });

  it('joins an even/odd byte pair', () => {
    const [even, odd] = splitBytes(rom);
    expect(normaliseRom([{ name: 'e', bytes: even }, { name: 'o', bytes: odd }]).image).toEqual(rom);
  });

  it('refuses 1 MB with the reason', () => {
    expect(() => normaliseRom([{ name: 'x', bytes: new Uint8Array(1 << 20) }])).toThrow(/256 KB and 512 KB/);
    expect(() => normaliseRom([{ name: 'x', bytes: new Uint8Array(1 << 20) }])).toThrow(RomLayoutError);
  });

  it('refuses a pair of unequal files', () => {
    expect(() =>
      normaliseRom([
        { name: 'a', bytes: new Uint8Array(131072) },
        { name: 'b', bytes: new Uint8Array(262144) },
      ]),
    ).toThrow(/same size/);
  });

  it('refuses a pair that gives no valid Kickstart', () => {
    expect(() =>
      normaliseRom([
        { name: 'a', bytes: new Uint8Array(131072) },
        { name: 'b', bytes: new Uint8Array(131072) },
      ]),
    ).toThrow(/no ordering/);
  });

  it('refuses zero or three files', () => {
    expect(() => normaliseRom([])).toThrow(RomLayoutError);
    const f = { name: 'a', bytes: new Uint8Array(262144) };
    expect(() => normaliseRom([f, f, f])).toThrow(RomLayoutError);
  });

  it('refuses an encrypted Amiga Forever image', () => {
    const enc = new Uint8Array(262144 + 11);
    enc.set(new TextEncoder().encode('AMIROMTYPE1'));
    expect(() => normaliseRom([{ name: 'x', bytes: enc }])).toThrow(/Encrypted Amiga Forever ROM: decrypt it first/);
  });

  it('keeps an unrecognisable single file as is, with a warning', () => {
    const junk = pseudoRandom(262144, 7);
    const r = normaliseRom([{ name: 'j', bytes: junk }]);
    expect(r.image).toBe(junk);
    expect(r.warnings.length).toBe(1);
  });

  it('strict: refuses an unrecognisable single file, and a lone half of a split pair, with the reason', () => {
    expect(() => normaliseRom([{ name: 'dir/j.bin', bytes: pseudoRandom(262144, 7) }], { strict: true }))
      .toThrow(/^j\.bin: not a Kickstart image on its own — if it is one half of a split ROM, copy both halves together$/);
    const [hi] = splitWords(rom);   // a 256 KB half of a 512 KB ROM
    expect(() => normaliseRom([{ name: 'hi.bin', bytes: hi }], { strict: true })).toThrow(RomLayoutError);
    // A good image is not affected.
    expect(normaliseRom([{ name: 'k', bytes: rom }], { strict: true }).image).toEqual(rom);
  });

  it('says a 128 KB file is one half of a split ROM', () => {
    const [hi] = splitWords(makeTestRom({ ver: 40, rev: 63, size: 262144 }));
    expect(() => normaliseRom([{ name: 'hi.bin', bytes: hi }])).toThrow(/half of a split ROM/);
  });

  it('warns for Kickstart older than 1.3', () => {
    const old = makeTestRom({ ver: 33, rev: 180, size: 262144 });
    const r = normaliseRom([{ name: 'k', bytes: old }]);
    expect(r.warnings.join(' ')).toMatch(/older than 1\.3/);
  });

  it('warns when the checksum does not add up', () => {
    const bad = makeTestRom({ ver: 40, rev: 63, size: 262144 });
    bad[100] ^= 0xff;
    const r = normaliseRom([{ name: 'k', bytes: bad }]);
    expect(r.image).toEqual(bad);
    expect(r.warnings.join(' ')).toMatch(/checksum does not add up/);
  });
});
