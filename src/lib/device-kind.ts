// What a paired board is made of (devices.kind). Client-safe: no @/db.
//
// Three kinds (combined board spec 2026-12-02 §6, Ruling 2):
// - 'floppy': the WiFiFloppy (the column's default; null/unknown reads as one).
// - 'rom':    the wifirom main board, only a ROM host (no drive).
// - 'combo':  one board that is both (the floppy firmware built with the ROM host): the floppy's card, drives and
//             settings AND the ROM board's section, WIFIROM: volume, jobs and boot menu.
// A site asks one of three questions, and each has its helper: "does it have a drive" (hasFloppy), "does it host ROM
// adapters" (hasRom), or "is it ONLY a ROM board" (isRomOnly: the wifirom main board's own firmware line, its automatic
// main board offer, its chip tile, linking it to a floppy on the same Amiga).

export const DEVICE_KINDS = ['floppy', 'rom', 'combo'] as const;
export type DeviceKind = (typeof DEVICE_KINDS)[number];

/** The kinds with a floppy drive, for SQL filters (`inArray(devices.kind, FLOPPY_KINDS)`). */
export const FLOPPY_KINDS = ['floppy', 'combo'] as const satisfies readonly DeviceKind[];
/** The kinds that host ROM adapters, for SQL filters (`inArray(devices.kind, ROM_KINDS)`). */
export const ROM_KINDS = ['rom', 'combo'] as const satisfies readonly DeviceKind[];

/** A stored kind as one of the three; anything else (null, a value this code predates) is a floppy, the default. */
export function asDeviceKind(kind: string | null | undefined): DeviceKind {
  return kind === 'rom' || kind === 'combo' ? kind : 'floppy';
}

/** A drive the Amiga reads: a floppy or a combined board (and an unknown/absent kind, the column default). */
export function hasFloppy(kind: string | null | undefined): boolean {
  return asDeviceKind(kind) !== 'rom';
}

/** Hosts ROM adapters: a ROM main board or a combined board. */
export function hasRom(kind: string | null | undefined): boolean {
  const k = asDeviceKind(kind);
  return k === 'rom' || k === 'combo';
}

/** Only a ROM main board (no drive at all). */
export function isRomOnly(kind: string | null | undefined): boolean {
  return asDeviceKind(kind) === 'rom';
}
