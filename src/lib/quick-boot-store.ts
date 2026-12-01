import { and, eq, inArray, isNotNull, sql } from 'drizzle-orm';
import { getDb } from '@/db';
import { devices } from '@/db/schema/devices';
import { disks, entitlements, games } from '@/db/schema/catalog';
import { diskVersions } from '@/db/schema/disk-history';
import { DC_TITLE_MAX } from '@/lib/device-limits';
import { boardDiskLabel } from '@/lib/disk-label';
import { isDriverDisk } from '@/lib/paulanet-disk';

// Quick boot's writes and the poll's read (spec docs/superpowers/specs/2026-12-01-quick-boot-design.md; wording and
// parsing in quick-boot.ts). Every change moves quick_boot_version, the cursor the board echoes as ?qbAck=: the poll
// wakes on any difference and carries the whole state, and the board acts on the state, never on the cursor.

/** `quickBoot` as it rides every poll body to a board that sent `qb` (THE CONTRACT). */
export interface QuickBootWire {
  version: number;
  /** null: the slot must be empty. */
  sha256: string | null;
  /** '' with sha256 null: the contract's fields are strings, so an empty slot sends empty ones, never null. */
  diskId: string;
  /** Bounded like readDesired's `game` / `label`: the board's poll buffer is fixed (device-limits.ts). */
  title: string;
  label: string;
}

/**
 * The poll's `quickBoot` (delivery path only, never per tick). Not org-scoped: the caller is the device itself. The
 * title and label are joined org-scoped on the row's own org, the entitlement on its whole key (as readDesired does):
 * another tenant's file name for shared bytes never reaches this board.
 */
export async function readQuickBootForPoll(deviceId: string): Promise<QuickBootWire | null> {
  const [r] = await getDb()
    .select({
      version: devices.quickBootVersion,
      sha256: devices.quickBootSha256,
      diskId: devices.quickBootDiskId,
      title: games.title,
      label: disks.label,
      sourceFilename: entitlements.sourceFilename,
    })
    .from(devices)
    .leftJoin(games, and(eq(games.id, devices.quickBootGameId), eq(games.orgId, devices.orgId)))
    .leftJoin(disks, and(eq(disks.id, devices.quickBootDiskId), eq(disks.orgId, devices.orgId)))
    .leftJoin(entitlements, and(eq(entitlements.sha256, devices.quickBootSha256), eq(entitlements.orgId, devices.orgId)))
    .where(eq(devices.id, deviceId))
    .limit(1);
  if (!r) return null;
  if (r.sha256 === null) return { version: r.version, sha256: null, diskId: '', title: '', label: '' };
  return {
    version: r.version,
    sha256: r.sha256,
    diskId: r.diskId ?? '',
    title: (r.title ?? 'Unknown').slice(0, DC_TITLE_MAX),
    label: boardDiskLabel({ label: r.label, sourceFilename: r.sourceFilename }),
  };
}

export type QuickBootOutcome =
  | { ok: true; version: number }
  // not_found: the board is not this org's (or does not exist) -- indistinguishable, as everywhere here.
  // not_capable: the board has never sent `qb`. empty: no disk in DF0 (Set), or no quick boot disk (Update: 'none').
  | { ok: false; reason: 'not_found' | 'not_capable' | 'empty' | 'driver_disk' | 'none' };

/** The disk_versions seq whose image is `sha` (the newest one), 0 for a disk with no history yet. */
const versionOf = (diskId: string, sha: string) => sql<number>`coalesce((
  select max(${diskVersions.seq}) from ${diskVersions}
  where ${diskVersions.diskId} = ${diskId} and ${diskVersions.imageSha256} = ${sha}), 0)`;

/**
 * "Set as quick boot disk": the disk desired in DF0 at the version desired there (ruling: a later save to the disk does
 * not change the emergency copy). One conditional UPDATE: the WHERE re-checks the disk read a moment before is still
 * the one asked for in DF0, and the board still capable, so a mount landing between the read and the write cannot slip
 * another disk in.
 */
export async function setQuickBoot(orgId: string, deviceId: string): Promise<QuickBootOutcome> {
  const db = getDb();
  const scope = and(eq(devices.id, deviceId), eq(devices.orgId, orgId));
  const [r] = await db
    .select({
      reported: devices.quickBootReported, desiredSha256: devices.desiredSha256, desiredDiskId: devices.desiredDiskId,
      diskId: disks.id, gameId: disks.gameId, diskNo: disks.diskNo,
    })
    .from(devices)
    .leftJoin(disks, and(eq(disks.id, devices.desiredDiskId), eq(disks.orgId, devices.orgId)))
    .where(scope)
    .limit(1);
  if (!r) return { ok: false, reason: 'not_found' };
  if (r.reported === null) return { ok: false, reason: 'not_capable' };
  if (isDriverDisk(r.desiredSha256)) return { ok: false, reason: 'driver_disk' };
  if (r.desiredSha256 === null || r.diskId === null || r.gameId === null || r.diskNo === null) {
    return { ok: false, reason: 'empty' };
  }
  const [u] = await db.update(devices)
    .set({
      quickBootSha256: r.desiredSha256,
      quickBootDiskId: r.diskId,
      quickBootGameId: r.gameId,
      quickBootDiskNo: r.diskNo,
      quickBootDiskVersion: versionOf(r.diskId, r.desiredSha256),
      quickBootVersion: sql`${devices.quickBootVersion} + 1`,
    })
    .where(and(scope, isNotNull(devices.quickBootReported),
      eq(devices.desiredDiskId, r.diskId), eq(devices.desiredSha256, r.desiredSha256)))
    .returning({ version: devices.quickBootVersion });
  // The drive changed under the click: say so in the same words as an empty drive (the card refreshes).
  return u ? { ok: true, version: u.version } : { ok: false, reason: 'empty' };
}

/**
 * "Update": re-pin the quick boot disk at its newest version. Nothing moves (and the cursor stays) when it already is.
 * Conditional on the pin read a moment before, like Set.
 */
export async function updateQuickBoot(orgId: string, deviceId: string): Promise<QuickBootOutcome> {
  const db = getDb();
  const scope = and(eq(devices.id, deviceId), eq(devices.orgId, orgId));
  const [r] = await db
    .select({
      version: devices.quickBootVersion, pinned: devices.quickBootSha256,
      diskId: disks.id, head: disks.sha256, gameId: disks.gameId, diskNo: disks.diskNo,
    })
    .from(devices)
    .leftJoin(disks, and(eq(disks.id, devices.quickBootDiskId), eq(disks.orgId, devices.orgId)))
    .where(scope)
    .limit(1);
  if (!r) return { ok: false, reason: 'not_found' };
  if (r.pinned === null || r.diskId === null || r.head === null || r.gameId === null || r.diskNo === null) {
    return { ok: false, reason: 'none' };
  }
  if (r.head === r.pinned) return { ok: true, version: r.version };
  const [u] = await db.update(devices)
    .set({
      quickBootSha256: r.head,
      quickBootGameId: r.gameId,
      quickBootDiskNo: r.diskNo,
      quickBootDiskVersion: versionOf(r.diskId, r.head),
      quickBootVersion: sql`${devices.quickBootVersion} + 1`,
    })
    .where(and(scope, eq(devices.quickBootSha256, r.pinned), eq(devices.quickBootDiskId, r.diskId)))
    .returning({ version: devices.quickBootVersion });
  return u ? { ok: true, version: u.version } : { ok: false, reason: 'none' };
}

const CLEARED = {
  quickBootSha256: null, quickBootDiskId: null, quickBootGameId: null, quickBootDiskNo: null, quickBootDiskVersion: null,
  quickBootVersion: sql`${devices.quickBootVersion} + 1`,
} as const;

/**
 * "Remove": the slot must be empty (the poll sends `sha256: null`, the board erases its header). The cursor moves only
 * when a disk was set -- a second Remove is a no-op, never a wake.
 */
export async function removeQuickBoot(orgId: string, deviceId: string): Promise<QuickBootOutcome> {
  const db = getDb();
  const scope = and(eq(devices.id, deviceId), eq(devices.orgId, orgId));
  const [u] = await db.update(devices).set(CLEARED)
    .where(and(scope, isNotNull(devices.quickBootSha256)))
    .returning({ version: devices.quickBootVersion });
  if (u) return { ok: true, version: u.version };
  const [owned] = await db.select({ version: devices.quickBootVersion }).from(devices).where(scope).limit(1);
  return owned ? { ok: true, version: owned.version } : { ok: false, reason: 'not_found' };
}

/**
 * A deleted disk leaves the slots that hold it (disk-delete.ts): the board's fetch would 404 once the entitlement goes,
 * and a boot from the slot would name a disk row that no longer exists (readDesired would answer "no disk" and DF0 would
 * be ejected under the Amiga). Deleting the disk is the person removing it. Returns the boards' names.
 */
export async function clearQuickBootHolders(orgId: string, diskIds: string[]): Promise<string[]> {
  if (diskIds.length === 0) return [];
  const rows = await getDb().update(devices).set(CLEARED)
    .where(and(eq(devices.orgId, orgId), inArray(devices.quickBootDiskId, diskIds)))
    .returning({ name: devices.name });
  return rows.map((r) => r.name);
}
