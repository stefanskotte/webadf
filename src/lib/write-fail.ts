import { z } from 'zod';

/**
 * Disk writes the board lost (fw, 2026-12-20; firmware write_back.h write_fail_add): the status report's
 * "writeFail":{"n":2,"track":133,"why":"partial"}, sent each time the count moves. `n` counts since the board
 * started. The Amiga is never told -- a floppy drive cannot say a write failed -- so this is the only place it shows.
 * Stored in devices.write_fail_* (migration 0073) and shown in the card's "Needs attention" strip for a week.
 */
export const WRITE_FAIL_WHY = [
  'no-disk', 'swapped', 'overflow', 'partial', 'headers', 'wrong-track', 'density', 'queue', 'store',
] as const;
export type WriteFailWhy = (typeof WRITE_FAIL_WHY)[number];

export const writeFailSchema = z.object({
  n: z.number().int().min(1).max(65535),
  track: z.number().int().min(0).max(255),
  why: z.enum(WRITE_FAIL_WHY),
});
export type WriteFail = z.infer<typeof writeFailSchema>;

const WHY_TEXT: Record<WriteFailWhy, string> = {
  'no-disk': 'no disk was in the drive',
  swapped: 'the disk was changed during the write',
  overflow: 'the write was cut short',
  partial: 'not every sector could be read back',
  headers: 'its sectors named different tracks',
  'wrong-track': 'its sectors named another track',
  density: 'it was written for the other density',
  queue: 'too many writes were waiting',
  store: "the board's memory did not take it",
};

/** How long the card keeps showing the newest failure. */
export const WRITE_FAIL_SHOW_MS = 7 * 24 * 3600 * 1000;

/** Track 133 is cylinder 66, side 1: the Amiga's own numbering, which is what tools show. */
function trackText(track: number): string {
  return `track ${track} (cylinder ${Math.floor(track / 2)}, side ${track % 2})`;
}

/**
 * The card's note, or null when there is nothing to say: no failure, or the newest one is over a week old.
 */
export function describeWriteFail(
  f: { count: number | null; track: number | null; why: string | null; at: Date | null }, now: Date | number,
): string | null {
  if (!f.count || f.track === null || !f.at || +now - f.at.getTime() > WRITE_FAIL_SHOW_MS) return null;
  const why = (WRITE_FAIL_WHY as readonly string[]).includes(f.why ?? '')
    ? WHY_TEXT[f.why as WriteFailWhy] : 'the board could not tell why';
  const lost = f.count === 1 ? 'A disk write was lost' : `${f.count} disk writes were lost`;
  return `${lost} since the board last started, the newest on ${trackText(f.track)}: ${why}. `
    + 'The Amiga was not told, so check the files saved then.';
}
