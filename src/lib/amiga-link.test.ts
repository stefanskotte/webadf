import { describe, expect, it } from 'vitest';
import { asLinkPrefer, servingBoard } from './amiga-link';

// romnet spec phase 5, rule 2: which board of a linked pair serves the Amiga.
const rom = { id: 'r', kind: 'rom', online: true, rx: 'c' };
const flo = { id: 'f', kind: 'floppy', online: true, rx: 'c' };
describe('servingBoard', () => {
  it('auto: the faster link (the wifirom) when both can', () => {
    expect(servingBoard(rom, flo, 'auto')).toBe('r');
    expect(servingBoard(flo, rom, 'auto')).toBe('r');
  });
  it('the person\'s choice wins when both can', () => {
    expect(servingBoard(rom, flo, 'floppy')).toBe('f');
    expect(servingBoard(flo, rom, 'rom')).toBe('r');
  });
  it('the other serves when the preferred one is offline', () => {
    expect(servingBoard({ ...rom, online: false }, flo, 'auto')).toBe('f');
    expect(servingBoard(rom, { ...flo, online: false }, 'floppy')).toBe('r');
  });
  it('the other serves while it holds Transfer and the preferred one does not (a board that does not stand back)', () => {
    expect(servingBoard({ ...rom, rx: 'r' }, flo, 'auto')).toBe('f');
    expect(servingBoard({ ...rom, rx: null }, flo, 'auto')).toBe('f');
  });
  it('the preferred one keeps it when neither holds Transfer, or both are offline', () => {
    expect(servingBoard({ ...rom, rx: '-' }, { ...flo, rx: 'u' }, 'auto')).toBe('r');
    expect(servingBoard({ ...rom, online: false }, { ...flo, online: false }, 'auto')).toBe('r');
  });
  it('reads an unknown preference as auto', () => {
    expect(asLinkPrefer('rom')).toBe('rom');
    expect(asLinkPrefer('x')).toBe('auto');
    expect(asLinkPrefer(null)).toBe('auto');
  });
});
