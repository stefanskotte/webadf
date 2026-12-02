import { createHash } from 'node:crypto';
import { and, asc, eq, sql } from 'drizzle-orm';
import { alias } from 'drizzle-orm/pg-core';
import type { getDb } from '@/db';
import { devices } from '@/db/schema/devices';
import { disks, games } from '@/db/schema/catalog';
import { deviceState, isOnline, relative } from '@/lib/device-state';
import { driverBucket } from '@/lib/network-checklist';
import { receiverRunning, type Rx } from '@/lib/send-ui';
import { readNextForDevices, nextInfo, type NextInfo } from '@/lib/next-disk';
import { deviceTitle, linkableGameId } from '@/lib/remote-hidden';
import type { RomState } from '@/lib/rom/state';

/**
 * What every open browser watches to know when to re-render (spec
 * 2026-09-19-live-device-state-design.md). Covers exactly what the pages show
 * about devices and the disks they hold: a change here means some page would
 * render differently, and nothing else changes it.
 */
export interface LiveStateRow {
  id: string; name: string;
  desiredDiskId: string | null; desiredSha256: string | null; desiredVersion: number;
  mountedDiskId: string | null; mountedSha256: string | null; mountedVersion: number | null;
  lastSeenAt: Date | null;
  /** A ROM board's last report (rom boards): the ROM card renders it, so a change refreshes the page. */
  romState?: RomState | null;
  /** romnet from the web app (Board settings reads both): a save moves the fingerprint at once. */
  romNet?: boolean; romNetVersion?: number; romNetPort?: string;
  /** 'floppy' | 'rom' | 'combo' (device-kind.ts): a ROM board has no drive chip in the header (drive-chips.ts). */
  kind?: string;
  // Board server override (fw 1.13.0): page inputs (the device-server line), so in the fingerprint.
  serverCustom: boolean | null; serverTls: string | null;
  diskSha256: string | null; diskWriteProtected: boolean | null;
  // The MOUNTED disk's write-protect, distinct from `diskWriteProtected`
  // above (which is the DESIRED disk's -- what a board is about to be told to
  // hold, not what it already does). The Devices card's bottom tag reads this
  // one, and a flip must reach every open tab the same way a mount does.
  mountedDiskWriteProtected: boolean | null;
  firmwareVersion: string | null;
  // What the Devices tab renders about an update in flight. Increment 1
  // shipped with exactly this gap for the release registry and it had to be
  // fixed in review -- a page input that is not in the fingerprint is a page
  // that silently stops updating itself.
  desiredFirmwareVersion: string | null;
  firmwareUpdateState: string | null;
  // Also page inputs, and also missed the first time: updateProtocol decides
  // whether a checkbox is drawn at all, and firmwareUpdateError is rendered
  // verbatim in the "update failed -- <reason>" line.
  updateProtocol: number | null;
  firmwareUpdateError: string | null;
  lastError: string | null; lastErrorAt: Date | null;
  // What the header's drive chips (DriveChips) render about the MOUNTED disk
  // -- the one the board reported, never the one it was asked for -- plus
  // the desired disk's title for the "loading <title>…" line while a mount
  // is in flight. The layout renders the chips straight from these rows on
  // every page, so each of them is a page input and has to be in the
  // fingerprint below: a rename of the mounted game, or an HFE arriving in
  // place of an ADF, must reach every open tab like a mount does.
  mountedGameId: string | null;
  mountedGameTitle: string | null;
  mountedDiskNo: number | null;
  /** How many disks the mounted disk's game has -- "disk 2" is only worth saying on a multi-disk game. */
  mountedDiskCount: number | null;
  mountedImageFormat: string | null;
  /** With mountedImageFormat, whether the mounted disk is HD (read-only, HD spec §4.3). */
  mountedSizeBytes: number | null;
  desiredGameTitle: string | null;
  /** Only to recognise the default "Device <MAC>" name, which the chip shortens. */
  macAddress: string | null;
  /**
   * What this board's firmware holds and reports, feeding readNextForDevices
   * (next-disk.ts) and its preload verdict (plan R3, nextInfo). Every one of
   * these is a page input for the "Next disk" line the chip and the card both
   * render, so each has to be in the fingerprint below -- the same reasoning
   * as every other field on this row.
   */
  trackMaxBytes: number | null;
  playsHd: boolean;
  preloadSha256: string | null;
  preloadState: string | null;
  /**
   * The Display editor's status line (OLED layouts spec §7): "Applied on the
   * board" / "Waiting for the board" / "The board rejected it", and "Needs
   * firmware 1.7.0 or newer". All page inputs, so all in the fingerprint --
   * the editor updates without a reload when the board acks.
   */
  displayVersion: number;
  displayAppliedVersion: number | null;
  displayError: string | null;
  displayLayouts: boolean | null;
  displayPanel: string;
  /** The DF1 setting and Network readings (plan 2026-10-12 ruling 18): all card inputs. */
  secondDrive: string; secondDriveVersion: number; secondDriveAppliedVersion: number | null;
  /** Fitted as (src/lib/drive-numbers.ts): names the drive in the chips and on the card, so a page input. */
  driveBase: number;
  secondDriveReported: string | null; df1Sha256: string | null;
  netDriverSeenAt: Date | null; netAmigaIp: string | null; netFramesIn: number | null; netFramesOut: number | null;
  /**
   * Also DF1 card inputs, and missed the first time (HANDOFF backlog "DF1 card status does not update
   * live"): the capability picks "Needs firmware ..." vs the real status and enables the select, and the two
   * SEL1 readings are drawn under the setting (SecondDriveReadings). Null = never reported, as the card reads it.
   */
  secondDriveCapable: boolean | null; sel1Wired: boolean | null; df1Seen: boolean | null;
  /** DF1 any disk (spec 2026-10-14 §3.3): the disk mounted into DF1, for the drive menu's DF1 line. Page inputs. */
  df1DiskId: string | null; df1PickSha256: string | null; df1PickTitle: string | null; df1PickDiskNo: number | null;
  /** Send to Amiga (Task 8): the card's line reads the queue (sendVersion moves on every queue change) and the
   *  receiver state. Only whether a connected reading is fresh is tracked, not every rx refresh (R6). */
  sendVersion: number; sendRx: string | null; sendRxAt: Date | null;
  /** Wi-Fi networks (2026-11-15): Board settings' section reads all of these, so each is a page input -- the list
   *  and the setup page's state update without a reload when the board reports. */
  wifiNets: string[] | null; wifiCurrent: number | null; wifiSetupUntil: Date | null;
  wifiSeq: number; wifiAck: number | null; wifiResult: string | null;
  /** Original drive (rev C, 2026-11-19): Board settings' section and Drive numbers read these, so page inputs. */
  origDrive: string; origDriveVersion: number; origDriveAppliedVersion: number; origDriveReported: string | null;
  origDriveCapable: boolean; origDrivePresent: boolean; origDriveActive: boolean;
  /** The computed next-disk verdict for this device, or null (multi-disk plan R3). */
  next: NextInfo | null;
}

/**
 * First 16 hex of a sha-256 over one canonical line per device, ordered by id.
 * `lastSeenAt` itself is NOT in it -- it moves every poll -- only what the
 * pages actually render from it: the online/offline boundary (DevicesPage's
 * header count), and, for any OFFLINE device, the exact "Nm ago" text its
 * card's "last seen" line shows (DeviceCard). That line is not limited to a
 * device stuck 'stale' -- fix round 1 made it render for EVERY offline card
 * (empty and converged included), so the fingerprint has to track the same
 * set or an offline empty/converged card freezes at whatever "Nm ago" it
 * first rendered. Both are derived facts that change only when they would
 * change what is on screen, not every time the clock ticks.
 */
export function liveFingerprint(
  rows: readonly LiveStateRow[],
  now: number,
  /**
   * The newest release's sequence, or 0 when nothing is published -- or, with two firmware lines, both
   * (latestReleaseMarker's "floppy/rom"): either line's publish must move it.
   *
   * /devices renders the firmware verdict from TWO inputs -- the device's
   * reported version (above) and the registry -- and only the first was in
   * here. Publishing a release therefore changed what every open Devices tab
   * should show while leaving the fingerprint identical, so the callout only
   * appeared on a manual reload.
   *
   * REQUIRED, deliberately. It shipped with `= 0`, and the app layout kept
   * calling with two arguments -- so the server-seeded baseline was hashed
   * with 0 while every poll hashed the real sequence, and no two ever matched
   * once a release existed. Every idle tab refreshed itself forever. A
   * default parameter is an ignored input: it lets a stale call site compile
   * and be wrong.
   */
  latestReleaseSequence: number | string,
): string {
  const lines = [...rows]
    .sort((a, b) => (a.id < b.id ? -1 : a.id > b.id ? 1 : 0))
    .map((r) => {
      const state = deviceState(r, now);
      return [
        r.id, r.desiredDiskId ?? '', r.desiredSha256 ?? '', r.desiredVersion,
        r.mountedDiskId ?? '', r.mountedSha256 ?? '', r.mountedVersion ?? '', state,
        r.diskSha256 ?? '', r.diskWriteProtected === null ? '' : String(r.diskWriteProtected),
        r.mountedDiskWriteProtected === null ? '' : String(r.mountedDiskWriteProtected), r.name,
        r.firmwareVersion ?? '',
        r.desiredFirmwareVersion ?? '', r.firmwareUpdateState ?? '',
        r.updateProtocol ?? '', r.firmwareUpdateError ?? '',
        r.lastError ?? '', r.lastErrorAt?.toISOString() ?? '',
        // The drive chips' inputs (see LiveStateRow).
        r.mountedGameId ?? '', r.mountedGameTitle ?? '', r.mountedDiskNo ?? '',
        r.mountedDiskCount ?? '', r.mountedImageFormat ?? '', r.mountedSizeBytes ?? '', r.desiredGameTitle ?? '',
        r.macAddress ?? '',
        r.serverCustom === null ? '' : String(r.serverCustom), r.serverTls ?? '',
        r.displayVersion, r.displayAppliedVersion ?? '', r.displayError ?? '',
        r.displayLayouts === null ? '' : String(r.displayLayouts), r.displayPanel,
        r.next ? `${r.next.diskNo}/${r.next.diskCount}/${r.next.wraps ? 1 : 0}/${r.next.preload ?? ''}` : '',
        r.secondDrive, r.secondDriveVersion, r.secondDriveAppliedVersion ?? '', r.secondDriveReported ?? '', r.driveBase,
        r.df1Sha256 ?? '', driverBucket(r.netDriverSeenAt, now), r.netAmigaIp ?? '',
        // The DF1 pick; the digest too (ruling 1): editing the picked disk's bytes must refresh the card.
        r.df1DiskId ?? '', r.df1PickSha256 ?? '', r.df1PickTitle ?? '', r.df1PickDiskNo ?? '',
        r.secondDriveCapable === true ? '1' : '0',
        r.sel1Wired === null ? '' : String(r.sel1Wired), r.df1Seen === null ? '' : String(r.df1Seen),
        // Not the traffic counters (final review m5): they move on every heartbeat while frames flow, and
        // ruling 18 moves the fingerprint on state transitions only. The card renders whatever it holds.
        r.sendVersion, r.sendRx ?? '',
        r.wifiNets === null ? '' : r.wifiNets.join(','), r.wifiCurrent ?? '', r.wifiSetupUntil?.toISOString() ?? '',
        r.wifiSeq, r.wifiAck ?? '', r.wifiResult ?? '',
        r.origDrive, r.origDriveVersion, r.origDriveAppliedVersion, r.origDriveReported ?? '',
        r.origDriveCapable ? '1' : '0', r.origDrivePresent ? '1' : '0', r.origDriveActive ? '1' : '0',
        receiverRunning({ rx: r.sendRx as Rx | null, rxAt: r.sendRxAt?.getTime() ?? null }, false, now) ? 'fresh' : 'stale',
        isOnline(r.lastSeenAt, now) ? '1' : '0',
        // The ROM card's list, running, default and the answered job; null for a floppy board.
        // Not its diag (ROM link details): counters that move with every status, and ruling 18 moves the fingerprint
        // on state transitions only. The details show what the page holds.
        r.romState ? JSON.stringify({ ...r.romState, diag: undefined }) : '',
        r.romNet ? '1' : '0', r.romNetVersion ?? 0, r.romNetPort ?? '',
        // Every offline card, not just 'stale' -- see the doc comment above.
        isOnline(r.lastSeenAt, now) ? '' : relative(r.lastSeenAt, now),
      ].join('|');
    });
  return createHash('sha256')
    .update(`${lines.length}\n${latestReleaseSequence}\n${lines.join('\n')}`)
    .digest('hex')
    .slice(0, 16);
}

export async function liveStateRows(db: ReturnType<typeof getDb>, orgId: string): Promise<LiveStateRow[]> {
  // A second alias of `disks`, keyed on mountedDiskId rather than
  // desiredDiskId -- the same reasoning as listDevices' own mountedDisk join
  // (src/lib/queries.ts): a device's desired and mounted disks are frequently
  // different rows, and this fingerprint has to notice a write-protect flip
  // on EITHER one.
  const mountedDisk = alias(disks, 'mounted_disk');
  // The two games behind those two disks, for the drive chips' titles.
  // Reached THROUGH the disk rows rather than devices.mountedGameId /
  // desiredGameId: mountedDiskId is the exact row the board reported, and
  // (gameId, diskNo) is not unique, so going via the disk keeps the title,
  // the number and the write-protect all describing one and the same row.
  const mountedGame = alias(games, 'mounted_game');
  const desiredGame = alias(games, 'desired_game');
  const df1Disk = alias(disks, 'df1_disk'); const df1Game = alias(games, 'df1_game');

  const rows = await db
    .select({
      id: devices.id, name: devices.name,
      desiredDiskId: devices.desiredDiskId, desiredSha256: devices.desiredSha256,
      desiredVersion: devices.desiredVersion,
      mountedDiskId: devices.mountedDiskId,
      mountedSha256: devices.mountedSha256, mountedVersion: devices.mountedVersion,
      lastSeenAt: devices.lastSeenAt,
      diskSha256: disks.sha256, diskWriteProtected: disks.writeProtected,
      mountedDiskWriteProtected: mountedDisk.writeProtected,
      firmwareVersion: devices.firmwareVersion,
      desiredFirmwareVersion: devices.desiredFirmwareVersion,
      firmwareUpdateState: devices.firmwareUpdateState,
      updateProtocol: devices.updateProtocol,
      firmwareUpdateError: devices.firmwareUpdateError,
      lastError: devices.lastError, lastErrorAt: devices.lastErrorAt,
      // A hidden remote disk (library sharing, spec §4.1) still shows here -- the drive holds it -- named
      // "<title> (remote)", with no game id: its game page 404s, so the chip offers no "Go to disk".
      mountedGameId: linkableGameId(mountedDisk.gameId, mountedGame),
      mountedGameTitle: deviceTitle(mountedGame),
      mountedDiskNo: mountedDisk.diskNo,
      // Null (not 0) when the join found no disk, so "nothing to count" never
      // reads as "a game with no disks". Org-scoped like every join here.
      mountedDiskCount: sql<number | null>`(
        select case when ${mountedDisk.gameId} is null then null else count(*)::int end
        from disks dc
        where dc.game_id = ${mountedDisk.gameId} and dc.org_id = ${orgId}
      )`,
      mountedImageFormat: mountedDisk.imageFormat,
      mountedSizeBytes: mountedDisk.sizeBytes,
      desiredGameTitle: deviceTitle(desiredGame),
      macAddress: devices.macAddress,
      serverCustom: devices.serverCustom, serverTls: devices.serverTls,
      trackMaxBytes: devices.trackMaxBytes, playsHd: devices.playsHd,
      preloadSha256: devices.preloadSha256, preloadState: devices.preloadState,
      displayVersion: devices.displayVersion,
      displayAppliedVersion: devices.displayAppliedVersion,
      displayError: devices.displayError,
      displayLayouts: devices.displayLayouts,
      displayPanel: devices.displayPanel,
      secondDrive: devices.secondDrive,
      driveBase: devices.driveBase,
      secondDriveVersion: devices.secondDriveVersion,
      secondDriveAppliedVersion: devices.secondDriveAppliedVersion,
      secondDriveReported: devices.secondDriveReported,
      df1Sha256: devices.df1Sha256,
      netDriverSeenAt: devices.netDriverSeenAt,
      netAmigaIp: devices.netAmigaIp,
      netFramesIn: devices.netFramesIn,
      netFramesOut: devices.netFramesOut,
      secondDriveCapable: devices.secondDriveCapable,
      sel1Wired: devices.sel1Wired,
      df1Seen: devices.df1Seen,
      df1DiskId: devices.df1DiskId,
      df1PickSha256: df1Disk.sha256,
      df1PickTitle: deviceTitle(df1Game),
      df1PickDiskNo: df1Disk.diskNo,
      sendVersion: devices.sendVersion, sendRx: devices.sendRx, sendRxAt: devices.sendRxAt,
      wifiNets: devices.wifiNets, wifiCurrent: devices.wifiCurrent, wifiSetupUntil: devices.wifiSetupUntil,
      wifiSeq: devices.wifiSeq, wifiAck: devices.wifiAck, wifiResult: devices.wifiResult,
      origDrive: devices.origDrive, origDriveVersion: devices.origDriveVersion,
      origDriveAppliedVersion: devices.origDriveAppliedVersion, origDriveReported: devices.origDriveReported,
      origDriveCapable: devices.origDriveCapable, origDrivePresent: devices.origDrivePresent,
      origDriveActive: devices.origDriveActive,
      romState: devices.romState,
      romNet: devices.romNet,
      romNetVersion: devices.romNetVersion,
      romNetPort: devices.romNetPort,
      kind: devices.kind,
    })
    .from(devices)
    // Org-scoped on both sides of both joins: without `disks.orgId`, a
    // `desiredDiskId`/`mountedDiskId` that somehow named a disk row in
    // another org (it never should, but nothing at the type level prevents
    // it) would join in that other org's `sha256`/`writeProtected` into THIS
    // org's fingerprint.
    .leftJoin(disks, and(eq(disks.id, devices.desiredDiskId), eq(disks.orgId, orgId)))
    .leftJoin(mountedDisk, and(eq(mountedDisk.id, devices.mountedDiskId), eq(mountedDisk.orgId, orgId)))
    .leftJoin(mountedGame, and(eq(mountedGame.id, mountedDisk.gameId), eq(mountedGame.orgId, orgId)))
    .leftJoin(desiredGame, and(eq(desiredGame.id, disks.gameId), eq(desiredGame.orgId, orgId)))
    .leftJoin(df1Disk, and(eq(df1Disk.id, devices.df1DiskId), eq(df1Disk.orgId, orgId)))
    .leftJoin(df1Game, and(eq(df1Game.id, df1Disk.gameId), eq(df1Game.orgId, orgId)))
    .where(eq(devices.orgId, orgId))
    .orderBy(asc(devices.id));

  // readNextForDevices uses getDb() itself (next-disk.ts) -- `db` above is
  // only for this function's own select, matching every other query here.
  const nexts = await readNextForDevices(orgId, rows);
  return rows.map((r) => ({ ...r, next: nextInfo(nexts.get(r.id), r.preloadSha256, r.preloadState) }));
}
