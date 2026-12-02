// Rev D's floppy power on the card (devices.floppy_power, status "floppy":{"power":bool}). Both values in words (a
// board without the sense says nothing: null). Client-safe.

/** The card's Power fact: where the board's 5 V comes from; null for a board that can't tell. */
export function floppyPowerText(power: boolean | null | undefined): string | null {
  if (power === null || power === undefined) return null;
  return power ? 'From the floppy power connector' : 'Floppy power off: running from the ROM socket';
}
