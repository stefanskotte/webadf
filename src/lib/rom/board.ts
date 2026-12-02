// Server side of a ROM board's status report: store its state, settle the job it answered, and say whether it can
// take jobs now. (Imports @/db: never from a client component.)
import { and, eq, gte, inArray, lt, sql } from 'drizzle-orm';
import { getDb } from '@/db';
import { devices } from '@/db/schema/devices';
import { romJobs } from '@/db/schema/roms';
import type { RomState } from './state';
import { ROM_JOB_EXPIRY_MS } from './types';

/** A board counts as online when it polled within this long. */
export const ROM_ONLINE_MS = 60_000;

/**
 * Stores the report and settles the job it answered. Says whether an `add` job was settled done by this report: the
 * caller then sends the boot menu again (menu.ts sendMenuAfterAdd) so the new ROM's name reaches the Amiga.
 */
export async function recordRomState(deviceId: string, state: RomState, now: Date = new Date()): Promise<{ addDone: boolean }> {
  const db = getDb();
  await db.update(devices).set({ romState: state, romStateAt: now }).where(eq(devices.id, deviceId));

  // A sent job the board waits on (jobWait: its image buffer held for now) is marked waiting -- not started, so a Boot
  // once may go again to the board once it has rebooted (jobs.ts nextRomJob) -- until the board says it takes it
  // (jobGo, which it does before starting it: rom_host.c s_mem_go). Nothing else takes the mark back: a report from a
  // rebooted board knows nothing of the wait (review 2026-12-02 round 2 item 4a).
  if (state.jobWait) {
    await db.update(romJobs)
      .set({ result: sql`coalesce(${romJobs.result}, '{}'::jsonb) || '{"waiting":true}'::jsonb` })
      .where(and(eq(romJobs.deviceId, deviceId), eq(romJobs.seq, state.jobWait.seq), eq(romJobs.state, 'sent')));
  }
  if (state.jobGo) {
    await db.update(romJobs)
      .set({ result: sql`${romJobs.result} - 'waiting'` })
      .where(and(eq(romJobs.deviceId, deviceId), eq(romJobs.seq, state.jobGo.seq), eq(romJobs.state, 'sent')));
  }

  const j = state.job;
  if (!j) return { addDone: false };
  // Only a job still waiting on the board; an expired or already settled one stays as it is. One older than the expiry
  // is expired now rather than settled (no poll may have run since it ran out), as listRomJobs already shows it.
  const cutoff = new Date(now.getTime() - ROM_JOB_EXPIRY_MS);
  const waiting = and(eq(romJobs.deviceId, deviceId), eq(romJobs.seq, j.seq), inArray(romJobs.state, ['sent', 'pending']));
  await db.update(romJobs).set({ state: 'expired', doneAt: now }).where(and(waiting, lt(romJobs.createdAt, cutoff)));
  // The result is merged, never replaced: a fetch job may already carry {romId} from the copy-back upload.
  const settled = await db.update(romJobs)
    .set({
      state: j.ok ? 'done' : 'failed',
      error: j.ok ? null : (j.error ?? 'failed'),
      result: sql`coalesce(${romJobs.result}, '{}'::jsonb) || ${JSON.stringify({ index: j.index })}::jsonb`,
      doneAt: now,
    })
    .where(and(waiting, gte(romJobs.createdAt, cutoff)))
    .returning({ kind: romJobs.kind });
  return { addDone: j.ok && settled.some((r) => r.kind === 'add') };
}

export type RomBoardOnline = { ok: true } | { ok: false; reason: 'offline' | 'no_report' | 'amiga_off' | 'adapter_error' };

export function romBoardOnline(
  row: { lastSeenAt: Date | null; romState: RomState | null },
  now: Date = new Date(),
): RomBoardOnline {
  if (!row.lastSeenAt || now.getTime() - row.lastSeenAt.getTime() > ROM_ONLINE_MS) return { ok: false, reason: 'offline' };
  // Online but no status report yet (a freshly paired board): not "Amiga is off", just nothing known to act on.
  if (!row.romState) return { ok: false, reason: 'no_report' };
  // An adapter that answers but not properly (old link firmware, a mismatched pair, LIST failing): not the Amiga being
  // off, and it wins over an unpowered one (switching the Amiga on wouldn't fix it).
  const a = row.romState.adapters;
  if (a.includes('error')) return { ok: false, reason: 'adapter_error' };
  // An empty adapter list is as good as the Amiga being off: nothing can be written.
  if (a.length === 0 || a.some((x) => x !== 'ok')) return { ok: false, reason: 'amiga_off' };
  return { ok: true };
}
