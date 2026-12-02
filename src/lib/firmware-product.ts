// Which firmware line a release, a board or a publish belongs to. Client-safe: no @/db.
//
// Four lines share the registry (firmware_releases.product, migrations 0065, 0068 and 0071): the WiFiFloppy's
// (`fw-X.Y.Z`), the wifirom main board's (`rom-X.Y.Z`, the main board image that carries the adapter's as data) and the
// combined board's, one per board (spec 2026-12-02 §6, Ruling 4): `combo-X.Y.Z` the rev B trial's (PIM726, WF_BOARD
// pim726) and `combo-revd-X.Y.Z` rev D's (WF_BOARD revd) -- the floppy firmware built with the ROM host, WF_ROM_HOST=ON,
// one image per board (a wrong one halts and reverts). A board's line is its device kind, and for a combined board its
// reported board too (devices.board, "board":"revd" in its status: combo-revd; anything else, or none: combo):
// productOfDevice here, deviceProductSql for the SQL joins. A floppy is never offered wifirom or combo firmware, a ROM
// board never a floppy's, a combined board only its own board's releases (every reader filters).
// The product isn't in the signed manifest; the registry, the download route and the board itself each keep them
// apart (a floppy image cannot boot on the main board anyway, and the reverse).

export const FIRMWARE_PRODUCTS = ['floppy', 'rom', 'combo', 'combo-revd'] as const;
export type FirmwareProduct = (typeof FIRMWARE_PRODUCTS)[number];
/** The combined board's lines (the floppy firmware with the ROM host), one per board. */
export type ComboProduct = 'combo' | 'combo-revd';
export const COMBO_BOARDS = ['pim726', 'revd'] as const;
export type ComboBoard = (typeof COMBO_BOARDS)[number];

/**
 * A device's firmware line: its kind ('floppy' | 'rom' | 'combo'), a combined board's split by its reported board
 * (devices.board: 'revd' is combo-revd; the trial, or a board that hasn't said, combo); anything else is a floppy, the
 * column's default.
 */
export function productOfDevice(kind: string | null | undefined, board?: string | null): FirmwareProduct {
  if (kind === 'combo') return board === 'revd' ? 'combo-revd' : 'combo';
  return kind === 'rom' ? 'rom' : 'floppy';
}

/**
 * The line a board may be OFFERED (an update, a download): productOfDevice, except a combined board that has not said
 * which board it is (devices.board null, or a value this registry does not know) is offered nothing -- its image
 * would be the trial's guess, and the wrong board's image halts and reverts. Its card still reads its version against
 * productOfDevice's line. SQL twin: deviceOfferProductSql.
 */
export function offerProductOfDevice(kind: string | null | undefined, board?: string | null): FirmwareProduct | null {
  if (kind === 'combo') return (COMBO_BOARDS as readonly string[]).includes(board ?? '') ? comboProduct(board as ComboBoard) : null;
  return productOfDevice(kind, board);
}

/** The combined board's line for a board (WF_BOARD). */
export function comboProduct(board: ComboBoard): ComboProduct { return board === 'revd' ? 'combo-revd' : 'combo'; }
export function isComboProduct(p: FirmwareProduct): p is ComboProduct { return p === 'combo' || p === 'combo-revd'; }

/**
 * The lines whose releases count ONE sequence (the signed manifest's anti-rollback number). A board keeps one installed
 * sequence (wifi-floppy fw_state.c) and refuses any offer at or below it (fw_verify.c); the WiFiFloppy and the combined
 * board are the same board, which moves between the two lines (its reports' kind: a floppy built with WF_ROM_HOST=ON
 * becomes combo, and back), so their sequences must never collide or step back across the move -- a board on floppy
 * sequence 149 would refuse every combo release numbered 149 or below. The wifirom main board is a different board: its
 * line counts on its own.
 */
export function sequenceSpace(product: FirmwareProduct): readonly FirmwareProduct[] {
  return product === 'rom' ? ['rom'] : ['floppy', 'combo', 'combo-revd'];
}

/** `--product` / a stored value, or null when it names no line. */
export function parseProduct(s: string | null | undefined): FirmwareProduct | null {
  return (FIRMWARE_PRODUCTS as readonly string[]).includes(s ?? '') ? (s as FirmwareProduct) : null;
}

/** A line's GitHub release tag prefix: fw-1.2.3 (WiFiFloppy), rom-0.2.0 (wifirom), combo-1.0.0 (the combined board's
 * trial), combo-revd-1.0.0 (rev D's). */
export function releaseTagPrefix(product: FirmwareProduct): string {
  return product === 'floppy' ? 'fw-' : `${product}-`;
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
  return product === 'rom' ? 'WiFiROM' : product === 'combo' ? 'WiFiFloppy + ROM'
    : product === 'combo-revd' ? 'WiFiFloppy + ROM (rev D)' : 'WiFiFloppy';
}

/** Whether a floppy-firmware build directory's CMakeCache.txt has the ROM host compiled in (WF_ROM_HOST, spec §1). */
export function buildHasRomHost(cmakeCache: string): boolean {
  const m = /^WF_ROM_HOST(?::[A-Za-z]+)?=(.*)$/m.exec(cmakeCache);
  return m !== null && /^(ON|YES|TRUE|Y|[1-9]\d*)$/i.test(m[1].trim());
}

/** A combined build's board (CMake WF_BOARD, wifi-floppy/firmware/CMakeLists.txt): its default, pim726, when unset. */
export function buildBoard(cmakeCache: string): ComboBoard | null {
  const m = /^WF_BOARD(?::[A-Za-z]+)?=(.*)$/m.exec(cmakeCache);
  const v = m ? m[1].trim() : 'pim726';
  return (COMBO_BOARDS as readonly string[]).includes(v) ? (v as ComboBoard) : null;
}

/**
 * The floppy's and the combined board's images are all wifi_floppy.bin, from the same CMake project: only the build's
 * WF_ROM_HOST option (and, combined, its WF_BOARD) tells them apart. A publish reads them from the build directory's
 * CMakeCache.txt (null when there is none) and refuses an image of another flavour: a combined image published as a
 * floppy release would be offered to every floppy, a plain one published as combo would take a combined board's ROM host
 * away, and one board's combined image published on the other board's line halts there and reverts. Null when it matches.
 */
export function refuseBuildFlavour(product: 'floppy' | ComboProduct, cmakeCache: string | null): string | null {
  if (cmakeCache === null) {
    return product !== 'floppy' ? 'no CMakeCache.txt in the build directory: cannot tell that it was built with WF_ROM_HOST=ON' : null;
  }
  const on = buildHasRomHost(cmakeCache);
  if (product !== 'floppy' && !on) return 'this build is not combined (WF_ROM_HOST is not ON): it is a plain WiFiFloppy image';
  if (product === 'floppy' && on) return 'this build has the ROM host compiled in (WF_ROM_HOST=ON): publish it with --product combo';
  if (product !== 'floppy') {
    const board = buildBoard(cmakeCache);
    if (board === null) return 'this build names a board this registry does not know (WF_BOARD)';
    if (comboProduct(board) !== product) {
      return `this build is for the ${board} board (WF_BOARD=${board}): publish it with --board ${board} (line ${comboProduct(board)})`;
    }
  }
  return null;
}
