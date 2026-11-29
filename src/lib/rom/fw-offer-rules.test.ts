import { describe, it, expect } from 'vitest';
import { decideRomOffer, newestRealRelease, ROM_UPDATE_BUDGET, type RomOfferBoard } from './fw-offer-rules';
import { buildRegistry, type ReleaseRef } from '@/lib/firmware-state';
import type { FirmwareInstruction } from '@/lib/mount';

const rel = (version: string, sequence: number, notes: string | null = null, signatureFormat = 2): ReleaseRef => ({
  version, sequence, semver: version.split('+')[0], security: false, notes, signatureFormat,
});
const R1 = rel('0.2.0+gaaa1111', 1);
const R2 = rel('0.2.1+gbbb2222', 2);
const T3 = rel('0.2.2+gccc3333', 3, 'TEST build: bench');
const reg = buildRegistry([R1, R2]);
const regT = buildRegistry([R1, R2, T3]);

const board = (over: Partial<RomOfferBoard> = {}): RomOfferBoard => ({
  updateProtocol: 1, firmwareVersion: R1.version, desiredFirmwareVersion: null,
  firmwareUpdateState: null, firmwareUpdateError: null, ...over,
});

describe('decideRomOffer: the automatic main board offer', () => {
  it('a board behind the newest release, able to update, is offered it with no request', () => {
    expect(decideRomOffer(board(), reg)).toEqual({ offer: R2, why: 'behind' });
  });

  it('a board without updateProtocol (before OTA) is never offered', () => {
    expect(decideRomOffer(board({ updateProtocol: null }), reg).offer).toBeNull();
    expect(decideRomOffer(board({ updateProtocol: 0 }), reg).why).toBe('cannot_update');
  });

  it('nothing published: nothing offered', () => {
    expect(decideRomOffer(board(), buildRegistry([])).why).toBe('nothing_released');
  });

  it('an offer equal to the reported version is done', () => {
    expect(decideRomOffer(board({ firmwareVersion: R2.version }), reg).why).toBe('current');
    // ...even with the target still set (recordStatus clears it on the same report)
    expect(decideRomOffer(board({ firmwareVersion: R2.version, desiredFirmwareVersion: R2.version }), reg).why).toBe('current');
  });

  it('a release already offered is not offered again, while it runs or after it failed', () => {
    for (const st of [null, 'queued', 'downloading', 'applying', 'failed']) {
      expect(decideRomOffer(board({ desiredFirmwareVersion: R2.version, firmwareUpdateState: st }), reg).why).toBe('offered');
    }
  });

  it('a release the board reported reverted is never re-offered: the failure stands with its target', () => {
    // recordStatus keeps "failed" while the target is set (failedStands), so the revert is read with its release.
    const reverted = board({
      desiredFirmwareVersion: R2.version, firmwareUpdateState: 'failed', firmwareUpdateError: 'reverted: the new firmware did not confirm itself',
    });
    expect(decideRomOffer(reverted, reg).why).toBe('offered');
  });

  it("the board's own refusal of a release that failed on it is read even after its target was cleared", () => {
    const refused = board({ firmwareUpdateState: 'failed', firmwareUpdateError: `refused: release ${R2.version} failed on this board` });
    expect(decideRomOffer(refused, reg).why).toBe('failed_here');
    // A failure of an OLDER release is no reason to hold back a newer one.
    const older = board({ firmwareUpdateState: 'failed', firmwareUpdateError: `refused: release ${R1.version} failed on this board` });
    expect(decideRomOffer(older, reg).offer).toEqual(R2);
  });

  it('the next release after a failed one is a new offer', () => {
    const R4 = rel('0.2.3+gddd4444', 4);
    const d = board({ desiredFirmwareVersion: R2.version, firmwareUpdateState: 'failed', firmwareUpdateError: 'reverted: x' });
    expect(decideRomOffer(d, buildRegistry([R1, R2, R4])).offer).toEqual(R4);
  });

  it('never re-targets a board mid-flash', () => {
    expect(decideRomOffer(board({ desiredFirmwareVersion: R1.version, firmwareUpdateState: 'downloading' }), reg).why).toBe('in_flight');
    expect(decideRomOffer(board({ firmwareUpdateState: 'applying' }), reg).why).toBe('in_flight');
  });

  it('a TEST build is never offered by itself: the newest REAL release is', () => {
    expect(newestRealRelease(regT)).toEqual(R2);
    expect(decideRomOffer(board(), regT)).toEqual({ offer: R2, why: 'behind' });
    expect(decideRomOffer(board({ firmwareVersion: R2.version }), regT).why).toBe('current');
  });

  it('a board on a TEST build newer than the release is left there', () => {
    expect(decideRomOffer(board({ firmwareVersion: T3.version }), regT).why).toBe('ahead');
  });

  it('a TEST build someone asked for stands: the older real release does not replace it', () => {
    expect(decideRomOffer(board({ desiredFirmwareVersion: T3.version }), regT).why).toBe('asked_newer');
  });

  it('an older request is replaced by the newest release', () => {
    const R0 = rel('0.1.9+g0000000', 0);
    expect(decideRomOffer(board({ firmwareVersion: '0.1.0+gold', desiredFirmwareVersion: R0.version }), buildRegistry([R0, R1, R2])).offer).toEqual(R2);
  });

  it('a build the registry never saw: offered only when its semver is older', () => {
    expect(decideRomOffer(board({ firmwareVersion: '0.1.0+g1234567' }), reg).offer).toEqual(R2);
    expect(decideRomOffer(board({ firmwareVersion: '0.1.0' }), reg).why).toBe('unknown_version');   // no build part
    expect(decideRomOffer(board({ firmwareVersion: '0.2.1+g9999999-dirty' }), reg).why).toBe('unknown_version');
    expect(decideRomOffer(board({ firmwareVersion: '0.3.0+gnew' }), reg).why).toBe('unknown_version');
    expect(decideRomOffer(board({ firmwareVersion: null }), reg).why).toBe('unknown_version');
  });

  it('a release the board cannot verify (signature format 1) is never offered', () => {
    expect(decideRomOffer(board(), buildRegistry([R1, rel('0.2.1+gold', 2, null, 1)])).why).toBe('unverifiable');
  });
});

describe('the poll body budget', () => {
  it('the `update` object of the longest version fits in ROM_UPDATE_BUDGET bytes', () => {
    const worst: FirmwareInstruction = {
      version: `${'9'.repeat(3)}.${'9'.repeat(3)}.${'9'.repeat(3)}+g${'f'.repeat(52)}`.slice(0, 64),
      sequence: 0xffffffff, sha256: 'f'.repeat(64), sizeBytes: 2 * 1024 * 1024,
      signature: `${'A'.repeat(86)}==`, keyId: `wf-${'f'.repeat(16)}`,
    };
    expect(worst.version.length).toBe(64);
    expect(Buffer.byteLength(JSON.stringify({ update: worst }))).toBeLessThanOrEqual(ROM_UPDATE_BUDGET);
  });
});
