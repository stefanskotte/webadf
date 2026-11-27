// The ROM boards' job queue: create (with the refusals), deliver in the poll, list. (Imports @/db: never from a
// client component.)
import { and, desc, eq, gt, inArray, lt, sql } from 'drizzle-orm';
import { getDb } from '@/db';
import { devices } from '@/db/schema/devices';
import { romJobs, roms } from '@/db/schema/roms';
import { stableId } from '@/lib/ingest';
import { romBoardOnline } from './board';
import { romJobArgsSchemas } from './job-wire';
import type { RomJobKind, RomJobView } from './types';

export type { RomJobKind, RomJobView } from './types';

/** A job not done this long after it was created becomes 'expired'. */
export const ROM_JOB_EXPIRY_MS = 5 * 60_000;

export type RomJobRefusal =
  | 'not_found' | 'not_rom' | 'offline' | 'amiga_off' | 'bus_mismatch' | 'no_room' | 'restart_32_later' | 'bad_args' | 'running';

const KINDS = Object.keys(romJobArgsSchemas) as RomJobKind[];

function toView(r: typeof romJobs.$inferSelect): RomJobView {
  return {
    id: r.id, seq: r.seq, kind: r.kind as RomJobKind, args: r.args, state: r.state as RomJobView['state'],
    error: r.error, result: r.result, createdAt: r.createdAt.toISOString(), doneAt: r.doneAt?.toISOString() ?? null,
  };
}

export async function createRomJob(
  orgId: string, userId: string | null, deviceId: string, kind: RomJobKind, args: unknown, now: Date = new Date(),
): Promise<{ ok: true; job: RomJobView } | { ok: false; reason: RomJobRefusal }> {
  const db = getDb();
  const [dev] = await db.select({
    kind: devices.kind, lastSeenAt: devices.lastSeenAt, romState: devices.romState,
  }).from(devices).where(and(eq(devices.id, deviceId), eq(devices.orgId, orgId))).limit(1);
  if (!dev) return { ok: false, reason: 'not_found' };
  if (dev.kind !== 'rom') return { ok: false, reason: 'not_rom' };

  if (!KINDS.includes(kind)) return { ok: false, reason: 'bad_args' };
  const parsed = romJobArgsSchemas[kind].safeParse(args);
  if (!parsed.success) return { ok: false, reason: 'bad_args' };
  const a = parsed.data as Record<string, unknown>;

  const online = romBoardOnline(dev, now);
  if (!online.ok) return { ok: false, reason: online.reason };
  const st = dev.romState!;   // online implies a report

  if (kind === 'add') {
    const [rom] = await db.select({ size: roms.size, bus: roms.bus }).from(roms)
      .where(and(eq(roms.orgId, orgId), eq(roms.sha256, a.sha256 as string)));
    if (!rom || rom.size !== a.size) return { ok: false, reason: 'bad_args' };
    if (rom.bus !== st.bus || a.bus !== st.bus) return { ok: false, reason: 'bus_mismatch' };
    if ((a.size as number) > st.free) return { ok: false, reason: 'no_room' };
  } else if (kind === 'remove') {
    const run = st.images[st.running];
    if (run && run.crc === a.crc && run.size === a.size) return { ok: false, reason: 'running' };
  } else if (kind === 'restart' && st.bus === 32) {
    return { ok: false, reason: 'restart_32_later' };
  }

  // seq = max+1 per device. The device row is locked first so two concurrent creates cannot take the same seq.
  const job = await db.transaction(async (tx) => {
    await tx.select({ id: devices.id }).from(devices).where(eq(devices.id, deviceId)).for('update');
    const [{ next }] = await tx.select({ next: sql<number>`coalesce(max(${romJobs.seq}), 0) + 1` })
      .from(romJobs).where(eq(romJobs.deviceId, deviceId));
    const [row] = await tx.insert(romJobs).values({
      id: stableId('rjob', orgId, deviceId, crypto.randomUUID()),
      orgId, deviceId, seq: Number(next), kind, args: parsed.data, state: 'pending', createdBy: userId, createdAt: now,
    }).returning();
    await tx.update(devices).set({ romJobVersion: sql`${devices.romJobVersion} + 1` }).where(eq(devices.id, deviceId));
    return row;
  });
  return { ok: true, job: toView(job) };
}

/**
 * The job the poll should deliver: expire what is older than 5 minutes (pending or sent), then the lowest
 * pending/sent job above `romAck`, marked sent when first delivered.
 */
export async function nextRomJob(
  deviceId: string, romAck: number, now: Date = new Date(),
): Promise<{ seq: number; kind: RomJobKind; args: object } | null> {
  const db = getDb();
  await db.update(romJobs).set({ state: 'expired', doneAt: now })
    .where(and(
      eq(romJobs.deviceId, deviceId), inArray(romJobs.state, ['pending', 'sent']),
      lt(romJobs.createdAt, new Date(now.getTime() - ROM_JOB_EXPIRY_MS)),
    ));
  const [row] = await db.select().from(romJobs)
    .where(and(eq(romJobs.deviceId, deviceId), inArray(romJobs.state, ['pending', 'sent']), gt(romJobs.seq, romAck)))
    .orderBy(romJobs.seq).limit(1);
  if (!row) return null;
  if (row.state === 'pending') {
    await db.update(romJobs).set({ state: 'sent', sentAt: now })
      .where(and(eq(romJobs.id, row.id), eq(romJobs.state, 'pending')));
  }
  return { seq: row.seq, kind: row.kind as RomJobKind, args: row.args as object };
}

export async function listRomJobs(orgId: string, deviceId: string, limit = 20): Promise<RomJobView[]> {
  const rows = await getDb().select().from(romJobs)
    .where(and(eq(romJobs.orgId, orgId), eq(romJobs.deviceId, deviceId)))
    .orderBy(desc(romJobs.seq)).limit(limit);
  return rows.map(toView);
}
