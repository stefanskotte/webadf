import { z } from 'zod';
import { requireDevice, deviceAuthResponse } from '@/lib/device-auth';
import { recordStatus } from '@/lib/mount';
import { firmwareVersionSchema } from '@/lib/firmware-version';
import { updateStateSchema, updateProtocolSchema } from '@/lib/firmware-update-state';
import { i2cAddrsSchema } from '@/lib/i2c-scan';
import { joinFailSchema } from '@/lib/join-fail';
import { lastBootSchema } from '@/lib/last-boot';
import { NFC_FAIL_RE } from '@/lib/nfc/fail';
import { writeFailSchema } from '@/lib/write-fail';
import { romStateSchema } from '@/lib/rom/state';
import { recordRomState } from '@/lib/rom/board';
import { sendMenuAfterAdd } from '@/lib/rom/menu';
import { offerRomFirmware } from '@/lib/rom/fw-offer';
import { WIFI_HEX_RE, WIFI_NETS_MAX } from '@/lib/wifi-networks';
import { hasRom, isRomOnly } from '@/lib/device-kind';

export const maxDuration = 60;

const SHA256_RE = /^[0-9a-f]{64}$/;

const statusBody = z.object({
  // null means "I am holding no disk" — an honest report, not an instruction.
  mountedSha256: z.string().regex(SHA256_RE).nullable(),
  // A UUID naming the exact disks row held, not the sha-keyed blob -- lets
  // recordStatus populate mounted_game_id/mounted_disk_no without a
  // non-unique (orgId, sha256) lookup. No .default(null) here or below: an
  // absent key must parse to `undefined`, not `null`, so recordStatus can
  // tell "not reported" from "explicitly cleared" and leave the column alone
  // rather than wiping it on every partial/heartbeat report.
  mountedDiskId: z.string().min(1).max(64).nullable().optional(),
  // The desired_version this report reflects (spec §4). Optional: older
  // firmware, or a report sent before any version has ever been observed.
  version: z.number().int().nonnegative().optional(),
  // Telemetry, like rssi and psramFree below: optional, and ABSENT means
  // "not reported" rather than "cleared" (the same rule mountedDiskId's note
  // above states). A board sends it on every heartbeat, which is what stops
  // devices.firmware_version being whatever was true at pairing. Nullable so
  // a board with no version can say so explicitly rather than by omission.
  firmwareVersion: firmwareVersionSchema.nullable().optional(),
  // All four DROP a value they cannot use rather than rejecting the report.
  // The rssi note above states the rule: telemetry validation must never be
  // able to reject the whole report -- and with it the load-bearing
  // mountedSha256 -- over a field nobody acts on precisely. A 2b board
  // reporting a state this server predates, or a driver returning protocol
  // 16, must not stop the server learning what disk the board holds.
  updateProtocol: updateProtocolSchema.optional().catch(undefined),
  firmwareUpdateState: updateStateSchema.nullable().optional().catch(undefined),
  firmwareUpdateError: z.string().max(200).nullable().optional().catch(undefined),
  /** The highest firmware instruction the board has seen. Monotonic server-side. */
  firmwareInstructionAck: z.number().int().min(0).optional().catch(undefined),
  // TRACK_MAX_BYTES of the running build (psram_image.h). Dropped, not
  // rejected, when out of range -- the telemetry rule above -- and an absent
  // value then reads as a legacy board (13312), the safe side.
  trackMaxBytes: z.number().int().min(1024).max(65536).optional().catch(undefined),
  // HD spec §5.5: the drive-ID responder is built in. Only ever sent as true;
  // absent means "cannot play HD" (see recordStatus). Dropped, not rejected,
  // when malformed -- the telemetry rule above.
  playsHd: z.boolean().optional().catch(undefined),
  // Whether the board's Si512 reader answered its init (spec §5). Absent
  // leaves the column alone -- the same rule as every other optional field
  // here -- rather than a board that predates this field reading as either
  // state.
  nfcReader: z.enum(['present', 'absent']).optional().catch(undefined),
  // The boot I2C scan (fw 1.17.0): integers 0x08-0x77, at most eight. Anything else is dropped whole -- the
  // telemetry rule above -- and recordStatus then treats the report as one without a scan.
  i2c: i2cAddrsSchema.optional().catch(undefined),
  // The boot trail (fw 1.18.2): the previous boot, once a boot; and the newest failed tag event's reason
  // ("locked:0x14@A2", at most 23 characters on the board). Telemetry: dropped whole when malformed.
  lastBoot: lastBootSchema.optional().catch(undefined),
  nfcFail: z.string().max(32).regex(NFC_FAIL_RE).optional().catch(undefined),
  upKey: z.string().regex(/^[0-9a-f]{4}$/).optional().catch(undefined),
  // Disk writes the board lost since it started (2026-12-20, src/lib/write-fail.ts). Dropped whole when malformed.
  writeFail: writeFailSchema.optional().catch(undefined),   // fw 1.19.0: the board key's first 4 digits
  // Wi-Fi joins that failed before the board got online (src/lib/join-fail.ts). Dropped whole when malformed.
  joinFail: joinFailSchema.optional().catch(undefined),
  // Multi-disk spec §3.5: what the idle slot holds. Telemetry -- dropped, never rejected.
  preload: z.object({ sha256: z.string().regex(SHA256_RE), state: z.enum(['loading', 'ready']) })
    .nullable().optional().catch(undefined),
  // OLED layouts spec §7. All telemetry: dropped, never rejected. displayLayouts
  // absent alongside a firmwareVersion reads as "no" (recordStatus, the playsHd
  // rule). displayVersion is the board's displayAck (the highest version it
  // has handled, applied OR rejected) and is capped at the int4 column's
  // range, so a wild u32 is dropped instead of failing the whole UPDATE.
  displayLayouts: z.boolean().optional().catch(undefined),
  displayVersion: z.number().int().min(0).max(2_147_483_647).optional().catch(undefined),
  // Truncated, not dropped: dropping it while displayVersion is still stored
  // would make a rejected layout read as applied.
  displayError: z.string().transform((v) => v.slice(0, 80)).nullable().optional().catch(undefined),
  // DF1 telemetry (fw 1.7.6+). Dropped, never rejected -- the telemetry rule above.
  sel1Wired: z.boolean().optional().catch(undefined),
  df1Seen: z.boolean().optional().catch(undefined),
  // DF1 setting (fw 1.9.0+): the mode the board runs, its driveAck, and what DF1 holds.
  // Dropped, never rejected -- the telemetry rule above.
  secondDrive: z.enum(['off', 'df1', 'net']).optional().catch(undefined),
  driveVersion: z.number().int().min(0).max(2_147_483_647).optional().catch(undefined),
  df1Sha256: z.string().regex(SHA256_RE).nullable().optional().catch(undefined),
  // PaulaNET Network mode (fw 1.11.0, spec 2026-10-12 §4): only in Network mode. Each field dropped on its
  // own when malformed, the object dropped when it is not one -- the telemetry rule above.
  net: z.object({
    driver: z.number().int().min(0).max(999_999).optional().catch(undefined),
    amigaIp: z.string().regex(/^(25[0-5]|2[0-4]\d|1?\d?\d)(\.(25[0-5]|2[0-4]\d|1?\d?\d)){3}$/).optional().catch(undefined),
    framesIn: z.number().int().min(0).max(999_999_999).optional().catch(undefined),
    framesOut: z.number().int().min(0).max(999_999_999).optional().catch(undefined),
  }).optional().catch(undefined),
  // Board server override (fw 1.13.0): dropped when malformed -- the telemetry rule above.
  server: z.object({ custom: z.boolean(), tls: z.enum(['verify', 'noverify']) }).optional().catch(undefined),
  // Wi-Fi networks (2026-11-15, src/lib/wifi-networks.ts): the saved names in hex (never a password), the one the
  // board is on, its instruction ack and what it came to, and how long the setup page stays open. Sent only when it
  // changed. Dropped whole when malformed -- the telemetry rule above.
  wifi: z.object({
    nets: z.array(z.string().regex(WIFI_HEX_RE)).max(WIFI_NETS_MAX),
    cur: z.number().int().min(-1).max(WIFI_NETS_MAX - 1),
    ack: z.number().int().min(0).max(2_147_483_647),
    res: z.string().max(16).nullable(),
    setup: z.number().int().min(0).max(3600),
  }).optional().catch(undefined),
  // Original drive (rev C, 2026-11-19, src/lib/orig-drive.ts): the stored mode, its origAck, whether a drive was
  // found at this power-on and whether it is DF0 now. Only boards with the expander send it. Dropped whole when
  // malformed -- the telemetry rule above.
  origDrive: z.object({
    mode: z.enum(['auto', 'off']),
    version: z.number().int().min(0).max(2_147_483_647),
    present: z.boolean(),
    active: z.boolean(),
  }).optional().catch(undefined),
  // ROM board report (src/lib/rom/state.ts): only kept for a device that hosts ROMs (kind 'rom' or 'combo',
  // device-kind.ts). Dropped whole when malformed -- the telemetry rule above.
  rom: romStateSchema.optional().catch(undefined),
  // Combined board (spec 2026-12-02 §6, Ruling 3): the floppy firmware built with the ROM host says "combo" in every
  // report that names its firmware; recordStatus moves a floppy row to combo and back (kindPatch), never a 'rom' row.
  // Dropped, never rejected, when it is anything else -- the telemetry rule above.
  kind: z.enum(['floppy', 'combo']).optional().catch(undefined),
  // ... and its board beside it (2026-12-02: one firmware line per board, firmware-product.ts): 'pim726' (the rev B
  // trial) or 'revd'. Kept only with "kind":"combo" (boardPatch); anything else dropped -- the telemetry rule.
  board: z.enum(['pim726', 'revd']).optional().catch(undefined),
  // Rev D's floppy power (2026-12-02): the floppy power header's +5V there or not. Only rev D sends it. Dropped whole
  // when malformed -- the telemetry rule.
  floppy: z.object({ power: z.boolean() }).optional().catch(undefined),
  error: z.string().max(500).nullable().optional(),
  psramFree: z.number().int().nonnegative().nullable().optional(),
  // Real WiFi RSSI ranges roughly -100..0 dBm, but a marginal link can report
  // well past that before the radio gives up entirely. Widened to -200..20
  // deliberately: telemetry validation must never be able to reject the
  // whole report -- and with it the load-bearing mountedSha256 -- over a
  // signal-strength number nobody acts on precisely.
  rssi: z.number().int().min(-200).max(20).nullable().optional(),
});

async function readJsonBody(request: Request): Promise<unknown | null> {
  try {
    return await request.json();
  } catch {
    return null;
  }
}

export async function POST(request: Request) {
  let device;
  try {
    device = await requireDevice(request);
  } catch (e) {
    const res = deviceAuthResponse(e);
    if (res) {
      // A cached 401 served against the wrong bearer would be a cross-tenant
      // leak; no response on this device-facing route may be cached.
      res.headers.set('cache-control', 'no-store');
      return res;
    }
    throw e;
  }

  const body = await readJsonBody(request);
  if (body === null) {
    return Response.json(
      { error: 'invalid_json' },
      { status: 400, headers: { 'cache-control': 'no-store' } },
    );
  }

  const parsed = statusBody.safeParse(body);
  if (!parsed.success) {
    // { error: 'invalid_body', detail: ... } rather than the flattened object
    // living directly under `error` -- a C client parsing `error` as a string
    // could not otherwise tell this 400 apart from every other error shape
    // in the protocol, all of which put a plain string there.
    return Response.json(
      { error: 'invalid_body', detail: z.flattenError(parsed.error) },
      { status: 400, headers: { 'cache-control': 'no-store' } },
    );
  }

  const recorded = await recordStatus(device.deviceId, {
    mountedSha256: parsed.data.mountedSha256,
    mountedDiskId: parsed.data.mountedDiskId,
    version: parsed.data.version,
    firmwareVersion: parsed.data.firmwareVersion,
    updateProtocol: parsed.data.updateProtocol,
    firmwareUpdateState: parsed.data.firmwareUpdateState,
    firmwareUpdateError: parsed.data.firmwareUpdateError,
    firmwareInstructionAck: parsed.data.firmwareInstructionAck,
    error: parsed.data.error,
    psramFree: parsed.data.psramFree,
    rssi: parsed.data.rssi,
    trackMaxBytes: parsed.data.trackMaxBytes,
    playsHd: parsed.data.playsHd,
    nfcReader: parsed.data.nfcReader,
    i2c: parsed.data.i2c,
    lastBoot: parsed.data.lastBoot,
    nfcFail: parsed.data.nfcFail,
    upKey: parsed.data.upKey,
    writeFail: parsed.data.writeFail,
    joinFail: parsed.data.joinFail,
    preload: parsed.data.preload,
    displayLayouts: parsed.data.displayLayouts,
    displayVersion: parsed.data.displayVersion,
    displayError: parsed.data.displayError,
    sel1Wired: parsed.data.sel1Wired,
    df1Seen: parsed.data.df1Seen,
    secondDrive: parsed.data.secondDrive,
    driveVersion: parsed.data.driveVersion,
    df1Sha256: parsed.data.df1Sha256,
    net: parsed.data.net,
    server: parsed.data.server,
    wifi: parsed.data.wifi,
    origDrive: parsed.data.origDrive,
    kind: parsed.data.kind,
    board: parsed.data.board,
    floppyPower: parsed.data.floppy?.power,
  });

  // The kind comes back from recordStatus's own write (after this report's own kind move): a floppy's report costs no
  // further query. A floppy board's rom field is ignored: only a board that hosts ROMs (a 'rom' main board or a
  // 'combo' board) has ROM state.
  if (recorded && hasRom(recorded.kind)) {
    if (parsed.data.rom) {
      const { addDone } = await recordRomState(device.deviceId, parsed.data.rom);
      // An add is done: send the boot menu again so the new ROM's name reaches the Amiga (best effort).
      if (addDone) await sendMenuAfterAdd(device.deviceId).catch(() => undefined);
    }
  }
  if (recorded && isRomOnly(recorded.kind)) {
    // A ROM main board that can update is offered the newest wifirom release by itself (fw-offer-rules.ts), after this
    // report is recorded so the rule reads what it just said (its version, a failure). Best effort: a failed offer
    // must not cost the report, and the next report decides again. Never a combined board: its firmware is the combo
    // line, updated the floppy's way (an Update click), and wifirom's image would not boot on it.
    await offerRomFirmware(device.deviceId).catch(() => undefined);
  }

  return new Response(null, { status: 204, headers: { 'cache-control': 'no-store' } });
}
