import { beforeEach, describe, expect, it, vi } from 'vitest';
import { PgDialect } from 'drizzle-orm/pg-core';
import type { SQL } from 'drizzle-orm';

// recordStatus's firmware-completion rule (final review I2): a board in its
// TBYB trial runs the new version but has not confirmed it -- it may still
// revert. It says so with firmwareUpdateState "applying", and completion must
// wait for the confirmed boot. The fake db records the ONE update's patch;
// the completion clear is a CASE expression in that patch (compare-and-clear,
// no read-then-write), so "completion considered" == the CASE is present.

let patches: Record<string, unknown>[] = [];
const fakeDb = {
  update: () => ({
    set: (patch: Record<string, unknown>) => {
      patches.push(patch);
      // recordStatus reads the kind back from its write (.returning); other writes just await it.
      return { where: () => Object.assign(Promise.resolve(undefined), { returning: async () => [{ kind: 'floppy' }] }) };
    },
  }),
  select: () => { throw new Error('recordStatus must not read in these cases'); },
};
vi.mock('@/db', () => ({ getDb: () => fakeDb }));

const { recordStatus } = await import('./mount');
const dialect = new PgDialect();
const render = (v: unknown) => dialect.sqlToQuery(v as SQL).sql;

beforeEach(() => { patches = []; });

const base = { mountedSha256: null, firmwareVersion: '1.1.3+gabc', updateProtocol: 1 };

describe('recordStatus firmware completion', () => {
  it('does NOT complete on a trial report (version == desired, state applying)', async () => {
    await recordStatus('dev-1', { ...base, firmwareUpdateState: 'applying', firmwareUpdateError: null });
    expect(patches).toHaveLength(1);
    const p = patches[0];
    // No completion: the desired version is never compared with the reported one. (A report naming its firmware
    // carries the kind, and with it the floppy <-> combo move's clear, kindFlipPatch: a CASE on the kind and the board
    // (a combined board's line is its board's: boardPatch, 2026-12-02).)
    for (const k of ['desiredFirmwareVersion', 'desiredFirmwareSetAt', 'desiredFirmwareSetByUserId'] as const) {
      expect(render(p[k])).toMatch(/^case when \(\(case when "devices"\."kind" = 'combo' then 'floppy' else "devices"\."kind" end\) is distinct from "devices"\."kind" or \(case when "devices"\."kind" in \('floppy', 'combo'\) then null::text else "devices"\."board" end\) is distinct from "devices"\."board"\) then null else "devices"\."desired_firmware_\w+" end$/);
      expect(dialect.sqlToQuery(p[k] as SQL).params).toEqual([]);
    }
    // The trial's own progress still lands, plainly.
    expect(p.firmwareUpdateState).toBe('applying');
    expect(p.firmwareVersion).toBe('1.1.3+gabc');
  });

  it('completes on the confirmed boot (state null), in the single UPDATE', async () => {
    await recordStatus('dev-1', { ...base, firmwareUpdateState: null, firmwareUpdateError: null });
    expect(patches).toHaveLength(1);
    const p = patches[0];
    expect(render(p.desiredFirmwareVersion)).toMatch(/case when .*desired_firmware_version.* = \$1 then null/);
    expect(render(p.firmwareUpdateState)).toMatch(/^case when/);
  });

  it('completes when an older board omits the state field entirely', async () => {
    await recordStatus('dev-1', { ...base });
    expect(render(patches[0].desiredFirmwareVersion)).toMatch(/^case when/);
  });

  it('still completes on a failed report whose version matches (not applying)', async () => {
    await recordStatus('dev-1', { ...base, firmwareUpdateState: 'failed', firmwareUpdateError: 'x' });
    expect(render(patches[0].desiredFirmwareVersion)).toMatch(/^case when/);
  });
});

// trackMaxBytes belongs to the firmware build (psram_image.h TRACK_MAX_BYTES),
// so it does NOT follow the absent-leaves-it-alone rule: a report that names
// a firmware version without it comes from a build too old to know the field
// (a board that rolled back after a failed trial boot) and must fall back to
// the legacy limit, or the mount gate would send it tracks it rejects.
describe('recordStatus trackMaxBytes', () => {
  it('stores the limit a board reports', async () => {
    await recordStatus('dev-1', { ...base, trackMaxBytes: 14_336 });
    expect(patches[0].trackMaxBytes).toBe(14_336);
  });

  it('resets to null (legacy) when a report names its firmware but carries no limit', async () => {
    await recordStatus('dev-1', { ...base });
    expect('trackMaxBytes' in patches[0]).toBe(true);
    expect(patches[0].trackMaxBytes).toBeNull();
  });

  it('leaves the limit alone when a report names no firmware at all', async () => {
    await recordStatus('dev-1', { mountedSha256: null });
    expect('trackMaxBytes' in patches[0]).toBe(false);
  });
});

// playsHd belongs to the firmware BUILD (the drive-ID responder, WF_DRIVE_ID),
// exactly like trackMaxBytes: a report that names its firmware without it is
// a build that cannot answer HD -- older, built with the responder off, or a
// board that reverted a trial boot -- and must stop being sent HD disks.
describe('recordStatus playsHd', () => {
  it('stores what a board reports', async () => {
    await recordStatus('dev-1', { ...base, playsHd: true });
    expect(patches[0].playsHd).toBe(true);
  });

  it('drops to false when a report names its firmware but says nothing about HD (a rollback)', async () => {
    await recordStatus('dev-1', { ...base });
    expect('playsHd' in patches[0]).toBe(true);
    expect(patches[0].playsHd).toBe(false);
  });

  it('leaves the column alone when a report names no firmware at all', async () => {
    await recordStatus('dev-1', { mountedSha256: null });
    expect('playsHd' in patches[0]).toBe(false);
  });
});

// preload (multi-disk spec §3.5, plan ruling R3): what the board's idle slot
// holds. Build-bound like trackMaxBytes/playsHd above -- a report naming its
// firmware but silent on preload comes from a build without the field, and
// must not keep a newer build's claim.
describe('recordStatus preload', () => {
  it('an object stores both columns', async () => {
    await recordStatus('dev-1', { ...base, preload: { sha256: 'b'.repeat(64), state: 'ready' } });
    expect(patches[0].preloadSha256).toBe('b'.repeat(64));
    expect(patches[0].preloadState).toBe('ready');
  });

  it('null stores sha NULL and state "none"', async () => {
    await recordStatus('dev-1', { ...base, preload: null });
    expect(patches[0].preloadSha256).toBeNull();
    expect(patches[0].preloadState).toBe('none');
  });

  it('absent with firmwareVersion present sets both NULL (a build that does not know the field)', async () => {
    await recordStatus('dev-1', { ...base });
    expect('preloadSha256' in patches[0]).toBe(true);
    expect('preloadState' in patches[0]).toBe(true);
    expect(patches[0].preloadSha256).toBeNull();
    expect(patches[0].preloadState).toBeNull();
  });

  it('absent without firmwareVersion leaves both columns untouched', async () => {
    await recordStatus('dev-1', { mountedSha256: null });
    expect('preloadSha256' in patches[0]).toBe(false);
    expect('preloadState' in patches[0]).toBe(false);
  });
});

// OLED layouts spec §7: the capability is build-bound like playsHd; the ack is
// stored as display_applied_version by plain assignment (it can go DOWN when a
// re-paired board resets it), and the reason rides alongside.
describe('recordStatus display layouts', () => {
  it('stores the capability, the ack as displayAppliedVersion, and the error', async () => {
    await recordStatus('dev-1', { ...base, displayLayouts: true, displayVersion: 4, displayError: 'bad' });
    const p = patches[0];
    expect(p.displayLayouts).toBe(true);
    expect(p.displayAppliedVersion).toBe(4);
    expect(p.displayError).toBe('bad');
  });

  it('a report naming its firmware but silent on displayLayouts sets it false', async () => {
    await recordStatus('dev-1', { ...base });
    expect('displayLayouts' in patches[0]).toBe(true);
    expect(patches[0].displayLayouts).toBe(false);
    expect('displayAppliedVersion' in patches[0]).toBe(false);
    expect('displayError' in patches[0]).toBe(false);
  });

  it('a report with no firmwareVersion and no display fields leaves all three alone', async () => {
    await recordStatus('dev-1', { mountedSha256: null });
    expect('displayLayouts' in patches[0]).toBe(false);
  });

  it('stores an ack lower than before as-is (no greatest())', async () => {
    await recordStatus('dev-1', { ...base, displayLayouts: true, displayVersion: 0, displayError: null });
    expect(patches[0].displayAppliedVersion).toBe(0);
    expect(patches[0].displayError).toBeNull();
  });
});

// Final review I2: a board rolled back to 1.8.x reports the disk DF1 serves but no
// secondDrive. The digest is what tells the card DF1 is on, so it must be stored.
describe('recordStatus df1Sha256 from older firmware', () => {
  const sha = 'b'.repeat(64);
  it('stores a reported df1Sha256 even when secondDrive is absent (1.8.x)', async () => {
    await recordStatus('dev-1', { ...base, firmwareVersion: '1.8.1+gabc', df1Sha256: sha });
    expect(patches[0].df1Sha256).toBe(sha);
    expect(patches[0].secondDriveCapable).toBe(false);
  });
  it('clears it only when a report names its firmware and is silent on both', async () => {
    await recordStatus('dev-1', { ...base, firmwareVersion: '1.7.4' });
    expect(patches[0].df1Sha256).toBeNull();
  });
});

describe('recordStatus net (Phase 3)', () => {
  it('stores the net report: seen-at from the driver age, the address, both counters', async () => {
    const before = Date.now();
    await recordStatus('dev-1', { ...base, firmwareVersion: '1.11.0+gabc', secondDrive: 'net',
      net: { driver: 4, amigaIp: '172.16.10.231', framesIn: 12, framesOut: 30 } });
    const p = patches[0];
    expect(p.secondDriveReported).toBe('net');
    expect(p.secondDriveCapable).toBe(true);
    const seen = (p.netDriverSeenAt as Date).getTime();
    expect(seen).toBeGreaterThanOrEqual(before - 4000 - 50);
    expect(seen).toBeLessThanOrEqual(Date.now() - 4000 + 50);
    expect(p.netAmigaIp).toBe('172.16.10.231');
    expect(p.netFramesIn).toBe(12);
    expect(p.netFramesOut).toBe(30);
  });
  it('remembers the last address the board heard, and keeps it when a report has none (R17)', async () => {
    await recordStatus('dev-1', { ...base, firmwareVersion: '1.15.0+gabc', secondDrive: 'net', net: { amigaIp: '172.16.10.237', framesIn: 0, framesOut: 0 } });
    expect(patches[0].netAmigaIpLast).toBe('172.16.10.237');
    await recordStatus('dev-1', { ...base, firmwareVersion: '1.15.0+gabc', secondDrive: 'net', net: { framesIn: 0, framesOut: 0 } });
    expect(patches[1]).not.toHaveProperty('netAmigaIpLast');
    expect(patches[1].netAmigaIp).toBeNull();                 // the card still says "none yet"
    await recordStatus('dev-1', { ...base, firmwareVersion: '1.15.0+gabc', secondDrive: 'off' });
    expect(patches[2]).not.toHaveProperty('netAmigaIpLast');
  });
  // Fix round 1 ruling (R16): a board restarted (an OTA trial boot, say) while the Amiga runs reports `net` without
  // `driver` until the driver reads again; that is "not heard since this boot", not "quiet", so the last reading
  // stays and driverDiskFor still keeps the older disk.
  it('a net report without driver leaves the driver reading alone, and clears the address', async () => {
    await recordStatus('dev-1', { ...base, firmwareVersion: '1.11.0+gabc', secondDrive: 'net', net: { framesIn: 0, framesOut: 0 } });
    expect(patches[0]).not.toHaveProperty('netDriverSeenAt');
    expect(patches[0].netAmigaIp).toBeNull();
  });
  it('a Network-mode report without net at all leaves the driver reading alone too', async () => {
    await recordStatus('dev-1', { ...base, firmwareVersion: '1.11.0+gabc', secondDrive: 'net' });
    expect(patches[0]).not.toHaveProperty('netDriverSeenAt');
    expect(patches[0].netAmigaIp).toBeNull();
  });
  it('a report naming its firmware without net clears all four (left Network mode)', async () => {
    await recordStatus('dev-1', { ...base, firmwareVersion: '1.11.0+gabc', secondDrive: 'off' });
    expect(patches[0].netDriverSeenAt).toBeNull();
    expect(patches[0].netAmigaIp).toBeNull();
    expect(patches[0].netFramesIn).toBeNull();
    expect(patches[0].netFramesOut).toBeNull();
  });
  it('a partial report (no firmwareVersion, no net) leaves them alone', async () => {
    await recordStatus('dev-1', { mountedSha256: null });
    expect(patches[0]).not.toHaveProperty('netAmigaIp');
  });
});

describe('recordStatus i2c (boot scan, fw 1.17.0)', () => {
  it('stores the scan, the empty list as an empty list', async () => {
    await recordStatus('dev-1', { ...base, firmwareVersion: '1.17.0+gabc', i2c: [40, 60] });
    expect(patches[0].i2cAddrs).toEqual([40, 60]);
    await recordStatus('dev-1', { ...base, firmwareVersion: '1.17.0+gabc', i2c: [] });
    expect(patches[1].i2cAddrs).toEqual([]);
  });
  it('is build-bound: a report naming its firmware without a scan clears it (older build, reverted trial)', async () => {
    await recordStatus('dev-1', { ...base, firmwareVersion: '1.16.0+gabc' });
    expect(patches[0].i2cAddrs).toBeNull();
  });
  it('a report without firmwareVersion and without a scan leaves it alone', async () => {
    await recordStatus('dev-1', { mountedSha256: null });
    expect(patches[0]).not.toHaveProperty('i2cAddrs');
  });
});

// Combined board (spec 2026-12-02 §6, Ruling 3): the kind moves floppy <-> combo from the report, in the one UPDATE,
// as a CASE on the row's own value that never touches a 'rom' row.
describe('recordStatus kind (combined board)', () => {
  const params = (v: unknown) => dialect.sqlToQuery(v as SQL).params;

  it('a report saying "combo" sets the kind, except on a rom row', async () => {
    await recordStatus('dev-1', { ...base, kind: 'combo' });
    const k = patches[0].kind;
    expect(render(k)).toMatch(/^case when "devices"\."kind" in \('floppy', 'combo'\) then \$1 else "devices"\."kind" end$/);
    expect(params(k)).toEqual(['combo']);
  });

  it('a report saying "floppy" moves a combo row back the same way', async () => {
    await recordStatus('dev-1', { ...base, kind: 'floppy' });
    expect(params(patches[0].kind)).toEqual(['floppy']);
    expect(render(patches[0].kind)).toContain(`in ('floppy', 'combo')`);
  });

  it('a report naming its firmware without a kind is plain floppy firmware: a combo row goes back to floppy', async () => {
    await recordStatus('dev-1', { ...base });
    expect(render(patches[0].kind)).toBe(`case when "devices"."kind" = 'combo' then 'floppy' else "devices"."kind" end`);
  });

  it('a heartbeat with neither firmware nor kind leaves the kind alone', async () => {
    await recordStatus('dev-1', { mountedSha256: null });
    expect('kind' in patches[0]).toBe(false);
    for (const k of ['desiredFirmwareVersion', 'sameAmigaAs', 'linkPrefer', 'sendVersion']) expect(k in patches[0]).toBe(false);
  });

  // Review 2026-12-02 LOW 9a: the two lines share version strings; a move clears what the person asked for.
  it('a move clears the desired firmware, keeping the completion CASE otherwise', async () => {
    await recordStatus('dev-1', { ...base, kind: 'combo', firmwareUpdateState: null });
    const v = render(patches[0].desiredFirmwareVersion);
    expect(v).toMatch(/^case when \(\(case when "devices"\."kind" in \('floppy', 'combo'\) then \$\d+ else "devices"\."kind" end\) is distinct from "devices"\."kind" or \(case when "devices"\."kind" in \('floppy', 'combo'\) then \$\d+::text else "devices"\."board" end\) is distinct from "devices"\."board"\) then null else case when "devices"\."desired_firmware_version" = \$\d+ then null/);
    expect(render(patches[0].desiredFirmwareSetAt)).toMatch(/is distinct from "devices"\."board"\) then null else case when/);
  });

  // 2026-12-02: a combined board's board (its firmware line) rides with the kind: kept with combo, cleared without.
  it('the board: set from a combined report, cleared by a plain one, a rom row keeps its own', async () => {
    await recordStatus('dev-1', { ...base, kind: 'combo', board: 'revd' });
    const q = dialect.sqlToQuery(patches[0].board as SQL);
    expect(q.sql).toBe(`case when "devices"."kind" in ('floppy', 'combo') then $1::text else "devices"."board" end`);
    expect(q.params).toEqual(['revd']);
    patches.length = 0;
    await recordStatus('dev-1', { ...base, firmwareVersion: '1.0.0+gx' });
    expect(render(patches[0].board)).toBe(`case when "devices"."kind" in ('floppy', 'combo') then null::text else "devices"."board" end`);
  });

  // Rev D's floppy power: kept as said; a report without it (every other board) leaves the column alone.
  it("rev D's floppy power is stored as reported, and left alone when absent", async () => {
    await recordStatus('dev-1', { ...base, floppyPower: false });
    expect(patches[0].floppyPower).toBe(false);
    patches.length = 0;
    await recordStatus('dev-1', { ...base });
    expect('floppyPower' in patches[0]).toBe(false);
  });

  // Review 2026-12-02 MEDIUM 4: a row becoming combo lets go of its wifirom link, its own side in the same UPDATE.
  it('becoming combo clears the link (preference back to auto, the send cursor moved only if it was linked)', async () => {
    await recordStatus('dev-1', { ...base, kind: 'combo' });
    const p = patches[0];
    expect(render(p.sameAmigaAs)).toMatch(/^case when \(case when .* end\) = 'combo' then null else "devices"\."same_amiga_as" end$/);
    expect(render(p.linkPrefer)).toMatch(/^case when \(\(case when .* end\) = 'combo' and "devices"\."same_amiga_as" is not null\) then 'auto' else "devices"\."link_prefer" end$/);
    expect(render(p.sendVersion)).toMatch(/then "devices"\."send_version" \+ 1 else "devices"\."send_version" end$/);
  });
});
