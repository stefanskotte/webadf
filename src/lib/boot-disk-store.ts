import { and, eq, sql } from 'drizzle-orm';
import type { PgUpdateSetSource } from 'drizzle-orm/pg-core';
import { getDb } from '@/db';
import { devices } from '@/db/schema/devices';
import { disks } from '@/db/schema/catalog';
import { diskVersions } from '@/db/schema/disk-history';
import { firmwareAtLeastSql } from '@/lib/display-store';
import { BOOT_DISK_FW, type BootDisk, type BootReport } from '@/lib/boot-disk';
import type { QuickBootReport } from '@/lib/quick-boot';

/**
 * The SET half of the one UPDATE that decides a boot (Disk at startup, see boot-disk.ts). Every expression reads the
 * row's PRE-image under one lock, so a boot is acted on exactly once however many requests carry it:
 *   - `fresh`: the id is neither the stored boot nor the one before it -- the first request of a NEW boot. A late
 *     request from the previous boot (its id is prev_boot_id) is ignored: it neither clears nor moves the ids back.
 *   - DF0 is emptied only on a fresh boot that FOLLOWS a known one (boot_id not null): the first id ever heard from a
 *     board is a baseline, recorded only -- the reboot that installs 1.18.1 runs older firmware's code, which writes
 *     no update mark, and must never be what empties DF0. Then: on "No disk", not an update's reboot, and with a disk
 *     desired -- the same columns and version bump as clearDesired, so the boot's first poll answers with no disk.
 * A reconnect, a server restart or a retried request carries the stored id: nothing moves. DF1 is not touched.
 *
 * A fresh boot also offers again an update still asked for. A board keeps an offer in RAM only, and the server has its ack
 * (acks only rise), so a reboot before the flash left it waiting for an offer that never came, the card on "Requested"
 * until a cancel and a new request moved the cursor (Pillock 2026-11-04). Not on an update's reboot, nor from 'applying' or
 * 'failed': there the board has its own report to make, and a release that reverted must not be flashed again.
 *
 * Quick boot (spec 2026-12-01, "Boot (server side)"): a fresh boot whose request says DF0 came from the slot (qbOn)
 * makes the quick boot disk the desired DF0 when the slot holds ANY version of it -- the pinned sha, the disk's current
 * bytes, or the image of one of its disk_versions rows (an Update the board had not stored before the power cut) -- and
 * the disk row still exists in the device's org (a purged or deleted disk is never adopted). The desired sha is the
 * slot's (qb.slot: what the board is serving), the disk id the quick boot disk's, its game and number read from `disks`
 * now (never stored: a TOSEC merge or a renumbering moves them), with the version bump -- so the server's answer agrees
 * with what the board serves: no swap, no eject. It wins over "No disk" (the person asked for this disk at every
 * power-on), and needs no baseline: the board itself says the slot was used.
 * The same expression records quick_boot_boot_sha256 (the slot's sha on a boot from it, null on any other fresh boot):
 * readDesired's read-only lock is "quick_boot_on and desired_sha256 = quick_boot_boot_sha256", so an Update or Remove
 * during the session does not make the server call writable what the board still write-protects.
 */
export function bootPatch(boot: BootReport, qb?: QuickBootReport | null): PgUpdateSetSource<typeof devices> {
  const fresh = sql`(${devices.bootId} is distinct from ${boot.id} and ${devices.prevBootId} is distinct from ${boot.id})`;
  const empty = sql`(${fresh} and ${devices.bootId} is not null and ${devices.bootDisk} = 'empty'
    and ${boot.ota ? sql`false` : sql`true`} and ${devices.desiredSha256} is not null)`;
  const reoffer = sql`(${fresh} and ${boot.ota ? sql`false` : sql`true`} and ${devices.desiredFirmwareVersion} is not null
    and ${devices.firmwareUpdateState} is distinct from 'applying' and ${devices.firmwareUpdateState} is distinct from 'failed')`;
  // The slot's sha is bound as a parameter only when the board says DF0 came from it; '' (an empty slot) never matches.
  const slot = qb && qb.on && qb.slot !== '' ? qb.slot : null;
  const ofQbDisk = sql`${disks.id} = ${devices.quickBootDiskId} and ${disks.orgId} = ${devices.orgId}`;
  const quick = slot !== null
    ? sql`(${fresh} and ${devices.quickBootDiskId} is not null
        and exists (select 1 from ${disks} where ${ofQbDisk})
        and (${devices.quickBootSha256} = ${slot}
          or exists (select 1 from ${disks} where ${ofQbDisk} and ${disks.sha256} = ${slot})
          or exists (select 1 from ${diskVersions} where ${diskVersions.diskId} = ${devices.quickBootDiskId}
            and ${diskVersions.orgId} = ${devices.orgId} and ${diskVersions.imageSha256} = ${slot})))`
    : sql`false`;
  const set = <T, Q>(col: T, qcol: Q) => sql`case when ${quick} then ${qcol} when ${empty} then null else ${col} end`;
  return {
    firmwareInstructionVersion: sql`case when ${reoffer} then ${devices.firmwareInstructionVersion} + 1 else ${devices.firmwareInstructionVersion} end`,
    bootId: sql`case when ${fresh} then ${boot.id} else ${devices.bootId} end`,
    prevBootId: sql`case when ${fresh} then ${devices.bootId} else ${devices.prevBootId} end`,
    desiredSha256: set(devices.desiredSha256, slot === null ? sql`null` : sql`${slot}`),
    desiredGameId: set(devices.desiredGameId, sql`(select ${disks.gameId} from ${disks} where ${ofQbDisk})`),
    desiredDiskNo: set(devices.desiredDiskNo, sql`(select ${disks.diskNo} from ${disks} where ${ofQbDisk})`),
    desiredDiskId: set(devices.desiredDiskId, devices.quickBootDiskId),
    desiredSetAt: sql`case when ${quick} or ${empty} then now() else ${devices.desiredSetAt} end`,
    desiredVersion: sql`case when ${quick} or ${empty} then ${devices.desiredVersion} + 1 else ${devices.desiredVersion} end`,
    quickBootBootSha256: sql`case when ${quick} then ${slot === null ? sql`null` : sql`${slot}`} when ${fresh} then null
      else ${devices.quickBootBootSha256} end`,
  };
}

/**
 * Quick boot (spec 2026-12-01): what the slot holds, whether DF0 came from it, and the bench timing, as the board said
 * them (?qb=&qbOn=&qbT=). A request without `qb` (undefined) comes from firmware that cannot hold one (or rolled back):
 * not capable. A malformed `qb` (null, parseQuickBoot) is ignored -- nothing about the slot is guessed.
 */
export function quickBootReportPatch(qb: QuickBootReport | null | undefined): PgUpdateSetSource<typeof devices> {
  if (qb) return { quickBootReported: qb.slot, quickBootOn: qb.on, quickBootTiming: qb.timing };
  return qb === undefined ? { quickBootReported: null, quickBootOn: false } : {};
}

/**
 * The tap's call (the poll's is touchLastSeen, which carries the same patch): decide the boot, before the tap mounts.
 * Quick boot: a tap that is a power-on's first request carries the same ?qb=&qbAck=&qbOn=&qbT= as the poll, so the
 * slot is adopted here too (the tap's own mount then follows, as before: a deliberate mount wins). Only a tap that sent
 * `qb` records it -- an absent one is not taken for "not capable" here; the poll decides that.
 */
export async function noteBoot(deviceId: string, boot: BootReport, qb?: QuickBootReport | null): Promise<void> {
  await getDb().update(devices)
    .set({ lastSeenAt: new Date(), ...(qb ? quickBootReportPatch(qb) : {}), ...bootPatch(boot, qb) })
    .where(eq(devices.id, deviceId));
}

/**
 * One org-scoped conditional UPDATE (the saveDisplay pattern): "No disk" needs the firmware that names its boot, by
 * the REPORTED version, in the WHERE -- a report landing between a read and the write cannot slip it through. "Last
 * disk" is what every board does anyway and is never refused.
 */
export async function saveBootDisk(
  orgId: string, deviceId: string, mode: BootDisk,
): Promise<'ok' | 'not_found' | 'firmware_too_old'> {
  const db = getDb();
  const scope = and(eq(devices.id, deviceId), eq(devices.orgId, orgId));
  const [row] = await db.update(devices)
    .set({ bootDisk: mode })
    .where(and(scope, mode === 'empty' ? firmwareAtLeastSql(BOOT_DISK_FW) : sql`true`))
    .returning({ id: devices.id });
  if (row) return 'ok';
  const [owned] = await db.select({ id: devices.id }).from(devices).where(scope).limit(1);
  return owned ? 'firmware_too_old' : 'not_found';
}
