// Quick boot (spec docs/superpowers/specs/2026-12-01-quick-boot-design.md): one disk a board keeps in its own flash and
// puts in DF0 at every power-on, before Wi-Fi, read-only, until someone removes it. The slot is normally empty.
//
// No database import here: the device card (a client component) uses the wording below. The writes are in
// quick-boot-store.ts; the poll records what the board says through touchLastSeen (mount.ts), and bootPatch
// (boot-disk-store.ts) makes the quick boot disk the desired DF0 on a boot that came from the slot.

/** What a quick-boot board says on every poll (THE CONTRACT, spec "Protocol"). */
export interface QuickBootReport {
  /** What the slot holds right now: a sha256 (64 lowercase hex), or '' for an empty slot (`qb=0`). */
  slot: string;
  /** The last quickBoot.version the board received (0 after a boot); null = absent or malformed (never woken). */
  ack: number | null;
  /** DF0 was loaded from the slot at this power-on (`qbOn=1`). */
  on: boolean;
  /** `qbT`: `<ready>.<first>` ms from reset, only with `qbOn`; null otherwise or when malformed. */
  timing: string | null;
}

const SHA_RE = /^[0-9a-f]{64}$/;
const ACK_RE = /^\d{1,10}$/;
const TIMING_RE = /^\d{1,10}\.\d{1,10}$/;

/**
 * `?qb=&qbAck=&qbOn=&qbT=` from a poll URL. Null = a board that sends no `qb` (no quick boot firmware), or a `qb` that
 * is neither `0` nor a lowercase sha256 -- ignored, like parseBoot ignores a malformed boot id: never guess what the
 * slot holds. The other three are ignored on their own when malformed: a bad `qbAck` reads as absent (the hold is not
 * woken for quick boot -- it could never be acknowledged), a bad `qbT` as none.
 */
export function parseQuickBoot(params: URLSearchParams): QuickBootReport | null {
  const qb = params.get('qb');
  if (qb === null) return null;
  let slot: string;
  if (qb === '0') slot = '';
  else if (SHA_RE.test(qb)) slot = qb;
  else return null;
  const ackRaw = params.get('qbAck');
  const ack = ackRaw !== null && ACK_RE.test(ackRaw) && Number(ackRaw) <= 0x7fffffff ? Number(ackRaw) : null;
  const on = params.get('qbOn') === '1';
  const t = params.get('qbT');
  const timing = on && t !== null && TIMING_RE.test(t) ? t : null;
  return { slot, ack, on, timing };
}

/** The row's quick boot columns the card reads (queries.ts DeviceListItem). */
export interface QuickBootView {
  /** quick_boot_reported: null = the board never sent `qb` (not capable). */
  quickBootReported: string | null;
  quickBootOn: boolean;
  quickBootSha256: string | null;
  quickBootDiskId: string | null;
  quickBootTitle: string | null;
  quickBootDiskNo: number | null;
  /** The slot's sha DF0 was loaded with at this power-on (quick_boot_boot_sha256), null when it did not use the slot. */
  quickBootBootSha256: string | null;
  /** The pinned disk's current sha differs from the pinned one: a newer version exists. */
  quickBootNewer: boolean;
  desiredSha256: string | null;
}

/** The board can hold a quick boot disk: it has said what its slot holds at least once. */
export const quickBootCapable = (d: Pick<QuickBootView, 'quickBootReported'>): boolean => d.quickBootReported !== null;

/**
 * DF0 holds the quick boot disk this power-on: the board loaded it from the slot, and the disk asked for is still the
 * one it loaded (quick_boot_boot_sha256) -- the same test as readDesired's read-only lock, so the card and the board
 * agree even after an Update or Remove during the session.
 */
export const quickBootMounted = (d: Pick<QuickBootView, 'quickBootOn' | 'quickBootBootSha256' | 'desiredSha256'>): boolean =>
  d.quickBootOn && d.quickBootBootSha256 !== null && d.desiredSha256 === d.quickBootBootSha256;

export type QuickBootRow =
  | { kind: 'empty' }
  | { kind: 'set'; title: string; state: 'saving' | 'stored'; stateText: string; newer: boolean };

/** The card's Quick boot row: empty, or the disk with whether the board has stored it yet. */
export function quickBootRow(d: QuickBootView): QuickBootRow {
  if (d.quickBootSha256 === null) return { kind: 'empty' };
  const title = `${d.quickBootTitle ?? 'Unknown'}${d.quickBootDiskNo !== null ? ` · disk ${d.quickBootDiskNo}` : ''}`;
  const stored = d.quickBootReported === d.quickBootSha256;
  return {
    kind: 'set', title, state: stored ? 'stored' : 'saving',
    stateText: stored ? 'Stored on board' : 'Saving to board…', newer: d.quickBootNewer,
  };
}

/** DF0's mounted line while it holds the quick boot disk (spec "Mounted badge"). */
export const QUICK_BOOT_MOUNTED = 'Quick boot · read-only';

/** The original drive is DF0 (rev C): the board is not, so the slot cannot boot (spec "Original drive (rev C)"). */
export const QUICK_BOOT_ORIG_NOTE = 'Boots only when the board is DF0. The original drive is DF0 now.';

/** Why Set / Update / Remove was refused, in words. */
export function quickBootRefusal(error: string | undefined): string {
  switch (error) {
    case 'not_capable': return 'This board’s firmware cannot hold a quick boot disk.';
    case 'empty': return 'Put a disk in the drive first.';
    case 'driver_disk': return 'The PaulaNET driver disk cannot be the quick boot disk.';
    case 'none': return 'No quick boot disk is set.';
    case 'not_found': return 'The board or the disk was not found.';
    default: return 'The server refused the change.';
  }
}
