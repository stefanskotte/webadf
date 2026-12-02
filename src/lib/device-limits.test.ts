import { describe, it, expect } from 'vitest';
import { readFileSync } from 'node:fs';
import { DC_TITLE_MAX, DC_LABEL_MAX } from './device-limits';
import { FIRMWARE_VERSION_MAX } from './firmware-version';
import { buildXfer, buildReq } from './xfer-wire';
import { buildRomJob, romJobArgsSchemas } from './rom/job-wire';
import { ROM_UPDATE_BUDGET } from './rom/fw-offer-rules';

const header = readFileSync('wifi-floppy/firmware/src/device_client.h', 'utf8');
const define = (name: string): number => {
  const m = new RegExp(`#define ${name}\\s+(\\d+)`).exec(header);
  expect(m, `${name} not found in device_client.h`).not.toBeNull();
  return Number(m![1]);
};

describe('the firmware bounds the server respects', () => {
  it('matches the C header, which is the source of truth', () => {
    expect(DC_TITLE_MAX).toBe(define('DC_TITLE_MAX'));
    expect(DC_LABEL_MAX).toBe(define('DC_LABEL_MAX'));
  });

  /**
   * The check that matters. The firmware refuses a truncated poll body
   * OUTRIGHT -- it does not parse a prefix -- so a body over the buffer does
   * not cost the last field, it costs the whole instruction: the board stops
   * mounting and ejecting, and because it can never parse the body it can
   * never report anything either.
   *
   * Computed from the real worst case rather than eyeballed, so the next
   * field added to this body fails a test instead of failing a board.
   */
  it('leaves the worst-case poll body inside DC_POLL_BODY_BYTES', () => {
    const SHA = 64, ID = 64;
    const disk =
      '{"version":4294967295'
      + `,"desired":{"sha256":"${'a'.repeat(SHA)}"`
      + `,"diskId":"${'b'.repeat(ID)}"`
      + `,"gameId":"${'c'.repeat(ID)}"`
      + `,"game":"${'G'.repeat(DC_TITLE_MAX)}"`
      + ',"diskNo":4294967295,"diskCount":4294967295'
      + `,"label":"${'L'.repeat(DC_LABEL_MAX)}"`
      + ',"writeProtected":false}';
    const update =
      `,"update":{"version":"${'v'.repeat(FIRMWARE_VERSION_MAX)}"`
      + ',"sequence":4294967295'
      + `,"sha256":"${'d'.repeat(SHA)}"`
      + ',"sizeBytes":4294967295'
      // ed25519 signature, base64: 64 bytes -> 88 chars.
      + `,"signature":"${'s'.repeat(88)}"`
      + `,"keyId":"${'k'.repeat(64)}"`
      + ',"instructionVersion":4294967295}}';
    // Task 4: the write request rides the same poll (spec §5.3). diskId is
    // exactly 36 chars (the stableId pattern, global-constraints.md), not
    // ID's 64 -- nfc_write_disk_id is a real disks.id, never free text.
    //
    // readNfcWriteRow reads games.title RAW (unbounded), but the poll route
    // bounds nfcWrite.title to DC_TITLE_MAX before it goes on the wire, the
    // same way readDesired bounds `game` -- see the comment where the route
    // does that. So the worst case modeled here is DC_TITLE_MAX CODE UNITS
    // (what .slice(0, DC_TITLE_MAX) leaves), each costing the worst possible
    // number of JSON-encoded bytes.
    //
    // That worst case is not a 4-byte UTF-8 character (review round 1
    // finding): it is a control character, which JSON.stringify escapes to
    // `\u00XX` -- 6 ASCII bytes for one source code unit, more than any
    // unescaped character (including a 4-byte one) can cost. Built with
    // JSON.stringify, not the hand-quoted style above, so what lands here is
    // the ACTUAL escaped bytes the server's Response.json would produce, not
    // an approximation of them.
    const worstTitle = JSON.stringify('\u0000'.repeat(DC_TITLE_MAX));
    const nfcWrite =
      ',"nfcWrite":{"seq":4294967295'
      + `,"diskId":"${'e'.repeat(36)}"`
      + `,"title":${worstTitle}}`;

    // Multi-disk plan R1: `next` is minimal -- a real 36-char disk id, a
    // sha256 and a disk number -- because a desired-shaped object would not fit.
    const next =
      `,"next":{"diskId":"${'f'.repeat(36)}"`
      + `,"sha256":"${'a'.repeat(SHA)}"`
      + ',"diskNo":4294967295}';
    const nfcKind = ',"kind":"next"';
    // OLED layouts: displayVersion rides every body answering a poll that sent
    // displayAck (an int4 column; the u32 maximum is the generous bound).
    const display = ',"displayVersion":4294967295';

    // Buffer.byteLength, not .length: DC_POLL_BODY_BYTES is a byte budget,
    // and .length counts UTF-16 code units -- fine while every field above
    // was ASCII, but wrong now that nfcWrite's title is escaped multi-byte
    // sequences.
    //
    // With next, nfcWrite, nfcWrite.kind, displayVersion and secondDrive this was 1,458 bytes.
    const drive = ',"secondDrive":{"seq":4294967295,"mode":"df1"}';
    // DF1 any disk (spec 2026-10-14 §4.2): `df1` rides every body to a board that sends df1Ack (fw 1.12.0+); the
    // worst case is a pick (a 64-hex digest). With it the body is 1,557 bytes, past the old 1,536-byte buffer, so
    // 1.12.0 raised DC_POLL_BODY_BYTES (plan ruling 5).
    const df1 = `,"df1":{"v":4294967295,"sha256":"${'a'.repeat(SHA)}"}`;
    // PaulaNET Phase 4 (fw 1.14.0): `xfer` rides every body to a board that sends xferAck -- the queue itself travels
    // in its own response (GET /api/device/send/queue), so the poll carries only the cursor.
    const xfer = `,"xfer":${JSON.stringify(buildXfer(4294967295, '255.255.255.255'))}`;
    // NET: volumes: `req` rides every body to a board that sends reqAck (the requests themselves travel in GET /api/device/req).
    const req = `,"req":${JSON.stringify(buildReq(4294967295))}`;
    // Wi-Fi networks (2026-11-15): `wifi` rides every body to a board that sends wifiAck -- the cursor only; the
    // instruction, which can carry a 32-octet name, travels in GET /api/device/wifi.
    const wifi = ',"wifi":{"v":4294967295}';
    // Original drive (rev C, 2026-11-19): `origDrive` rides every body to a board that sends origAck.
    const orig = ',"origDrive":{"seq":4294967295,"mode":"auto"}';
    // Quick boot (spec 2026-12-01): `quickBoot` rides every body to a board that sends `qb`. Its title and label are bounded
    // like `desired`'s, and escaped at their worst (control characters, as nfcWrite's title above).
    const quickBoot = `,"quickBoot":{"version":4294967295,"sha256":"${'a'.repeat(SHA)}","diskId":"${'q'.repeat(36)}"`
      + `,"title":${worstTitle},"label":${JSON.stringify('\u0000'.repeat(DC_LABEL_MAX))}}`;
    const worst = Buffer.byteLength(disk + next + display + drive + df1 + xfer + req + wifi + orig + quickBoot + update + nfcWrite + nfcKind, 'utf8');
    const budget = define('DC_POLL_BODY_BYTES');
    // A board before 1.12.0 sends no df1Ack and is never sent `df1`: its worst case must still fit ITS buffer.
    expect(worst - Buffer.byteLength(df1 + xfer + req + wifi + orig + quickBoot, 'utf8'), 'a 1.11 board keeps its 1,536-byte buffer').toBeLessThan(1536);
    // A board before quick boot sends no `qb` and is never sent `quickBoot`: it keeps its buffer.
    const withoutQb = worst - Buffer.byteLength(quickBoot, 'utf8');
    expect(withoutQb, `without quickBoot ${withoutQb} bytes against a ${budget}-byte buffer`).toBeLessThan(budget);
    // Reported rather than just asserted, so a future reader sees the margin
    // instead of rediscovering it. With quickBoot the worst case is 2,309 bytes: quick-boot firmware has to raise
    // DC_POLL_BODY_BYTES past it (the 1,792 of fw 1.25 does not hold it).
    expect(worst, `worst-case body ${worst} bytes against a ${budget}-byte buffer (quick boot firmware must raise DC_POLL_BODY_BYTES)`)
      .toBeLessThan(budget);
  });

  // Review Focus 4: 1.14.0 and 1.15.0 copy `xfer` into a 48-byte buffer (dc_take_xfer's `static char obj[48]`), and
  // json_object refuses an object that does not fit -- those boards would then drop xfer whole and never send again.
  // Measured on the product helper's output, not a typed string (pre-flight F8).
  // Wi-Fi networks (2026-11-15): dc_take_wifi copies `wifi` into a 32-byte buffer.
  it('keeps the wifi cursor object inside the board\'s 32-byte buffer', () => {
    expect(Buffer.byteLength(JSON.stringify({ v: 4294967295 }), 'utf8') + 1).toBeLessThanOrEqual(32);
  });

  it('keeps the worst xfer object inside the 48-byte buffer every sending board has', () => {
    const obj = JSON.stringify(buildXfer(4294967295, '255.255.255.255'));
    expect(Buffer.byteLength(obj, 'utf8') + 1).toBeLessThanOrEqual(48);
    expect(JSON.parse(obj)).toEqual({ v: 4294967295, ip: '255.255.255.255' });
    expect(buildXfer(3, null)).toEqual({ v: 3 });
  });

  // One Amiga, two boards (romnet spec phase 5): xfer.standby goes only to a board that echoes xferStandby (the poll
  // route): the floppy that does reads xfer into 64 bytes, the main board into 96.
  it('keeps the worst xfer object with standby inside the 64 bytes of a board that reads it, never the 48 of one that does not', () => {
    const obj = JSON.stringify(buildXfer(4294967295, '255.255.255.255', true));
    expect(Buffer.byteLength(obj, 'utf8') + 1).toBeLessThanOrEqual(64);
    expect(Buffer.byteLength(obj, 'utf8') + 1).toBeGreaterThan(48);   // why the route sends it only on an echo
  });

  // ROM boards (2026-11-27): `romJob` rides the poll of a board that sends romAck. The main board's poll buffer is
  // 4096 bytes (rom_client.c BODY_MAX); an arrange of 32 images, each {crc, size}, plus the default and the cursor
  // fields every ROM board body carries must fit it.
  it('fits a 32-entry arrange job inside the ROM board 4096-byte poll buffer', () => {
    const img = { crc: 'abcdef01', size: 524288 };
    const body = JSON.stringify({
      version: 4294967295, desired: null, instructionVersion: 4294967295,
      romJob: buildRomJob({ seq: 4294967295, kind: 'arrange', args: { order: Array.from({ length: 32 }, () => img), default: img } }),
    });
    expect(Buffer.byteLength(body, 'utf8')).toBeLessThan(4096);
  });

  // The boot menu job: the main board takes args up to rc_job_t.args (rom_client.h, 6656) and a poll body up to BODY_MAX
  // (rom_client.c, 8192 since its OTA: room for the `update` offer beside the job), both read from the C. Worst case: a 32-character title, a two-digit trigger (k 15) and 32
  // items whose names and notes are all 2-byte UTF-8 (Latin-1) characters, every one a ROM: library item (`l: 1`, still
  // taken) with a two-digit start-up key (`f: 10` on all 32; the web sends f only when set, and keys are unique, so it
  // never sends this many: a bound, not a job; start-up keys 2026-11-28).
  it('fits the worst boot menu job (32 items of 2-byte characters, each with f: 10) in the main board\'s args and poll budgets', () => {
    const main = (f: string) => readFileSync(`wifi-rom/firmware/mainboard/src/${f}`, 'utf8');
    const argsMax = Number(/char args\[(\d+)\]/.exec(main('rom_client.h'))?.[1]);
    const bodyMax = Number(/#define BODY_MAX\s+(\d+)/.exec(main('rom_client.c'))?.[1]);
    expect(argsMax).toBe(6656);
    expect(bodyMax).toBe(8192);
    const args = {
      t: 'é'.repeat(32), c: 60, k: 15,
      i: Array.from({ length: 32 }, (_, n) => ({ c: (0x10000000 + n).toString(16), s: 524288, n: 'é'.repeat(32), o: 'ÿ'.repeat(24), h: 1, l: 1, f: 10 })),
    };
    expect(romJobArgsSchemas.menu.safeParse(args).success).toBe(true);
    const argBytes = Buffer.byteLength(JSON.stringify(args), 'utf8');
    // ...and the main board's automatic `update` offer in the same body (wifirom OTA): the longest version, the
    // widest numbers (readFirmwareInstruction's shape, under ROM_UPDATE_BUDGET).
    const update = {
      version: `999.999.999+g${'f'.repeat(51)}`, sequence: 4294967295, sha256: 'f'.repeat(64), sizeBytes: 2097152,
      signature: `${'A'.repeat(86)}==`, keyId: `wf-${'f'.repeat(16)}`,
    };
    expect(update.version.length).toBe(64);
    const body = JSON.stringify({
      version: 4294967295, desired: null, instructionVersion: 4294967295,
      // romnet from the web app (2026-12-02): on every body to a board that sends romNetAck
      romNet: { seq: 4294967295, on: false },
      romJob: buildRomJob({ seq: 4294967295, kind: 'menu', args }), update,
    });
    const bodyBytes = Buffer.byteLength(body, 'utf8');
    // The worst case, not a small one: the 5628 bytes rom_client.h counts (5403 before the keys, + 7 x 32 for `,"f":10`
    // and 1 for the two-digit trigger); with the offer, still over 2 KB under the buffer.
    expect(argBytes).toBe(5628);
    // The args buffer holds the string and its NUL.
    expect(argBytes, `worst-case menu args ${argBytes} bytes against ${argsMax}`).toBeLessThan(argsMax);
    expect(bodyBytes, `worst-case menu poll body ${bodyBytes} bytes against ${bodyMax}`).toBeLessThan(bodyMax);
    expect(Buffer.byteLength(JSON.stringify({ update }))).toBeLessThanOrEqual(ROM_UPDATE_BUDGET);
  });
});
