/**
 * The network driver disk, PaulaNET: (webadf#9: PaulaNET and romnet; was the PaulaNET driver disk) (spec docs/superpowers/specs/2026-10-12-paulanet-phase3-network-setting-design.md §2):
 * Rob Smith's disk plus our Install, ReadMe and Transfer (Receive until 2.1), built by tools/paulanet-disk/build.sh. A fixed image the server
 * knows by digest -- not a library disk, owned by no organization. Uploaded once to the disk store
 * (scripts/paulanet-disk-upload.ts). Its PaulaNET.device is webadf's LZ4 build of Rob's driver
 * (tools/paulanet-driver/, plan 2026-10-18) and its PaulaNET Config is his, unmodified: both used by his permission
 * under his terms (third-party/paulanet/); they are not MIT.
 */
export const PAULANET_DISK_SHA256 = '6cbc1fe1947742457b79a1806c2e9a6c0f6468080be7e1d9a41381df52a5e8a5';
export const PAULANET_DISK_BYTES = 901_120;
/**
 * The driver disk before this one (2026-12-27: romnet.device 1.1, Transfer 2.17). With no wifirom its AddNetInterface romnet0
 * took 8 s to be refused; romnet.device 1.2 takes ~1 s.
 */
export const PAULANET_DISK_PREVIOUS = 'b49cae298f631d1038e03e172dea5101a6ce03688e929b0cd8b1bf104ec94a66';
/**
 * Every older driver disk, newest first: PAULANET_DISK_PREVIOUS, then the one with romnet.device 1.0 and Transfer 2.16 (an
 * Amiga with no wifirom crawled), then the disk before its boot checksum was zeroed (romnet.device
 * ef107b7a; it and the older ones carry Rob's valid checksum over all-zero boot code, which gurus 8000000B on an A1200 with
 * no disk in DF0), then the disk before that (romnet.device 1d0a6c7d, DOWNs
 * read with movem.l), then the file channel's first (romnet.device ad29bcdc), then the first network disk for both boards, then the PaulaNET-only disk with `Transfer TRUST`, then Transfer 2.15 as first deployed, then the disk before Transfer 2.15 (Transfer 2.14), then the disk before Transfer 2.14 (Transfer 2.13), then the disk before Transfer 2.13 (Transfer 2.12), then the disk before Transfer 2.12 (Transfer 2.11), then
 * the disk before Transfer 2.11 (Transfer 2.10), then
 * the disk before Transfer 2.10 (Transfer 2.9), then
 * the disk before Transfer 2.9 (Transfer 2.8), then
 * the disk before Install updated SYS:WBStartup
 * (Transfer 2.8), then the disk before Transfer 2.8 (Transfer 2.7), then the disk before Transfer 2.7 (Transfer 2.6), then the disk before Transfer 2.6 (Transfer 2.5), then the disk before Transfer 2.5 (Transfer 2.4), then the disk before Transfer 2.4 (Transfer 2.3), then the disk before Transfer 2.3 (Transfer 2.2), then the disk before Transfer 2.2 (Transfer 2.1), then the disk before Transfer 2.1 (the LZ4 driver and
 * Receive 2), then the disk before Receive 2 (the LZ4 driver and Receive 1), then the disk before the LZ4 driver (Receive 1), then the disk before Receive (Phase 3). Each is still
 * valid: a board whose Amiga is online keeps it until the Amiga is off (driverDiskFor, R16), so it is served
 * (isDriverDisk: the board's net route and the person's /api/paulanet-disk?sha256=), kept by the blob GC
 * (ALWAYS_REFERENCED_BLOBS) and named on the card (driverDiskLine).
 */
export const PAULANET_DISK_OLDER: readonly string[] = [
  PAULANET_DISK_PREVIOUS, '0e2bb5952de2cc2d128bad43118582ddf20db142b75b57d0553a5603bc1082a5', '4a86541d0be84bc40433b035e2b20222ee81df66158fe1bf73dd027a8f9901e1', '586e51c04b0465ae7d45040b60f91be1d4d46f8fb207df1886a2f5c222dccbf2', '1aeee93d7cc29b3af85694c8abee14c20724c35ae634c60794d72f231392815e', 'cb01690518c88f9532281170c078dfcb43d776c8cd6456cb89ec4e2966a46a21', '9ac6cd83b7ca080c0b9d668cd2eefccb151cde8a276ec7bc253f16d97672503a', '9e1a29f758f51bc62d86a22a0fac63c5a1cf5ad6cccf755f2f75f0ff28b8b96f', '0256185b5b834a8b308da4c715bf442649e702e84b37335fca3a59f71a1d572f', 'd485a4a2482974f714c70b9fb6a8c7bb23c26afcb9210fa34b36152bb9c61ad2', '6003773e42651f89f0c165d6111039f46b462d929f4a8877fe07187b73963439', '49d45f6ebf2fb4182db9844422905b9769030cfd238e7481502e1c0e69d65dab', '2a5a80e574cc1e483a8adb2fb995dea47ed94c2ed18ad0ef0134a3a607fbc288', '4ad243e909b3df3b5ccde80e345ec3537871bb091c5f55a4dbd65b7e303a6c7e', 'e427a3d780b4aaf80b1fe5baf307bbb30608c53c0d7b5ffd1d83e1b2c4d30865', 'd480590e6ed2b791be3ad9ef9f7c3972c72321cd2035a1ef18d38f78e3adb2cb', '184ca84b8fb9b158e84ae0199ee658a2d2946a8b48800a7a4b91f21763a50306', '026ed784c18d9709ab52cdfa0f25b30f9b21198ce82fa00794f5196aa7c17698', '3c8c037d471cebfff2078b7952d400b46fb3a0ab69b57518ca62aa0916264a98',
  '4b1cc536e5ca9347c322eccbc191f3af14d295195c3210ec04735d922a5159da',
  '7b0c7ed5557f72d84e21f03fd7c54eccc773fd1d3dc4d749e60eede081b4fc12', '05a898caa137cb2e24f1aa0f30784126a3e88276aaf80387af446d1e204bbb45', '9f58337d1a8bde3da2cce4fc26e97eed9ca77f9c16b12c58fea0373e898699fa',
  '36bce70c114ad2eff6cdbb720ffaeabdbf79856592211080b437f7ac3110f796',
  '6e799db55e95a52900bff0ea6e3155b7787a44bcd5c5371510522cff0d5820f9',
  '1ca4f4cb402042e9c842bcf7af91fb86cf5587125ba64134b26f4d25d35a352d',
  'fb363d45c3b6c26592ada627c1cddc68b32c93c003a82328617a487dce5aa287',
  '05170a83c279157fc50a2a9a595f4caf1ec194253127d93232f6fd5bfc008c9e',
];

/** What the poll carries as DF1's `next` in Network mode to a board without netPick (plan 2026-10-12 ruling 12); a
 * netPick board (fw 1.12.1) gets the same digest as its DF1 pick (`df1`) instead. The poll replaces `sha256` with
 * driverDiskFor's choice (R16), so this digest is the default, not always the one sent. */
export const PAULANET_NEXT = { diskId: 'paulanet', sha256: PAULANET_DISK_SHA256, diskNo: 1 } as const;

/** Two heartbeats (60 s each, DC_STATUS_PERIOD_MS): within this the card calls the Amiga's driver "talking"
 *  (network-checklist.ts re-exports it). The rollout does NOT use it: driverDiskFor waits ROLLOUT_QUIET_MS. */
export const DRIVER_TALKING_MS = 120_000;

/** Digests the blob GC keeps although no row names them (blob-gc-run.ts): every driver disk (R16). */
export const ALWAYS_REFERENCED_BLOBS: readonly string[] = [PAULANET_DISK_SHA256, ...PAULANET_DISK_OLDER];

export const isDriverDisk = (sha: string | null): boolean =>
  sha === PAULANET_DISK_SHA256 || (sha !== null && PAULANET_DISK_OLDER.includes(sha));

/**
 * Which driver disk the poll names for DF1 in Network mode (R16). A board holding an older disk keeps it while
 * the Amiga's driver was heard within ROLLOUT_QUIET_MS, so DF1 is never swapped (shown empty for 1 s, then changed)
 * under a running network; otherwise the new one. The 5-minute re-arm (netNextRearm) keeps waking such a board, so
 * the new disk goes in within minutes of the Amiga's quiet passing ROLLOUT_QUIET_MS. netDriverSeenAt null means never
 * heard in Network mode: recordStatus keeps the last reading across a board restart (fix round 1 ruling).
 */
export function driverDiskFor(t: { df1Sha256: string | null; netDriverSeenAt: Date | null }, now: number): string {
  const recent = t.netDriverSeenAt !== null && now - t.netDriverSeenAt.getTime() <= ROLLOUT_QUIET_MS;
  return t.df1Sha256 !== null && PAULANET_DISK_OLDER.includes(t.df1Sha256) && recent ? t.df1Sha256 : PAULANET_DISK_SHA256;
}

/**
 * The driver disks (current and every older one, R16): the only images a board may fetch without its organization owning
 * them -- and only from its own route, /api/device/image/net/<sha256> (pre-flight I3), never from the library route
 * /api/device/image/<sha256>.
 */
export function servedWithoutEntitlement(sha256: string): boolean {
  return isDriverDisk(sha256);
}

/**
 * The board runs Network mode for the setting the user chose now (pre-flight I2): the user chose 'net', and
 * the board's last report says it runs 'net' having handled exactly that setting version. Before that, a `next`
 * naming the driver disk would be preloaded under the OLD mode into DF0's idle slot, fail there, and block the
 * digest -- so the poll's `next` behaves as in Next disk / Off until this holds.
 */
export function netApplied(t: {
  secondDrive: string; secondDriveVersion: number;
  secondDriveReported: string | null; secondDriveAppliedVersion: number | null;
}): boolean {
  return t.secondDrive === 'net' && t.secondDriveReported === 'net'
    && t.secondDriveAppliedVersion === t.secondDriveVersion;
}

/**
 * The board runs Network now, whatever setting version it last reported (final review m1): the user chose 'net'
 * and the board reports 'net'. A second save of 'net' bumps the version; until the board reports the new one,
 * netApplied is false, yet the board is in Network either way -- so the poll keeps sending the driver disk (as
 * `next`, or as `df1` to a netPick board; a different one would eject it). The one-shot wake stays keyed on
 * netApplied.
 */
export function netKeepsDriverDisk(t: { secondDrive: string; secondDriveReported: string | null }): boolean {
  return t.secondDrive === 'net' && t.secondDriveReported === 'net';
}

/**
 * From this firmware on (&netPick=1 on the poll), the board takes Network mode's driver disk as DF1's pick, into
 * DF1's own slot, and DF0's next disk of the set preloads into the idle slot as in the other modes.
 */
export const NET_PICK_FW = '1.12.1';

/** At most one re-arm of the driver-disk wake per device in this long (Task 8 review I1). */
export const NET_REARM_MIN_MS = 5 * 60_000;

/**
 * How long the Amiga's driver must be quiet before a board holding an older driver disk gets the new one (R16, fix
 * round 1 ruling): two re-arm periods. Wider than DRIVER_TALKING_MS (the card's "talking", two heartbeats) on purpose:
 * the spec's "DF1 never changes under a running driver" outranks a missed heartbeat or two.
 */
export const ROLLOUT_QUIET_MS = 2 * NET_REARM_MIN_MS;

/**
 * Whether a status report should re-arm the poll's one-shot driver-disk wake (Task 8 review I1). The poll writes
 * net_next_sent_version when it BUILDS the body; a body lost in transit leaves the board without `next` and the
 * cursor saying it was sent. So: the board reports Network applied for the current setting (`row` is the devices
 * row before this report), the cursor is set, and DF1 does not hold the driver disk -> clear the cursor, so the
 * next poll wakes and sends it again. Rate-limited, so a board that cannot load it (no SLOT_NET, a held-off
 * digest) is not woken in a loop. A report silent on df1Sha256 says nothing about DF1 and never re-arms.
 * For a netPick board (fw 1.12.1) the df1Ack cursor already re-wakes a lost body; a re-arm there sends the same
 * driver disk once more, which the board ignores (final review 2026-10-15, minor 4).
 */
export function netNextRearm(
  row: { secondDrive: string; secondDriveVersion: number; netNextSentVersion: number | null; netNextRearmedAt: Date | null },
  report: { secondDrive?: string; driveVersion?: number; df1Sha256?: string | null },
  now: Date,
): boolean {
  if (!netNextRearmCandidate(report)) return false;
  return row.secondDrive === 'net' && report.driveVersion === row.secondDriveVersion
    && row.netNextSentVersion !== null
    && (row.netNextRearmedAt === null || now.getTime() - row.netNextRearmedAt.getTime() >= NET_REARM_MIN_MS);
}

/** The report-only half of netNextRearm: lets recordStatus skip the row read for every other report.
 * A board holding an older disk is a candidate on purpose: the re-arm is what delivers the new disk once the
 * driver goes quiet (R16). */
export function netNextRearmCandidate(
  report: { secondDrive?: string; driveVersion?: number; df1Sha256?: string | null },
): boolean {
  return report.secondDrive === 'net' && report.driveVersion !== undefined
    && report.df1Sha256 !== undefined && report.df1Sha256 !== PAULANET_DISK_SHA256;
}
