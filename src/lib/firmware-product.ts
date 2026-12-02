// Which firmware line a release, a board or a publish belongs to. Client-safe: no @/db.
//
// Three lines share the registry (firmware_releases.product, migrations 0065 and 0068): the WiFiFloppy's (`fw-X.Y.Z`),
// the wifirom main board's (`rom-X.Y.Z`, the main board image that carries the adapter's as data) and the combined
// board's (`combo-X.Y.Z`: the floppy firmware built with the ROM host, WF_ROM_HOST=ON; spec 2026-12-02 §6, Ruling 4).
// A board's line is its device kind, and the product's name IS the kind (SQL joins compare
// firmware_releases.product = devices.kind): a floppy is never offered wifirom or combo firmware, a ROM board never a
// floppy's, a combo board only combo releases (every reader filters).
// The product isn't in the signed manifest; the registry, the download route and the board itself each keep them
// apart (a floppy image cannot boot on the main board anyway, and the reverse).

export const FIRMWARE_PRODUCTS = ['floppy', 'rom', 'combo'] as const;
export type FirmwareProduct = (typeof FIRMWARE_PRODUCTS)[number];

/** A device's firmware line: its kind ('floppy' | 'rom' | 'combo'); anything else is a floppy, the column's default. */
export function productOfDevice(kind: string | null | undefined): FirmwareProduct {
  return kind === 'rom' || kind === 'combo' ? kind : 'floppy';
}

/**
 * The lines whose releases count ONE sequence (the signed manifest's anti-rollback number). A board keeps one installed
 * sequence (wifi-floppy fw_state.c) and refuses any offer at or below it (fw_verify.c); the WiFiFloppy and the combined
 * board are the same board, which moves between the two lines (its reports' kind: a floppy built with WF_ROM_HOST=ON
 * becomes combo, and back), so their sequences must never collide or step back across the move -- a board on floppy
 * sequence 149 would refuse every combo release numbered 149 or below. The wifirom main board is a different board: its
 * line counts on its own.
 */
export function sequenceSpace(product: FirmwareProduct): readonly FirmwareProduct[] {
  return product === 'rom' ? ['rom'] : ['floppy', 'combo'];
}

/** `--product` / a stored value, or null when it names no line. */
export function parseProduct(s: string | null | undefined): FirmwareProduct | null {
  return (FIRMWARE_PRODUCTS as readonly string[]).includes(s ?? '') ? (s as FirmwareProduct) : null;
}

/** A line's GitHub release tag prefix: fw-1.2.3 (WiFiFloppy), rom-0.2.0 (wifirom), combo-1.0.0 (combined board). */
export function releaseTagPrefix(product: FirmwareProduct): string {
  return product === 'rom' ? 'rom-' : product === 'combo' ? 'combo-' : 'fw-';
}

/** The private blob path a release's image is stored at. The floppy's predates the product and stays where it is. */
export function releaseBlobPath(product: FirmwareProduct, version: string): string {
  return product === 'floppy' ? `firmware/${version}.bin` : `firmware/${product}/${version}.bin`;
}

/**
 * The one file of a line that is ever a release image (the signed OTA .bin the manifest names). The combined board's
 * is the floppy build's own file name (the same target, built with WF_ROM_HOST=ON): the name alone never tells the
 * two apart, so a publish always names its product (scripts/firmware-release.ts --product).
 */
export function releaseImageName(product: FirmwareProduct): string {
  return product === 'rom' ? 'wifirom_main.bin' : 'wifi_floppy.bin';
}

/** What a line is called on a page. */
export function productLabel(product: FirmwareProduct): string {
  return product === 'rom' ? 'WiFiROM' : product === 'combo' ? 'WiFiFloppy + ROM' : 'WiFiFloppy';
}

/** Whether a floppy-firmware build directory's CMakeCache.txt has the ROM host compiled in (WF_ROM_HOST, spec §1). */
export function buildHasRomHost(cmakeCache: string): boolean {
  const m = /^WF_ROM_HOST(?::[A-Za-z]+)?=(.*)$/m.exec(cmakeCache);
  return m !== null && /^(ON|YES|TRUE|Y|[1-9]\d*)$/i.test(m[1].trim());
}

/**
 * The floppy's and the combined board's images are both wifi_floppy.bin, from the same CMake project: only the build's
 * WF_ROM_HOST option tells them apart. A publish reads it from the build directory's CMakeCache.txt (null when there is
 * none) and refuses an image of the other flavour: a combined image published as a floppy release would be offered to
 * every floppy, and a plain one published as combo would take a combined board's ROM host away. Null when it matches.
 */
export function refuseBuildFlavour(product: 'floppy' | 'combo', cmakeCache: string | null): string | null {
  if (cmakeCache === null) {
    return product === 'combo' ? 'no CMakeCache.txt in the build directory: cannot tell that it was built with WF_ROM_HOST=ON' : null;
  }
  const on = buildHasRomHost(cmakeCache);
  if (product === 'combo' && !on) return 'this build is not combined (WF_ROM_HOST is not ON): it is a plain WiFiFloppy image';
  if (product === 'floppy' && on) return 'this build has the ROM host compiled in (WF_ROM_HOST=ON): publish it with --product combo';
  return null;
}
