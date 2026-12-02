// Client-safe: no @/db here.
export type RomRow = {
  id: string;
  name: string;
  detectedName: string | null;
  kind: 'kickstart' | 'other';
  ver: number | null;
  rev: number | null;
  size: number;
  /** Which bus it is for: certain only when `busConfirmed`, else a suggestion (its file name, else 16). */
  bus: 16 | 32;
  /**
   * The bus is certain (an official Kickstart, a copy back from a board, or the user said which Amiga it is for). Only
   * then does the ROM ever reach a board: people build their own ROMs, so a name or the contents are no proof.
   */
  busConfirmed: boolean;
  crc32: string;
  sha256: string;
  createdAt: string;
};

/** A job not done this long after it was created becomes 'expired'. */
export const ROM_JOB_EXPIRY_MS = 5 * 60_000;

export type RomJobKind = 'add' | 'remove' | 'arrange' | 'restart' | 'fetch' | 'menu' | 'boot' | 'fwadapter' | 'rescue';
export type RomJobState = 'pending' | 'sent' | 'done' | 'failed' | 'expired';

export type RomJobView = {
  id: string;
  seq: number;
  kind: RomJobKind;
  args: unknown;
  state: RomJobState;
  error: string | null;
  result: unknown;
  /** Made by the system, not a person (the menu re-send after an add): createdBy is null. */
  auto?: boolean;
  createdAt: string;
  doneAt: string | null;
};
