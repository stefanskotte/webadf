// The server half of a ROM board's automatic main board update (fw-offer-rules.ts has the rule). (Imports @/db: never
// from a client component.)
import { and, eq, sql } from 'drizzle-orm';
import { getDb } from '@/db';
import { devices } from '@/db/schema/devices';
import { listReleases } from '@/lib/firmware-releases';
import { buildRegistry } from '@/lib/firmware-state';
import { decideRomOffer, type RomOffer } from './fw-offer-rules';
import { isRomOnly } from '@/lib/device-kind';

/**
 * After a ROM board's status report: point it at the newest real wifirom release when it is behind (decideRomOffer),
 * exactly as the floppy's Update request does -- the target, a bump of the instruction cursor (the poll's wake and the
 * `update` it then carries), and a clean update state -- but with no user (desired_firmware_set_by_user_id null).
 *
 * A compare-and-set on the target it read: a request that landed meanwhile (someone asking for a TEST build on the
 * bench, a cancel) is left alone and the next report decides again. Returns the decision, for the caller's log and the
 * tests. A floppy board is never touched (its updates are asked for, never automatic).
 */
export async function offerRomFirmware(deviceId: string, now: Date = new Date()): Promise<RomOffer | null> {
  const db = getDb();
  const [d] = await db.select({
    orgId: devices.orgId, kind: devices.kind,
    updateProtocol: devices.updateProtocol, firmwareVersion: devices.firmwareVersion,
    desiredFirmwareVersion: devices.desiredFirmwareVersion, desiredFirmwareSetAt: devices.desiredFirmwareSetAt,
    firmwareUpdateState: devices.firmwareUpdateState, firmwareUpdateError: devices.firmwareUpdateError,
  }).from(devices).where(eq(devices.id, deviceId)).limit(1);
  if (!d || !isRomOnly(d.kind)) return null;   // a ROM main board only: a combined board is on the combo line, updated by request
  // A board that cannot update needs no registry read (the common case for a board before OTA).
  if (!d.updateProtocol || d.updateProtocol < 1) return { offer: null, why: 'cannot_update', latest: null };

  const decision = decideRomOffer(d, buildRegistry(await listReleases(d.orgId, 'rom')), now.getTime());
  if (!decision.offer) return decision;

  // A retry (the same release after a transient failure) is the same write: a new set time, a new cursor (the board's
  // wake), the failure cleared.
  const sameTarget = d.desiredFirmwareVersion === null
    ? sql`${devices.desiredFirmwareVersion} is null`
    : eq(devices.desiredFirmwareVersion, d.desiredFirmwareVersion);
  await db.update(devices).set({
    desiredFirmwareVersion: decision.offer.version,
    desiredFirmwareSetAt: now,
    desiredFirmwareSetByUserId: null,
    firmwareInstructionVersion: sql`${devices.firmwareInstructionVersion} + 1`,
    firmwareUpdateState: null,
    firmwareUpdateError: null,
  }).where(and(
    eq(devices.id, deviceId), eq(devices.kind, 'rom'), sameTarget,
    // Never mid-flash, whatever this read saw: the board's state may have moved since.
    sql`${devices.firmwareUpdateState} is distinct from 'downloading'`,
    sql`${devices.firmwareUpdateState} is distinct from 'applying'`,
  ));
  return decision;
}
