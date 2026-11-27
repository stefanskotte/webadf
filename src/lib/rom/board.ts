// Server side of a ROM board's status report: store its state, settle the job it answered, and say whether it can
// take jobs now. (Imports @/db: never from a client component.)
import { and, eq, inArray, sql } from 'drizzle-orm';
import { getDb } from '@/db';
import { devices } from '@/db/schema/devices';
import { romJobs } from '@/db/schema/roms';
import type { RomState } from './state';

/** A board counts as online when it polled within this long. */
export const ROM_ONLINE_MS = 60_000;

export async function recordRomState(deviceId: string, state: RomState, now: Date = new Date()): Promise<void> {
  const db = getDb();
  await db.update(devices).set({ romState: state, romStateAt: now }).where(eq(devices.id, deviceId));

  const j = state.job;
  if (!j) return;
  // Only a job still waiting on the board; an expired or already settled one stays as it is. The result is
  // merged, never replaced: a fetch job may already carry {romId} from the copy-back upload.
  await db.update(romJobs)
    .set({
      state: j.ok ? 'done' : 'failed',
      error: j.ok ? null : (j.error ?? 'failed'),
      result: sql`coalesce(${romJobs.result}, '{}'::jsonb) || ${JSON.stringify({ index: j.index })}::jsonb`,
      doneAt: now,
    })
    .where(and(eq(romJobs.deviceId, deviceId), eq(romJobs.seq, j.seq), inArray(romJobs.state, ['sent', 'pending'])));
}

export type RomBoardOnline = { ok: true } | { ok: false; reason: 'offline' | 'amiga_off' };

export function romBoardOnline(
  row: { lastSeenAt: Date | null; romState: RomState | null },
  now: Date = new Date(),
): RomBoardOnline {
  if (!row.lastSeenAt || now.getTime() - row.lastSeenAt.getTime() > ROM_ONLINE_MS) return { ok: false, reason: 'offline' };
  // No report yet, or an empty adapter list, is as good as the Amiga being off: nothing can be written.
  const a = row.romState?.adapters;
  if (!a || a.length === 0 || a.some((x) => x !== 'ok')) return { ok: false, reason: 'amiga_off' };
  return { ok: true };
}
