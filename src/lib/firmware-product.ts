// Which firmware line a release, a board or a publish belongs to. Client-safe: no @/db.
//
// Two lines share the registry (firmware_releases.product, migration 0065): the WiFiFloppy's (`fw-X.Y.Z`) and the
// wifirom main board's (`rom-X.Y.Z`, the main board image that carries the adapter's as data). A board's line is its
// device kind: a floppy is never offered wifirom firmware and a ROM board never a floppy's (every reader filters).
// The product isn't in the signed manifest; the registry, the download route and the board itself each keep them
// apart (a floppy image cannot boot on the main board anyway, and the reverse).

export const FIRMWARE_PRODUCTS = ['floppy', 'rom'] as const;
export type FirmwareProduct = (typeof FIRMWARE_PRODUCTS)[number];

/** A device's firmware line: its kind ('floppy' | 'rom'); anything else is a floppy, the column's default. */
export function productOfDevice(kind: string | null | undefined): FirmwareProduct {
  return kind === 'rom' ? 'rom' : 'floppy';
}

/** `--product` / a stored value, or null when it names no line. */
export function parseProduct(s: string | null | undefined): FirmwareProduct | null {
  return (FIRMWARE_PRODUCTS as readonly string[]).includes(s ?? '') ? (s as FirmwareProduct) : null;
}

/** A line's GitHub release tag prefix: fw-1.2.3 (WiFiFloppy), rom-0.2.0 (wifirom). */
export function releaseTagPrefix(product: FirmwareProduct): string {
  return product === 'rom' ? 'rom-' : 'fw-';
}

/** The private blob path a release's image is stored at. The floppy's predates the product and stays where it is. */
export function releaseBlobPath(product: FirmwareProduct, version: string): string {
  return product === 'rom' ? `firmware/rom/${version}.bin` : `firmware/${version}.bin`;
}

/** The one file of a line that is ever a release image (the signed OTA .bin the manifest names). */
export function releaseImageName(product: FirmwareProduct): string {
  return product === 'rom' ? 'wifirom_main.bin' : 'wifi_floppy.bin';
}

/** What a line is called on a page. */
export function productLabel(product: FirmwareProduct): string {
  return product === 'rom' ? 'WiFiROM' : 'WiFiFloppy';
}
