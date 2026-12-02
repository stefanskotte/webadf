import { describe, it, expect } from 'vitest';
import { floppyPowerText } from './floppy-power';

describe('floppyPowerText', () => {
  it('says both values, and nothing for a board without the sense', () => {
    expect(floppyPowerText(true)).toBe('From the floppy power connector');
    expect(floppyPowerText(false)).toBe('Floppy power off: running from the ROM socket');
    expect(floppyPowerText(null)).toBeNull();
    expect(floppyPowerText(undefined)).toBeNull();
  });
});
