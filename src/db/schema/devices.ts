import { pgTable, text, timestamp, index, integer, boolean, customType, jsonb } from 'drizzle-orm/pg-core';
import type { StoredLastBoot } from '@/lib/last-boot';
import type { RomState } from '@/lib/rom/state';
import type { RomMenuConfig } from '@/lib/rom/menu-config';
import { disks } from './catalog';

// bytea, used by devices.display_layout (a <=132-byte layout blob) and by
// disk-history's staged track bytes. Kept here because disk-history already
// imports this module (it references devices).
export const bytea = customType<{ data: Uint8Array; driverData: Buffer | string }>({
  dataType() { return 'bytea'; },
  toDriver(v) { return Buffer.from(v.buffer, v.byteOffset, v.byteLength); },
  fromDriver(v) {
    // neon-http returns bytea as a '\x..' hex string; the pg driver as a Buffer.
    if (typeof v === 'string') return Uint8Array.from(Buffer.from(v.slice(2), 'hex'));
    return new Uint8Array(v);
  },
});

export const invites = pgTable('invites', {
  code: text('code').primaryKey(),          // normalized, uppercase
  orgId: text('org_id').notNull(),
  createdByUserId: text('created_by_user_id').notNull(),
  expiresAt: timestamp('expires_at', { withTimezone: true }).notNull(),
  consumedAt: timestamp('consumed_at', { withTimezone: true }),
  consumedByUserId: text('consumed_by_user_id'),
  revokedAt: timestamp('revoked_at', { withTimezone: true }),
  createdAt: timestamp('created_at', { withTimezone: true }).notNull().defaultNow(),
}, (t) => [index('invites_org_idx').on(t.orgId)]);

export const devices = pgTable('devices', {
  id: text('id').primaryKey(),
  orgId: text('org_id').notNull(),
  name: text('name').notNull(),
  tokenHash: text('token_hash').notNull().unique(),   // sha-256 hex of the plaintext
  firmwareVersion: text('firmware_version'),
  macAddress: text('mac_address'),
  lastSeenAt: timestamp('last_seen_at', { withTimezone: true }),
  rssi: integer('rssi'),
  // Board server override (fw 1.13.0): null until a 1.13.0+ board reports it.
  serverCustom: boolean('server_custom'),
  serverTls: text('server_tls'),
  psramFree: integer('psram_free'),
  mountedGameId: text('mounted_game_id'),
  mountedDiskNo: integer('mounted_disk_no'),
  mountedSha256: text('mounted_sha256'),
  // The exact disks row the device reports holding, resolved by recordStatus
  // from the status POST's mountedDiskId. Exists for the same reason
  // desiredDiskId does: (gameId, diskNo, orgId) is not unique, so plan 3b's
  // §7 rendering must not have to resolve (orgId, mountedSha256) back to a
  // disk row -- that lookup is exactly the non-unique one desiredDiskId was
  // added to avoid.
  mountedDiskId: text('mounted_disk_id'),
  // The desired_version the device had converged to when it sent this report
  // -- echoes the status payload's `version` field (spec §4). Nullable: a
  // device that has never sent it (or an older firmware) simply has none.
  mountedVersion: integer('mounted_version'),
  // The disk DF0 last held before an eject asked through the web (A4, "Re-insert last disk" on an empty drive).
  // Set by clearDesired; SET NULL when that disk is deleted, so the offer never names a disk that is gone.
  lastDiskId: text('last_disk_id').references(() => disks.id, { onDelete: 'set null' }),

  // --- firmware updates (spec 2026-09-22-firmware-update-server-design) ---

  /**
   * What this board's firmware can do, as IT reports. Absent or 0 means it
   * cannot be updated -- which is every board in the field today, and is what
   * keeps the Update control invisible rather than dead. The capability gate
   * protects the poll as well as the UI: a device that cannot report update
   * state can never be targeted, so it can never busy-loop the hold (spec 4.2).
   */
  updateProtocol: integer('update_protocol'),

  /**
   * The longest track (bytes a side) this board's firmware holds, as IT
   * reports in every status (TRACK_MAX_BYTES, psram_image.h). Null means a
   * build from before the field existed, which held 13312
   * (LEGACY_BOARD_TRACK_MAX_BYTES). The mount gate compares it with
   * disks.max_track_bits, so a board is never sent an image it would reject.
   */
  trackMaxBytes: integer('track_max_bytes'),

  /**
   * Whether this board's firmware answers the Amiga's drive-ID read as HD for
   * an HD disk (the drive_id PIO responder, WF_DRIVE_ID), as IT reports in
   * every status (HD spec §4.3, §5.5). False for every board before 1.4.0 and
   * for a build with the responder off. setDesired refuses an HD disk
   * anywhere else (hd_unsupported): without the ID the Amiga reads it with DD
   * geometry and fails at the first block where the layouts differ.
   */
  playsHd: boolean('plays_hd').notNull().default(false),

  /**
   * The release this board should end up running. Null means no update is
   * wanted. It is CLEARED by recordStatus the moment the device reports this
   * exact version -- completion is derived from what the board is running,
   * never from the board claiming success.
   */
  desiredFirmwareVersion: text('desired_firmware_version'),
  desiredFirmwareSetAt: timestamp('desired_firmware_set_at', { withTimezone: true }),
  /** Who asked. The super-admin plane has no audit log; this does not repeat that. */
  desiredFirmwareSetByUserId: text('desired_firmware_set_by_user_id'),

  /**
   * Monotonic, bumped every time the desired firmware CHANGES -- set, changed,
   * or cancelled. The device echoes back the highest it has seen as
   * firmwareInstructionAck, and the poll releases its hold while
   * firmwareInstructionVersion > firmwareInstructionAck.
   *
   * This is a CURSOR, not a flag, and that is the whole point. The first
   * design used "firmwareUpdateState is null" to mean "has not seen it",
   * which cannot express: a second request while the first is in flight, a
   * retry of a version the board already failed, or a cancellation a board
   * has already acknowledged (it would simply never hear about it and would
   * flash the withdrawn release at the next eject). Every other wake on this
   * route is an edge-triggered cursor comparison; this one now matches.
   *
   * Deliberately NOT desiredVersion: the device echoes that back as
   * mountedVersion and the server reads it for an upload's
   * not_mounted/behind verdict (HANDOFF 4g), so bumping it to announce
   * firmware could strand an Amiga write mid-session.
   */
  firmwareInstructionVersion: integer('firmware_instruction_version').notNull().default(0),
  /** The highest instruction version the device says it has seen. */
  firmwareInstructionAck: integer('firmware_instruction_ack').notNull().default(0),

  // --- NFC tap-to-mount (spec 2026-09-25) ---

  // 'present' | 'absent' as the board last reported; NULL = a board that has
  // never said (older firmware).
  nfcReader: text('nfc_reader'),
  // The boot I2C scan (fw 1.17.0, migration 0044): the addresses that answered on i2c1, at most eight, [] for
  // none. NULL = a board that sends no scan (older firmware, or a reverted trial boot). src/lib/i2c-scan.ts.
  i2cAddrs: integer('i2c_addrs').array(),
  // The boot trail (fw 1.18.2, migration 0046): the previous boot's last stage per core, the reset that ended it,
  // and an update restart's flash-trail stage -- sent once per boot (src/lib/last-boot.ts). NULL = never sent.
  lastBoot: jsonb('last_boot').$type<StoredLastBoot>(),
  lastBootAt: timestamp('last_boot_at', { withTimezone: true }),
  // The newest failed tag event's reason, with a PN532's status and command (fw 1.18.2): "locked:0x14@A2".
  nfcLastFail: text('nfc_last_fail'),
  nfcLastFailAt: timestamp('nfc_last_fail_at', { withTimezone: true }),
  // Disk writes the board lost (2026-12-20, migration 0073, src/lib/write-fail.ts): how many since it last started,
  // the newest one's track and reason, and when it was reported. NULL = none reported.
  writeFailCount: integer('write_fail_count'),
  writeFailTrack: integer('write_fail_track'),
  writeFailWhy: text('write_fail_why'),
  writeFailAt: timestamp('write_fail_at', { withTimezone: true }),
  // The write request (spec §5.3): a cursor the board echoes as ?nfcAck=,
  // never a flag -- a cancel and a retry are both just the next seq.
  nfcWriteSeq: integer('nfc_write_seq').notNull().default(0),
  nfcWriteDiskId: text('nfc_write_disk_id'),
  nfcWriteExpiresAt: timestamp('nfc_write_expires_at', { withTimezone: true }),
  nfcWriteResultSeq: integer('nfc_write_result_seq'),
  nfcWriteResult: text('nfc_write_result'),
  nfcWriteResultUid: text('nfc_write_result_uid'),
  lastTapAt: timestamp('last_tap_at', { withTimezone: true }),
  lastTapOutcome: text('last_tap_outcome'),
  // What an armed NFC write puts on the tag (multi-disk spec §3.4): 'disk' =
  // nfcWriteDiskId, 'next' = the universal Next-disk card (no disk id).
  nfcWriteKind: text('nfc_write_kind').notNull().default('disk'),
  // What the board says its idle slot holds (spec §3.5, plan R3): 'loading',
  // 'ready', or 'none' (it reported nothing preloaded). NULL = firmware too
  // old to report -- the UI then says nothing rather than guessing.
  preloadSha256: text('preload_sha256'),
  preloadState: text('preload_state'),

  // --- OLED display layouts (spec 2026-10-04-oled-layouts §7) ---

  /** '128x32' | '128x64': the panel the user says this board has. */
  displayPanel: text('display_panel').notNull().default('128x32'),
  /** The layout blob (spec §5), validated by the board's own C validator; null = the panel's default. */
  displayLayout: bytea('display_layout'),
  /**
   * Cursor, bumped on every save or reset. The board echoes the highest
   * version it has HANDLED (applied or rejected) as ?displayAck=, and the poll
   * wakes while displayVersion > displayAck -- so a rejected layout cannot loop.
   */
  displayVersion: integer('display_version').notNull().default(0),
  /** The board's displayAck as it last reported in a status; null = never reported. */
  displayAppliedVersion: integer('display_applied_version'),
  /** Why the board rejected the layout at displayAppliedVersion; null = applied. */
  displayError: text('display_error'),
  /** The capability, as the board reports; null = never said, false = firmware before 1.7.0. */
  displayLayouts: boolean('display_layouts'),

  // --- DF1 second drive (spec 2026-10-08) ---
  /** A SEL1 select reached the board since its last boot; null = firmware before 1.7.6. */
  sel1Wired: boolean('sel1_wired'),
  /** A real drive stepped as DF1 while the board's own DF1 was off; null = firmware before 1.7.6. */
  df1Seen: boolean('df1_seen'),
  /** 'off' | 'df1' | 'net' -- what the user chose (spec §3). Default off for every board. */
  secondDrive: text('second_drive').notNull().default('off'),
  /** Cursor, bumped on every change; the board echoes ?driveAck=. */
  secondDriveVersion: integer('second_drive_version').notNull().default(0),
  /** The board's driveAck as last reported; null = never. */
  secondDriveAppliedVersion: integer('second_drive_applied_version'),
  /** 'off' | 'df1' | 'net' as the board runs it; null = firmware without DF1. */
  secondDriveReported: text('second_drive_reported'),
  /** The capability; null = never said, false = firmware before 1.9.0. */
  secondDriveCapable: boolean('second_drive_capable'),
  /** What DF1 holds now (a sha256), null = empty or off. */
  df1Sha256: text('df1_sha256'),

  // --- Disk at startup (2026-10-19, migration 0045; src/lib/boot-disk-store.ts) ---
  /**
   * 'last' | 'empty': what DF0 holds after the board boots. 'last' (the default, every board before 0045) = the
   * disk it had, re-sent by the poll as always; 'empty' = none -- the desired disk is cleared at the first request
   * of a boot the server has not seen, unless the board says the boot is an update's own reboot.
   */
  bootDisk: text('boot_disk').notNull().default('last'),
  /** Superseded the same day by driveBase (migration 0059 copied 'external' to 1). Unread; dropped in a later migration. */
  fittedAs: text('fitted_as').notNull().default('internal'),
  /**
   * 0-3 (2026-11-11, src/lib/drive-numbers.ts): the board's main drive is DF<n>, its second DF<n+1> (none at 3). Set by
   * where it is plugged in; this only names the drives. Server-side only: nothing is sent to the board.
   */
  driveBase: integer('drive_base').notNull().default(0),

  // --- Original drive (rev C, 2026-11-19, migration 0061; src/lib/orig-drive.ts) ---
  /** 'auto' | 'off' -- what the user chose. Auto: a drive on EXT DRV at power-on becomes DF0, the board DF1 + DF2. */
  origDrive: text('orig_drive').notNull().default('auto'),
  /** Cursor, bumped on every change; the board echoes ?origAck=. */
  origDriveVersion: integer('orig_drive_version').notNull().default(0),
  /** The board's origAck as last reported in a status (origDrive.version); 0 = never. */
  origDriveAppliedVersion: integer('orig_drive_applied_version').notNull().default(0),
  /** 'auto' | 'off' as the board stores it; null = never reported. */
  origDriveReported: text('orig_drive_reported'),
  /** The board has the PCA9536 expander (its status carries origDrive). False = never said, or a build without it. */
  origDriveCapable: boolean('orig_drive_capable').notNull().default(false),
  /** A drive was plugged into EXT DRV at this power-on. */
  origDrivePresent: boolean('orig_drive_present').notNull().default(false),
  /** The original drive is DF0 now (auto AND present at power-on). Its flips move drive_base (recordStatus). */
  origDriveActive: boolean('orig_drive_active').notNull().default(false),
  /** The board's id for its current boot (?boot= on a poll or tap, fw 1.18.1+); null = never heard. */
  bootId: text('boot_id'),
  /** The boot before it: a late request carrying it is ignored, never taken for a new boot. Null = none yet. */
  prevBootId: text('prev_boot_id'),

  // --- Quick boot (spec docs/superpowers/specs/2026-12-01-quick-boot-design.md, migration 0067; src/lib/quick-boot*.ts) ---
  /**
   * What the board's flash slot should hold: one disk, pinned at one version, in DF0 at every power-on (read-only).
   * Both null = the slot is empty. Set / Update / Remove on the device card; never filled by an ordinary mount.
   * The sha joins runBlobGc's reference list: a board may still have to fetch it. The disk's game and number are NOT
   * stored: they are read from `disks` through quick_boot_disk_id wherever they are needed (bootPatch, the readers),
   * because a TOSEC merge, a renumbering or a shared disk's first write moves a disk without telling these columns.
   */
  quickBootSha256: text('quick_boot_sha256'),
  quickBootDiskId: text('quick_boot_disk_id'),
  /** The disk_versions seq pinned (0 = the disk before any history). */
  quickBootDiskVersion: integer('quick_boot_disk_version'),
  /** The CURSOR: +1 on every set, update or remove. The poll carries it as quickBoot.version; the board echoes ?qbAck=. */
  quickBootVersion: integer('quick_boot_version').notNull().default(0),
  /** The board's last ?qb=: the sha its slot holds, '' = empty, null = never sent (not capable). */
  quickBootReported: text('quick_boot_reported'),
  /** The last poll had ?qbOn=1: DF0 came from the slot at this power-on. */
  quickBootOn: boolean('quick_boot_on').notNull().default(false),
  /** The last ?qbT= (<ready>.<first> ms from reset), for the bench; null when the boot did not use the slot. */
  quickBootTiming: text('quick_boot_timing'),
  /**
   * The slot's sha DF0 was loaded with at this power-on, as adopted by bootPatch (?qb= on the boot's first request);
   * null after a fresh boot that did not come from the slot. readDesired's read-only lock is "quick_boot_on and
   * desired_sha256 = this": an Update or Remove during the session leaves it alone, as the board keeps forcing WPROT.
   * Joins runBlobGc's reference list (it names a blob).
   */
  quickBootBootSha256: text('quick_boot_boot_sha256'),

  // --- DF1 any disk (spec docs/superpowers/specs/2026-10-14-df1-any-disk-design.md §4.1) ---
  /**
   * The disk the user mounted into DF1 (a "pick"); null = DF1 follows the set. Text, like disks.id (plan ruling 1).
   * ON DELETE SET NULL is the backstop only: deleteDisk/deleteGame clear it first through ejectDf1Holders, which also
   * moves df1_version -- a bare SET NULL would clear the column and tell no board (plan ruling 2).
   */
  df1DiskId: text('df1_disk_id').references(() => disks.id, { onDelete: 'set null' }),
  /** Cursor, bumped on every change of the pick (set, replace, clear); the board echoes ?df1Ack=. */
  df1Version: integer('df1_version').notNull().default(0),

  // --- PaulaNET Network mode (spec 2026-10-12 §5): the board's `net` report, Network mode only ---
  /** When the driver last read cylinder 76 (report time minus its age); null = not heard, or not Network. */
  netDriverSeenAt: timestamp('net_driver_seen_at', { withTimezone: true }),
  /** The Amiga's address as the board's sorter learned it; null = none yet, or not Network. */
  netAmigaIp: text('net_amiga_ip'),
  /** The last Amiga address any report carried, never cleared by a report without one (plan 2026-10-17 R17). The
   *  poll sends it as xfer.ip, so a board that rebooted can reach an Amiga that has not transmitted since. */
  netAmigaIpLast: text('net_amiga_ip_last'),
  /** Frames from the Amiga taken / frames the Amiga acknowledged, since Network mode began (saturated). */
  netFramesIn: integer('net_frames_in'),
  netFramesOut: integer('net_frames_out'),
  /**
   * The poll's cursor for the driver disk (pre-flight I2): the second_drive_version at which a poll body last
   * carried the driver disk as `next`. The poll wakes once while Network is applied and this differs from
   * second_drive_version -- a one-shot per setting, never a flag (a board that cannot load it is not woken again).
   * Null = never sent.
   */
  netNextSentVersion: integer('net_next_sent_version'),
  /**
   * When a status report last re-armed that cursor (set it back to null) because DF1 still lacked the driver
   * disk -- a lost wake response (Task 8 review I1). At most one re-arm per device per 5 minutes, so a board
   * that cannot load the disk is not woken in a loop. Null = never.
   */
  netNextRearmedAt: timestamp('net_next_rearmed_at', { withTimezone: true }),

  // --- PaulaNET Phase 4 (spec 2026-10-16 §3): files sent to the Amiga ---
  /** Cursor, bumped on every change of this board's send queue; the poll's `xfer.v`, echoed as ?xferAck=. */
  sendVersion: integer('send_version').notNull().default(0),
  /** NET: volumes (spec 2026-10-30): cursor bumped on every new remote request; the poll's `req.v`, echoed as ?reqAck=. */
  reqVersion: integer('req_version').notNull().default(0),
  /** Transfer's protocol on the board's connection (?rxv=): 2 to 5 (5: DELETE … one, spec 2026-10-31 §9); null before a 1.22 board reports. */
  rxProto: integer('rx_proto'),
  /** Transfer's browsing switch from READY 3 (?browse=1). */
  browseOn: boolean('browse_on').notNull().default(false),
  /**
   * NET: volumes phase 2 (spec 2026-10-31 §4.3): Transfer's writing switch from READY 4 (?write=1, with rxv=4 and
   * browse=1). Cleared whenever browse_on is (Transfer gone). Writes are offered only while it is true.
   */
  writeOn: boolean('write_on').notNull().default(false),
  /** The receiver state the board last reported (?rx=): c connected, r refused, u unreachable, - unknown/off. */
  sendRx: text('send_rx'),
  sendRxAt: timestamp('send_rx_at', { withTimezone: true }),
  // fw 1.19.0 (spec 2026-10-18 §6): the board key's first 4 hex digits (status upKey), shown beside Receive's
  // "Trusted board AB12" so the person can compare them. null until a 1.19.0 board reports it.
  upKey: text('up_key'),

  // --- ROM boards (Kickstart ROM adapter, migration 0062; src/lib/rom/) ---
  /** 'floppy' | 'rom' | 'combo' (src/lib/device-kind.ts): set at registration from "kind"; a floppy row moves to
   *  'combo' and back from its status reports (mount.ts kindPatch, migration 0068), a 'rom' row never moves. */
  kind: text('kind').notNull().default('floppy'),
  /**
   * A combined board's hardware, as its status reports it ("board":"pim726"|"revd", 2026-12-02): picks its firmware line
   * (firmware-product.ts productOfDevice: revd -> combo-revd, else combo). Null: never said (a board before it, or not
   * combined); cleared when the row goes back to floppy (mount.ts kindPatch).
   */
  board: text('board'),
  /**
   * Rev D's floppy power (status "floppy":{"power":bool}, 2026-12-02): whether the floppy power header's +5V is there.
   * False: the board runs from the ROM socket's 5 V (the Amiga's floppy connector unpowered). Null: a board that has no
   * such sense (every board but rev D), or never said.
   */
  floppyPower: boolean('floppy_power'),
  /**
   * One Amiga, two boards (romnet spec phase 5): the other board on the same Amiga (a WiFiFloppy and a wifirom), set
   * by the person on both rows at once (src/lib/amiga-link.ts); null: this board's Amiga has no other. The pair is one
   * row under NET:, served by one board at a time.
   */
  sameAmigaAs: text('same_amiga_as'),
  /** Which link serves the pair: 'auto' (the faster: the wifirom's romnet), 'floppy' or 'rom'. The same on both rows. */
  linkPrefer: text('link_prefer').notNull().default('auto'),
  /** The board's last ROM report (adapters, images, job ack); null = never reported, or a floppy board. */
  romState: jsonb('rom_state').$type<RomState>(),
  romStateAt: timestamp('rom_state_at', { withTimezone: true }),
  /** Cursor, bumped on every rom_jobs insert; wakes the poll. */
  romJobVersion: integer('rom_job_version').notNull().default(0),
  /** The boot menu's settings (migration 0063, src/lib/rom/menu-config.ts); null = defaults. */
  romMenu: jsonb('rom_menu').$type<RomMenuConfig>(),
  // --- romnet from the web app (2026-12-02, migration 0069; src/lib/rom/net.ts) ---
  /** romnet on or off, as the person chose in Board settings. Meaningful only once romNetVersion > 0. */
  romNet: boolean('rom_net').notNull().default(false),
  /**
   * Cursor, bumped on every save; the board echoes ?romNetAck= and takes "romNet":{seq,on} from every body. 0 = never
   * chosen here: the board keeps its own (on on a combined board, the console's word on the main board). The board's
   * ack and what it does now come back in rom_state.net.
   */
  romNetVersion: integer('rom_net_version').notNull().default(0),
  /** The adapter port romnet runs on ('A' | 'B'), saved with romNet; a one-port board only ever has 'A'. */
  romNetPort: text('rom_net_port').notNull().default('A'),

  // --- Wi-Fi networks from the web app (2026-11-15, migration 0060; src/lib/wifi-networks.ts) ---
  /**
   * The board's saved network names, as it last reported them (the status report's `wifi` tail): each name's octets
   * in lowercase hex, in saved order -- never a password. Null = this firmware does not report them (older, or a
   * build without the tail; cleared when a report names a different firmware without it).
   */
  wifiNets: text('wifi_nets').array(),
  /** The index in wifiNets of the network the board is on now; null = none or not known. */
  wifiCurrent: integer('wifi_current'),
  /** The firmwareVersion of the report that last carried the tail: a later report naming another build without it
   *  means that build cannot report (the tail rides only when it changed, so its absence alone says nothing). */
  wifiFirmware: text('wifi_firmware'),
  /** The board's setup page opened on request stays open until then; null = closed (as last reported). */
  wifiSetupUntil: timestamp('wifi_setup_until', { withTimezone: true }),
  /**
   * The instruction CURSOR: bumped on every request (open the setup page, close it, remove a network, or cancel one
   * still waiting -- op 'none'). The poll carries wifi.v; the board fetches GET /api/device/wifi when it moved past
   * its ack, handles the seq once, and acks it (?wifiAck= on the poll, `ack` in the tail).
   */
  wifiSeq: integer('wifi_seq').notNull().default(0),
  /** 'none' | 'open' | 'close' | 'remove': what wifiSeq asks. */
  wifiOp: text('wifi_op').notNull().default('none'),
  /** remove: the network's name in hex (one of wifiNets). A cancel keeps the name of the remove it withdrew. */
  wifiOpSsid: text('wifi_op_ssid'),
  /** A cancel (op 'none'): the op it withdrew ('open' | 'close' | 'remove'), so the answer can be worded by it. */
  wifiCancelled: text('wifi_cancelled'),
  /** When wifiSeq was asked: an open older than WIFI_OPEN_TTL_MS goes out as 'none'. */
  wifiOpAt: timestamp('wifi_op_at', { withTimezone: true }),
  /** The board's ack as last reported; null = never. */
  wifiAck: integer('wifi_ack'),
  /** What wifiAck came to on the board: 'ok' | 'none' | 'disk' | 'only_one' | 'in_use' | 'not_saved' | 'write_failed'
   *  | 'subnet' | 'unknown'; null = nothing handled since it started. */
  wifiResult: text('wifi_result'),

  /**
   * 'queued' | 'downloading' | 'applying' | 'failed', as the device reports.
   * Null means nothing in flight. It is telemetry for the operator -- it no
   * longer decides whether the poll wakes, which is what the cursor above is
   * for.
   */
  firmwareUpdateState: text('firmware_update_state'),
  firmwareUpdateError: text('firmware_update_error'),

  // Desired state. Null across all three means ejected -- there is no separate
  // "ejected" flag, because "no disk is desired" and "eject" are the same fact.
  desiredSha256: text('desired_sha256'),
  desiredGameId: text('desired_game_id'),
  desiredDiskNo: integer('desired_disk_no'),
  // Primary-key reference to the exact disks row desired. (gameId, diskNo, orgId)
  // is not guaranteed unique -- re-ingesting a corrected image for the same
  // game and disk number lands a second disks row instead of replacing the
  // first (see src/app/api/ingest/complete/route.ts's stableId keyed on sha).
  // readDesired joins on this column so it can never pick the wrong row.
  desiredDiskId: text('desired_disk_id'),
  desiredSetAt: timestamp('desired_set_at', { withTimezone: true }),

  // Monotonic. The long-poll compares the device's `since` against this; an
  // integer is unambiguous where a timestamp is not, under clock skew or two
  // updates in the same millisecond.
  desiredVersion: integer('desired_version').notNull().default(0),

  lastError: text('last_error'),
  lastErrorAt: timestamp('last_error_at', { withTimezone: true }),
  createdAt: timestamp('created_at', { withTimezone: true }).notNull().defaultNow(),
}, (t) => [index('devices_org_idx').on(t.orgId)]);

export const pairingCodes = pgTable('pairing_codes', {
  code: text('code').primaryKey(),
  orgId: text('org_id').notNull(),
  createdByUserId: text('created_by_user_id').notNull(),
  /** The board's name as typed when the code was minted (plan 2026-10-17 R8); null = none given. register uses it. */
  name: text('name'),
  expiresAt: timestamp('expires_at', { withTimezone: true }).notNull(),
  consumedAt: timestamp('consumed_at', { withTimezone: true }),
  createdAt: timestamp('created_at', { withTimezone: true }).notNull().defaultNow(),
}, (t) => [index('pairing_codes_org_idx').on(t.orgId)]);
