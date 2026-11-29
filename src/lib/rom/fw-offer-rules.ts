// Whether the server offers a ROM board's main board a firmware release by itself (wifirom OTA plan, Task 5).
// Pure and client-safe (no @/db): fw-offer.ts reads the row and writes the offer; the card reads the same words.
//
// The user's rule (2026-11-29): "a uf2 file for initial install on the mainboard, rest should just be applied
// automatically". So, unlike the floppy (an Update click, password-confirmed), every ROM board that can update
// (updateProtocol 1) and runs a version behind the newest REAL wifirom release is offered it with no request. The offer
// rides the floppy's machinery unchanged: desired_firmware_version plus a bump of the instruction cursor, which the
// poll answers with its `update` object (readFirmwareInstruction), and completion is the board REPORTING the version
// (recordStatus clears the target then). A TEST build is never offered by itself: only a board someone asked for it
// (the floppy's request route, open to the bench orgs that see TEST builds), or once an admin promotes it to a release.
import { semverOf } from '@/lib/firmware-version';
import { isTestBuild } from '@/lib/firmware-github-release';
import type { ReleaseRef, Registry } from '@/lib/firmware-state';

export interface RomOfferBoard {
  updateProtocol: number | null;
  firmwareVersion: string | null;
  desiredFirmwareVersion: string | null;
  firmwareUpdateState: string | null;
  firmwareUpdateError: string | null;
}

export type RomOfferWhy =
  | 'cannot_update'      // no updateProtocol: a main board from before OTA (one USB install brings it)
  | 'nothing_released'   // no real wifirom release this org may see
  | 'unverifiable'       // a release the board cannot verify (signature format 1) is never offered
  | 'current'            // it runs the newest release: done
  | 'offered'            // that release is already its target (on its way, or failed: never offered again)
  | 'failed_here'        // the board said this release failed on it (a revert, or its own record refusing it)
  | 'in_flight'          // downloading or applying something: never re-targeted mid-flash
  | 'ahead'              // it runs that release or a newer one (a promoted or bench TEST build)
  | 'asked_newer'        // someone asked it for that release or a newer one (a TEST build on the bench)
  | 'unknown_version'    // nothing reported, or a build of the same or a newer semver than any release (a bench build)
  | 'behind';            // offer it

export type RomOffer = { offer: ReleaseRef; why: 'behind' } | { offer: null; why: Exclude<RomOfferWhy, 'behind'> };

/** The newest release of the registry that is not a TEST build: what every board is offered by itself. */
export function newestRealRelease(reg: Registry): ReleaseRef | null {
  return reg.ordered.find((r) => !isTestBuild(r.notes)) ?? null;
}

function semverParts(v: string | null): number[] | null {
  const s = v ? semverOf(v) : null;
  return s ? s.split('.').map(Number) : null;
}

function semverBelow(a: number[], b: number[]): boolean {
  for (let i = 0; i < 3; i++) if (a[i] !== b[i]) return a[i] < b[i];
  return false;
}

/**
 * The release to offer this board now, or null with why not. `reg` is the wifirom line as the board's org sees it
 * (listReleases(orgId, 'rom'), TEST builds included for a bench org: they rank what it runs or was asked for).
 */
export function decideRomOffer(d: RomOfferBoard, reg: Registry): RomOffer {
  if (!d.updateProtocol || d.updateProtocol < 1) return { offer: null, why: 'cannot_update' };
  const latest = newestRealRelease(reg);
  if (!latest) return { offer: null, why: 'nothing_released' };
  if ((latest.signatureFormat ?? 1) < 2) return { offer: null, why: 'unverifiable' };
  // An offer equal to what the board reports is done (recordStatus clears the target when the board reports it).
  if (d.firmwareVersion === latest.version) return { offer: null, why: 'current' };
  // Already its target: on its way, or failed. A failed release is never offered again (the board refuses it anyway,
  // "refused: release <v> failed on this board"): the next release is a new offer.
  if (d.desiredFirmwareVersion === latest.version) return { offer: null, why: 'offered' };
  // The failure outlived its target (a cancel cleared it): the board's own words still name the release.
  if (d.firmwareUpdateState === 'failed' && d.firmwareUpdateError?.includes(latest.version)) {
    return { offer: null, why: 'failed_here' };
  }
  if (d.firmwareUpdateState === 'downloading' || d.firmwareUpdateState === 'applying') return { offer: null, why: 'in_flight' };
  const running = d.firmwareVersion ? reg.byVersion.get(d.firmwareVersion) : undefined;
  if (running && running.sequence >= latest.sequence) return { offer: null, why: 'ahead' };
  const asked = d.desiredFirmwareVersion ? reg.byVersion.get(d.desiredFirmwareVersion) : undefined;
  if (asked && asked.sequence >= latest.sequence) return { offer: null, why: 'asked_newer' };
  if (!running) {
    // A build the registry never saw: behind only when its semver is older than the release's (a board installed from
    // a pre-release build of an older line). The same or a newer semver is a bench build: left alone.
    const have = semverParts(d.firmwareVersion);
    const want = semverParts(latest.version);
    if (!have || !want || !semverBelow(have, want)) return { offer: null, why: 'unknown_version' };
  }
  return { offer: latest, why: 'behind' };
}

/** The poll body's `update` object must stay small (the main board's BODY_MAX is 8192 with a menu job beside it). */
export const ROM_UPDATE_BUDGET = 512;
