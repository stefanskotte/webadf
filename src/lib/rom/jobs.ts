// The ROM boards' job queue: create (with the refusals), deliver in the poll, list. (Imports @/db: never from a
// client component.)
import { and, desc, eq, gt, inArray, lt, notInArray, or, sql } from 'drizzle-orm';
import { getDb } from '@/db';
import { devices } from '@/db/schema/devices';
import { romJobs, roms } from '@/db/schema/roms';
import { stableId } from '@/lib/ingest';
import { romBoardOnline } from './board';
import { bootFits } from './card-look';
import { adapterFwUpdatable } from './fw-look';
import { canRescue, romJobArgsSchemas } from './job-wire';
import type { RomJobRefusal } from './job-words';
import { ROM_JOB_EXPIRY_MS, type RomJobKind, type RomJobView } from './types';
import { hasRom } from '@/lib/device-kind';

export type { RomJobKind, RomJobView } from './types';
export type { RomJobRefusal } from './job-words';
export { ROM_JOB_EXPIRY_MS } from './types';

const KINDS = Object.keys(romJobArgsSchemas) as RomJobKind[];

/**
 * `now` given: a job still 'pending' or 'sent' past ROM_JOB_EXPIRY_MS reads as 'expired' (the poll only writes that
 * when the board polls again, so a board that went offline mid-job would otherwise show it waiting forever).
 */
function toView(r: typeof romJobs.$inferSelect, now?: Date): RomJobView {
  const stale = now !== undefined && (r.state === 'pending' || r.state === 'sent')
    && now.getTime() - r.createdAt.getTime() > ROM_JOB_EXPIRY_MS;
  return {
    id: r.id, seq: r.seq, kind: r.kind as RomJobKind, args: r.args, state: stale ? 'expired' : r.state as RomJobView['state'],
    error: r.error, result: r.result, auto: r.createdBy === null, createdAt: r.createdAt.toISOString(), doneAt: r.doneAt?.toISOString() ?? null,
  };
}

/** An arrange's default when it changes the board's (a reorder that keeps the default restarts into nothing new). */
function newDefault(st: NonNullable<typeof devices.$inferSelect['romState']>, d: { crc: string; size: number } | null) {
  const cur = st.images[st.default];
  return d && !(cur && cur.crc === d.crc && cur.size === d.size) ? d : null;
}

/** Run inside the job's transaction, after the device row is locked. */
export type RomJobHooks = {
  /** Args built under the lock (a re-send must read the settings as they are now); replaces `args`, validated again. */
  rebuildArgs?: (tx: Tx) => Promise<unknown>;
  /** Written in the same transaction as the job insert, so settings and job stand or fall together. */
  store?: (tx: Tx) => Promise<void>;
};
type Tx = Parameters<Parameters<ReturnType<typeof getDb>['transaction']>[0]>[0];

export async function createRomJob(
  orgId: string, userId: string | null, deviceId: string, kind: RomJobKind, args: unknown, now: Date = new Date(), hooks: RomJobHooks = {},
): Promise<{ ok: true; job: RomJobView } | { ok: false; reason: RomJobRefusal }> {
  const db = getDb();
  const [dev] = await db.select({
    kind: devices.kind, lastSeenAt: devices.lastSeenAt, romState: devices.romState,
  }).from(devices).where(and(eq(devices.id, deviceId), eq(devices.orgId, orgId))).limit(1);
  if (!dev) return { ok: false, reason: 'not_found' };
  if (!hasRom(dev.kind)) return { ok: false, reason: 'not_rom' };   // a ROM main board or a combined board (device-kind.ts)

  if (!KINDS.includes(kind)) return { ok: false, reason: 'bad_args' };
  if (kind === 'rescue' && !canRescue(dev.kind)) return { ok: false, reason: 'no_swd' };
  const parsed = romJobArgsSchemas[kind].safeParse(args);
  if (!parsed.success) return { ok: false, reason: 'bad_args' };
  const a = parsed.data as Record<string, unknown>;

  const online = romBoardOnline(dev, now);
  if (!online.ok) return { ok: false, reason: online.reason };
  const st = dev.romState!;   // online implies a report
  let out: unknown = parsed.data;   // what is stored and sent (a boot gains the library's crc)

  // Restarting into an image on the board (restart, or making it the default): one the library holds must be confirmed
  // for this board's bus (images placed under the old blanket 16-bit default are not proof). One only on the board, not
  // in the library, goes as before.
  const into = kind === 'restart' && 'crc' in a ? a as { crc: string; size: number }
    : kind === 'arrange' ? newDefault(st, a.default as { crc: string; size: number } | null) : null;
  if (into) {
    const lib = await db.select({ bus: roms.bus, busConfirmed: roms.busConfirmed }).from(roms)
      .where(and(eq(roms.orgId, orgId), eq(roms.crc32, into.crc), eq(roms.size, into.size)));
    if (lib.some((r) => !r.busConfirmed)) return { ok: false, reason: 'bus_unconfirmed' };
    if (lib.some((r) => r.bus !== st.bus)) return { ok: false, reason: 'bus_mismatch' };
  }

  if (kind === 'add') {
    const [rom] = await db.select({ size: roms.size, bus: roms.bus, busConfirmed: roms.busConfirmed }).from(roms)
      .where(and(eq(roms.orgId, orgId), eq(roms.sha256, a.sha256 as string)));
    if (!rom || rom.size !== a.size) return { ok: false, reason: 'bad_args' };
    // Only a ROM whose bus is certain ever reaches a board (a guessed one could be an A1200's on an A500).
    if (!rom.busConfirmed) return { ok: false, reason: 'bus_unconfirmed' };
    if (rom.bus !== st.bus || a.bus !== st.bus) return { ok: false, reason: 'bus_mismatch' };
    if ((a.size as number) > st.free) return { ok: false, reason: 'no_room' };
  } else if (kind === 'remove') {
    const run = st.images[st.running];
    if (run && run.crc === a.crc && run.size === a.size) return { ok: false, reason: 'running' };
  } else if (kind === 'restart' && st.bus === 32) {
    return { ok: false, reason: 'restart_32_later' };
  } else if (kind === 'fwadapter') {
    // Update now: only while an adapter has an update waiting (due, or staged for the next power-on), as the card
    // offers it; the board would answer an up-to-date adapter "nothing due", after costing the Amiga its ROM.
    if (!adapterFwUpdatable(st, 'port' in a ? a.port as 'a' | 'b' : null)) return { ok: false, reason: 'fw_not_due' };
  } else if (kind === 'boot') {
    // Boot once: a ROM of the library, for this board's bus, on a 16-bit board (restart is 16-bit only for now).
    const [rom] = await db.select({ size: roms.size, bus: roms.bus, busConfirmed: roms.busConfirmed, crc32: roms.crc32 }).from(roms)
      .where(and(eq(roms.orgId, orgId), eq(roms.sha256, a.sha256 as string)));
    if (!rom || rom.size !== a.size || (a.crc !== undefined && a.crc !== rom.crc32)) return { ok: false, reason: 'bad_args' };
    if (!rom.busConfirmed) return { ok: false, reason: 'bus_unconfirmed' };
    if (rom.bus !== st.bus || a.bus !== st.bus) return { ok: false, reason: 'bus_mismatch' };
    if (st.bus === 32) return { ok: false, reason: 'restart_32_later' };
    // Not on the board: it needs the room, as the main board counts it (bootFits: the once images it drops first).
    const on = st.images.some((im) => im.crc === rom.crc32 && im.size === rom.size);
    if (!on && !bootFits(st, rom.size)) return { ok: false, reason: 'no_room' };
    // The board is always told the crc: one that holds the image restarts into it without downloading.
    out = { ...(parsed.data as object), crc: rom.crc32 };
  }

  // seq = max+1 per device. The device row is locked first so two concurrent creates cannot take the same seq.
  const job = await db.transaction(async (tx) => {
    await tx.select({ id: devices.id }).from(devices).where(eq(devices.id, deviceId)).for('update');
    const [{ next }] = await tx.select({ next: sql<number>`coalesce(max(${romJobs.seq}), 0) + 1` })
      .from(romJobs).where(eq(romJobs.deviceId, deviceId));
    let data = out;
    if (hooks.rebuildArgs) {
      const again = romJobArgsSchemas[kind].safeParse(await hooks.rebuildArgs(tx));
      if (!again.success) throw new Error('rebuilt job args are invalid');
      data = again.data as typeof data;
    }
    await hooks.store?.(tx);
    // A new menu job supersedes one still waiting: the board only needs the latest settings.
    if (kind === 'menu') {
      await tx.update(romJobs).set({ state: 'expired', doneAt: now })
        .where(and(eq(romJobs.deviceId, deviceId), eq(romJobs.kind, 'menu'), eq(romJobs.state, 'pending')));
    }
    const [row] = await tx.insert(romJobs).values({
      id: stableId('rjob', orgId, deviceId, crypto.randomUUID()),
      orgId, deviceId, seq: Number(next), kind, args: data, state: 'pending', createdBy: userId, createdAt: now,
    }).returning();
    await tx.update(devices).set({ romJobVersion: sql`${devices.romJobVersion} + 1` }).where(eq(devices.id, deviceId));
    return row;
  });
  return { ok: true, job: toView(job) };
}

/** The kinds that restart the Amiga (a Boot once ends in a restart too): delivered again only to the same boot. */
const RESTARTS: RomJobKind[] = ['restart', 'boot'];

/** A board's per-boot id as the poll carries it (`romBoot`): 8 lowercase hex digits. */
export const ROM_BOOT_RE = /^[0-9a-f]{8}$/;

/**
 * The job the poll should deliver: expire what is older than 5 minutes (pending or sent), then the lowest
 * pending/sent job above `romAck`, marked sent when first delivered, with the boot id it went to (result.sentBoot).
 *
 * A restart (or a boot: Boot once restarts the Amiga too) goes out again only to the SAME boot it was sent to: a board that rebooted before acking it must not
 * restart the Amiga a second time (its romAck is in RAM, 0 after a reboot; the restart expires if never reported).
 * The same boot polling again with romAck below the restart's seq never read it (the board reports every job before
 * it polls again; its watch can end a poll before the answer is read), so it gets it again. A board that sends no
 * romBoot (or a garbled one) never gets a sent restart again.
 *
 * Except a Boot once the board was waiting on when it rebooted (round 2 item 4a): a combined board's job that finds the
 * image buffer held by its firmware update waits (jobWait), and that update ends in a reboot. Such a job's row is marked
 * waiting (board.ts recordRomState) from the board's jobWait until its jobGo, and the board starts it only once a
 * report with jobGo was accepted -- so a row still marked waiting is one the board never started: it goes out again to
 * the board's next boot (as add and fetch do), its sentBoot moved to that boot and the mark taken off (a second wait
 * marks it again).
 */
export async function nextRomJob(
  deviceId: string, romAck: number, now: Date = new Date(), romBoot: string | null = null,
): Promise<{ seq: number; kind: RomJobKind; args: object } | null> {
  const db = getDb();
  const boot = romBoot !== null && ROM_BOOT_RE.test(romBoot) ? romBoot : null;
  await db.update(romJobs).set({ state: 'expired', doneAt: now })
    .where(and(
      eq(romJobs.deviceId, deviceId), inArray(romJobs.state, ['pending', 'sent']),
      lt(romJobs.createdAt, new Date(now.getTime() - ROM_JOB_EXPIRY_MS)),
    ));
  const sentRestartToThisBoot = boot !== null
    ? and(eq(romJobs.state, 'sent'), inArray(romJobs.kind, RESTARTS), sql`${romJobs.result}->>'sentBoot' = ${boot}`)
    : undefined;
  const sentRestartNeverStarted = boot !== null
    ? and(eq(romJobs.state, 'sent'), inArray(romJobs.kind, RESTARTS), sql`${romJobs.result}->>'waiting' = 'true'`)
    : undefined;
  const [row] = await db.select().from(romJobs)
    .where(and(
      eq(romJobs.deviceId, deviceId), gt(romJobs.seq, romAck),
      or(
        eq(romJobs.state, 'pending'), and(eq(romJobs.state, 'sent'), notInArray(romJobs.kind, RESTARTS)),
        sentRestartToThisBoot, sentRestartNeverStarted,
      ),
    ))
    .orderBy(romJobs.seq).limit(1);
  if (!row) return null;
  const result = row.result as { sentBoot?: string; waiting?: boolean } | null;
  if (row.state === 'sent' && boot !== null && result?.waiting === true && result.sentBoot !== boot) {
    // A Boot once never started, to the board's next boot: sent to it now (the same-boot rule from here), unmarked.
    await db.update(romJobs).set({
      sentAt: now,
      result: sql`(coalesce(${romJobs.result}, '{}'::jsonb) - 'waiting') || ${JSON.stringify({ sentBoot: boot })}::jsonb`,
    }).where(and(eq(romJobs.id, row.id), eq(romJobs.state, 'sent')));
  }
  if (row.state === 'pending') {
    // Merged, never replaced (recordRomState and the copy-back upload merge into result too).
    await db.update(romJobs).set({
      state: 'sent', sentAt: now,
      ...(boot !== null
        ? { result: sql`coalesce(${romJobs.result}, '{}'::jsonb) || ${JSON.stringify({ sentBoot: boot })}::jsonb` }
        : {}),
    }).where(and(eq(romJobs.id, row.id), eq(romJobs.state, 'pending')));
  }
  return { seq: row.seq, kind: row.kind as RomJobKind, args: row.args as object };
}

/** The board's recent jobs, newest first; one past the expiry reads as 'expired' (toView). */
export async function listRomJobs(orgId: string, deviceId: string, limit = 20, now: Date = new Date()): Promise<RomJobView[]> {
  const rows = await getDb().select().from(romJobs)
    .where(and(eq(romJobs.orgId, orgId), eq(romJobs.deviceId, deviceId)))
    .orderBy(desc(romJobs.seq)).limit(limit);
  return rows.map((r) => toView(r, now));
}

/** listRomJobs for several boards at once (the Devices page): the newest `perBoard` of each. */
export async function listRecentRomJobs(
  orgId: string, deviceIds: string[], perBoard = 10, now: Date = new Date(),
): Promise<Record<string, RomJobView[]>> {
  const lists = await Promise.all(deviceIds.map((id) => listRomJobs(orgId, id, perBoard, now)));
  return Object.fromEntries(deviceIds.map((id, i) => [id, lists[i]]));
}
