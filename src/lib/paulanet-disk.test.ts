import { describe, it, expect } from 'vitest';
import { readFileSync } from 'node:fs';
import {
  PAULANET_DISK_SHA256, PAULANET_NEXT, ALWAYS_REFERENCED_BLOBS, servedWithoutEntitlement, netApplied, netNextRearm,
  netKeepsDriverDisk, PAULANET_DISK_PREVIOUS, driverDiskFor, isDriverDisk, netNextRearmCandidate, ROLLOUT_QUIET_MS,
  NET_REARM_MIN_MS, PAULANET_DISK_OLDER,
} from './paulanet-disk';

describe('the PaulaNET driver disk', () => {
  it('is the disk tools/paulanet-disk builds (one pinned digest, two places)', () => {
    expect(PAULANET_DISK_SHA256).toBe(readFileSync('tools/paulanet-disk/paulanet-disk.sha256', 'utf8').trim());
    expect(PAULANET_DISK_SHA256).toMatch(/^[0-9a-f]{64}$/);
  });
  it('rides the poll as next, with a fixed id and disk number', () => {
    expect(PAULANET_NEXT).toEqual({ diskId: 'paulanet', sha256: PAULANET_DISK_SHA256, diskNo: 1 });
  });
  it('is the only digest a board may fetch without owning it', () => {
    expect(servedWithoutEntitlement(PAULANET_DISK_SHA256)).toBe(true);
    expect(servedWithoutEntitlement('0'.repeat(64))).toBe(false);
  });
  it('is kept by the blob GC', () => expect(ALWAYS_REFERENCED_BLOBS).toContain(PAULANET_DISK_SHA256));
});

describe('netApplied (pre-flight I2): the board reports Network for the current setting', () => {
  const t = { secondDrive: 'net', secondDriveVersion: 4, secondDriveReported: 'net', secondDriveAppliedVersion: 4 };
  it('holds only when chosen, reported and acknowledged at the current version', () => {
    expect(netApplied(t)).toBe(true);
  });
  it('does not hold on the choice alone, an older ack, another reported mode, or a board that never said', () => {
    expect(netApplied({ ...t, secondDriveReported: 'df1' })).toBe(false);
    expect(netApplied({ ...t, secondDriveReported: null })).toBe(false);
    expect(netApplied({ ...t, secondDriveAppliedVersion: 3 })).toBe(false);
    expect(netApplied({ ...t, secondDriveAppliedVersion: null })).toBe(false);
    expect(netApplied({ ...t, secondDrive: 'df1' })).toBe(false);   // the user has since left Network
  });
});

describe('netKeepsDriverDisk (final review m1): the board runs Network, whatever version it reported', () => {
  const t = { secondDrive: 'net', secondDriveReported: 'net' };
  it('holds when Network is chosen and the board reports Network, at any version', () => {
    expect(netKeepsDriverDisk(t)).toBe(true);
  });
  it('does not hold when the board reports another mode or nothing, or the user left Network', () => {
    expect(netKeepsDriverDisk({ ...t, secondDriveReported: 'df1' })).toBe(false);
    expect(netKeepsDriverDisk({ ...t, secondDriveReported: null })).toBe(false);
    expect(netKeepsDriverDisk({ ...t, secondDrive: 'off' })).toBe(false);
  });
});

describe('netNextRearm (Task 8 review I1): a lost wake response is retried, at most once per 5 minutes', () => {
  const now = new Date('2026-10-13T12:00:00Z');
  const row = { secondDrive: 'net', secondDriveVersion: 3, netNextSentVersion: 3, netNextRearmedAt: null as Date | null };
  const report = { secondDrive: 'net', driveVersion: 3, df1Sha256: null as string | null };
  it('re-arms when Network is applied at the current version, the cursor is set, and DF1 lacks the disk', () => {
    expect(netNextRearm(row, report, now)).toBe(true);
    expect(netNextRearm(row, { ...report, df1Sha256: 'b'.repeat(64) }, now)).toBe(true);
  });
  it('never while DF1 holds the driver disk', () => {
    expect(netNextRearm(row, { ...report, df1Sha256: PAULANET_DISK_SHA256 }, now)).toBe(false);
  });
  it('not twice within 5 minutes; again after', () => {
    expect(netNextRearm({ ...row, netNextRearmedAt: new Date(now.getTime() - 299_000) }, report, now)).toBe(false);
    expect(netNextRearm({ ...row, netNextRearmedAt: new Date(now.getTime() - 300_000) }, report, now)).toBe(true);
  });
  it('not when the cursor is already clear, or Network is not applied for the current setting', () => {
    expect(netNextRearm({ ...row, netNextSentVersion: null }, report, now)).toBe(false);
    expect(netNextRearm(row, { ...report, driveVersion: 2 }, now)).toBe(false);
    expect(netNextRearm(row, { ...report, secondDrive: 'df1' }, now)).toBe(false);
    expect(netNextRearm({ ...row, secondDrive: 'df1' }, report, now)).toBe(false);
    expect(netNextRearm(row, { ...report, df1Sha256: undefined }, now)).toBe(false);   // a report silent on DF1
  });
  it('Next disk and Off modes are untouched', () => {
    for (const m of ['df1', 'off']) {
      expect(netNextRearm({ ...row, secondDrive: m }, { ...report, secondDrive: m }, now)).toBe(false);
    }
  });
});

describe('the driver disk rollout (plan 2026-10-17 R16)', () => {
  const NOW = 1_800_000_000_000;
  // Fix round 1 ruling: the spec's "DF1 never changes under a running driver" outranks the card's 120 s "talking";
  // the rollout waits for a quiet of its own, two re-arm periods (10 min).
  it('waits two re-arm periods of quiet, wider than the card\'s 120 s "talking"', () => {
    expect(ROLLOUT_QUIET_MS).toBe(2 * NET_REARM_MIN_MS);
    expect(ROLLOUT_QUIET_MS).toBe(600_000);
  });
  it('keeps the older disk while the Amiga\'s driver was heard within 10 min, never swapping DF1 under it', () => {
    for (const ago of [10_000, 200_000, 600_000]) {
      expect(driverDiskFor({ df1Sha256: PAULANET_DISK_PREVIOUS, netDriverSeenAt: new Date(NOW - ago) }, NOW)).toBe(PAULANET_DISK_PREVIOUS);
    }
  });
  it('names the new disk once the driver has been quiet 10 min, or was never heard, or to a board that holds neither', () => {
    expect(driverDiskFor({ df1Sha256: PAULANET_DISK_PREVIOUS, netDriverSeenAt: new Date(NOW - 600_001) }, NOW)).toBe(PAULANET_DISK_SHA256);
    // null = never heard while in Network mode (a board restart no longer clears it: recordStatus keeps the last reading).
    expect(driverDiskFor({ df1Sha256: PAULANET_DISK_PREVIOUS, netDriverSeenAt: null }, NOW)).toBe(PAULANET_DISK_SHA256);
    expect(driverDiskFor({ df1Sha256: null, netDriverSeenAt: new Date(NOW) }, NOW)).toBe(PAULANET_DISK_SHA256);
    expect(driverDiskFor({ df1Sha256: PAULANET_DISK_SHA256, netDriverSeenAt: new Date(NOW) }, NOW)).toBe(PAULANET_DISK_SHA256);
  });
  it('serves and keeps the current disk and every older one, and nothing else (the network disk for both boards, 2026-11-30)', () => {
    expect(PAULANET_DISK_OLDER).toEqual([PAULANET_DISK_PREVIOUS, '0e2bb5952de2cc2d128bad43118582ddf20db142b75b57d0553a5603bc1082a5', '4a86541d0be84bc40433b035e2b20222ee81df66158fe1bf73dd027a8f9901e1', '586e51c04b0465ae7d45040b60f91be1d4d46f8fb207df1886a2f5c222dccbf2', '1aeee93d7cc29b3af85694c8abee14c20724c35ae634c60794d72f231392815e', 'cb01690518c88f9532281170c078dfcb43d776c8cd6456cb89ec4e2966a46a21', '9ac6cd83b7ca080c0b9d668cd2eefccb151cde8a276ec7bc253f16d97672503a', '9e1a29f758f51bc62d86a22a0fac63c5a1cf5ad6cccf755f2f75f0ff28b8b96f', '0256185b5b834a8b308da4c715bf442649e702e84b37335fca3a59f71a1d572f', 'd485a4a2482974f714c70b9fb6a8c7bb23c26afcb9210fa34b36152bb9c61ad2', '6003773e42651f89f0c165d6111039f46b462d929f4a8877fe07187b73963439', '49d45f6ebf2fb4182db9844422905b9769030cfd238e7481502e1c0e69d65dab', '2a5a80e574cc1e483a8adb2fb995dea47ed94c2ed18ad0ef0134a3a607fbc288', '4ad243e909b3df3b5ccde80e345ec3537871bb091c5f55a4dbd65b7e303a6c7e', 'e427a3d780b4aaf80b1fe5baf307bbb30608c53c0d7b5ffd1d83e1b2c4d30865', 'd480590e6ed2b791be3ad9ef9f7c3972c72321cd2035a1ef18d38f78e3adb2cb', '184ca84b8fb9b158e84ae0199ee658a2d2946a8b48800a7a4b91f21763a50306', '026ed784c18d9709ab52cdfa0f25b30f9b21198ce82fa00794f5196aa7c17698', '3c8c037d471cebfff2078b7952d400b46fb3a0ab69b57518ca62aa0916264a98', '4b1cc536e5ca9347c322eccbc191f3af14d295195c3210ec04735d922a5159da', '7b0c7ed5557f72d84e21f03fd7c54eccc773fd1d3dc4d749e60eede081b4fc12', '05a898caa137cb2e24f1aa0f30784126a3e88276aaf80387af446d1e204bbb45', '9f58337d1a8bde3da2cce4fc26e97eed9ca77f9c16b12c58fea0373e898699fa',
      '36bce70c114ad2eff6cdbb720ffaeabdbf79856592211080b437f7ac3110f796',
      '6e799db55e95a52900bff0ea6e3155b7787a44bcd5c5371510522cff0d5820f9',
      '1ca4f4cb402042e9c842bcf7af91fb86cf5587125ba64134b26f4d25d35a352d',
      'fb363d45c3b6c26592ada627c1cddc68b32c93c003a82328617a487dce5aa287', '05170a83c279157fc50a2a9a595f4caf1ec194253127d93232f6fd5bfc008c9e']);
    expect(PAULANET_DISK_PREVIOUS).toBe('b49cae298f631d1038e03e172dea5101a6ce03688e929b0cd8b1bf104ec94a66');
    expect(PAULANET_DISK_SHA256).toBe('6cbc1fe1947742457b79a1806c2e9a6c0f6468080be7e1d9a41381df52a5e8a5');
    for (const sha of [PAULANET_DISK_SHA256, ...PAULANET_DISK_OLDER]) {
      expect(isDriverDisk(sha)).toBe(true);
      expect(servedWithoutEntitlement(sha)).toBe(true);
    }
    expect(isDriverDisk('a'.repeat(64)) || isDriverDisk(null)).toBe(false);
    expect([...ALWAYS_REFERENCED_BLOBS].sort()).toEqual([PAULANET_DISK_SHA256, ...PAULANET_DISK_OLDER].sort());
  });
  it('leaves any older disk in DF1 while the Amiga runs, the disk before Receive too', () => {
    for (const before of PAULANET_DISK_OLDER.slice(1)) {
      expect(driverDiskFor({ df1Sha256: before, netDriverSeenAt: new Date(NOW - 10_000) }, NOW)).toBe(before);
      expect(driverDiskFor({ df1Sha256: before, netDriverSeenAt: new Date(NOW - 600_001) }, NOW)).toBe(PAULANET_DISK_SHA256);
    }
  });
  it('a board holding the older disk stays a re-arm candidate, so the new one goes in once the Amiga is off', () => {
    expect(netNextRearmCandidate({ secondDrive: 'net', driveVersion: 1, df1Sha256: PAULANET_DISK_PREVIOUS })).toBe(true);
    expect(netNextRearmCandidate({ secondDrive: 'net', driveVersion: 1, df1Sha256: PAULANET_DISK_SHA256 })).toBe(false);
  });
});
