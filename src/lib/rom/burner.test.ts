import { describe, expect, it } from 'vitest';
import { burnerFileName, burnerLayouts, toBurnerLayout } from './burner';

const img = Uint8Array.from([0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88]);

describe('burner layouts (wifirom#5)', () => {
  it('stored is the image itself; swapped swaps each word', () => {
    expect(toBurnerLayout(img, 'stored')).toBe(img);
    expect([...toBurnerLayout(img, 'swapped')]).toEqual([0x22, 0x11, 0x44, 0x33, 0x66, 0x55, 0x88, 0x77]);
  });
  it('hi takes bytes 0-1 of every long, lo bytes 2-3: half the size each, and together they rebuild the image', () => {
    const hi = toBurnerLayout(img, 'hi'), lo = toBurnerLayout(img, 'lo');
    expect([...hi]).toEqual([0x11, 0x22, 0x55, 0x66]);
    expect([...lo]).toEqual([0x33, 0x44, 0x77, 0x88]);
    const back = new Uint8Array(img.length);
    for (let j = 0; j < hi.length; j += 2) back.set([hi[j], hi[j + 1], lo[j], lo[j + 1]], j * 2);
    expect(back).toEqual(img);
  });
  it('offers the halves only for a ROM confirmed 32-bit', () => {
    expect(burnerLayouts(32, true)).toEqual(['stored', 'swapped', 'hi', 'lo']);
    expect(burnerLayouts(32, false)).toEqual(['stored', 'swapped']);
    expect(burnerLayouts(16, true)).toEqual(['stored', 'swapped']);
  });
  it('names the files for what they are, with characters a file system refuses replaced', () => {
    expect(burnerFileName('Kickstart 3.1', 'stored')).toBe('Kickstart 3.1.rom');
    expect(burnerFileName('Kickstart 3.1', 'swapped')).toBe('Kickstart 3.1 (byte-swapped).bin');
    expect(burnerFileName('A/B: test', 'hi')).toBe('A_B_ test (hi).bin');
  });
});
