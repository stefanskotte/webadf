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
  /** When the target was set (the offer, or a request): a transient failure is offered again ROM_RETRY_MS after it. */
  desiredFirmwareSetAt: Date | null;
  firmwareUpdateState: string | null;
  firmwareUpdateError: string | null;
}

export type RomOfferWhy =
  | 'cannot_update'      // no updateProtocol: a main board from before OTA (one USB install brings it)
  | 'nothing_released'   // no real wifirom release this org may see
  | 'unverifiable'       // a release the board cannot verify (signature format 1) is never offered
  | 'current'            // it runs the newest release: done
  | 'offered'            // that release is already its target, on its way
  | 'failed_here'        // the board said this release failed on it (a revert, or its own record refusing it): never again
  | 'retry_later'        // it failed in a way that can heal (download, hash, verify): offered again after ROM_RETRY_MS
  | 'in_flight'          // downloading or applying something: never re-targeted mid-flash
  | 'ahead'              // it runs that release or a newer one (a promoted or bench TEST build)
  | 'asked_newer'        // someone asked it for that release or a newer one (a TEST build on the bench)
  | 'unknown_version'    // nothing reported, or a build of the same or a newer semver than any release (a bench build)
  | 'behind';            // offer it

/**
 * `latest`: the newest real release the rule weighed (null when none), so the card can name it whatever the verdict.
 * `why: 'retry'` is an offer of a release that failed transiently, again.
 */
export type RomOffer =
  | { offer: ReleaseRef; why: 'behind' | 'retry'; latest: ReleaseRef }
  | { offer: null; why: Exclude<RomOfferWhy, 'behind'>; latest: ReleaseRef | null };

/** How long after an offer a transient failure of it waits before the same release is offered again. */
export const ROM_RETRY_MS = 60 * 60_000;

/**
 * A failure that is the release's own fault ON THIS BOARD: it reverted (the new firmware did not keep itself), or the
 * board's bad-release record refused it. Only these block a release for good; anything else (a 404, a hash or
 * signature mismatch, a flash error) may be the server's or the network's and heals by itself.
 */
export function isPermanentFailure(error: string | null): boolean {
  return error !== null && (/^reverted: /.test(error) || /^refused: release \S+ failed on this board$/.test(error));
}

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
export function decideRomOffer(d: RomOfferBoard, reg: Registry, now: number): RomOffer {
  const latest = newestRealRelease(reg);
  const no = (why: Exclude<RomOfferWhy, 'behind'>): RomOffer => ({ offer: null, why, latest });
  if (!d.updateProtocol || d.updateProtocol < 1) return no('cannot_update');
  if (!latest) return no('nothing_released');
  if ((latest.signatureFormat ?? 1) < 2) return no('unverifiable');
  // An offer equal to what the board reports is done (recordStatus clears the target when the board reports it).
  if (d.firmwareVersion === latest.version) return no('current');
  const failed = d.firmwareUpdateState === 'failed';
  if (d.desiredFirmwareVersion === latest.version) {
    if (!failed) return no('offered');   // on its way
    // A revert, or the board's own bad-release record: never this release again (the next release is a new offer).
    if (isPermanentFailure(d.firmwareUpdateError)) return no('failed_here');
    // A download, hash, signature or flash failure may be the server's or the network's: again after a while, so a
    // blob or network problem heals by itself (the board's own record still refuses a release that reverted there).
    const at = d.desiredFirmwareSetAt?.getTime() ?? 0;
    return now - at >= ROM_RETRY_MS ? { offer: latest, why: 'retry', latest } : no('retry_later');
  }
  // The failure outlived its target (a cancel cleared it): the board's own refusal still names the release.
  if (failed && isPermanentFailure(d.firmwareUpdateError) && d.firmwareUpdateError?.includes(latest.version)) {
    return no('failed_here');
  }
  if (d.firmwareUpdateState === 'downloading' || d.firmwareUpdateState === 'applying') return no('in_flight');
  const running = d.firmwareVersion ? reg.byVersion.get(d.firmwareVersion) : undefined;
  if (running && running.sequence >= latest.sequence) return no('ahead');
  const asked = d.desiredFirmwareVersion ? reg.byVersion.get(d.desiredFirmwareVersion) : undefined;
  if (asked && asked.sequence >= latest.sequence) return no('asked_newer');
  if (!running) {
    // A build the registry never saw: behind only when its semver is older than the release's (a board installed from
    // a pre-release build of an older line). The same or a newer semver is a bench build: left alone.
    const have = semverParts(d.firmwareVersion);
    const want = semverParts(latest.version);
    if (!have || !want || !semverBelow(have, want)) return no('unknown_version');
  }
  return { offer: latest, why: 'behind', latest };
}

/** The poll body's `update` object must stay small (the main board's BODY_MAX is 8192 with a menu job beside it). */
export const ROM_UPDATE_BUDGET = 512;
