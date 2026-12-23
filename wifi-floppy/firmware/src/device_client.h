#ifndef DEVICE_CLIENT_H
#define DEVICE_CLIENT_H
// The whole §10 device-contract state machine (see docs/superpowers/specs/
// 2026-08-30-device-firmware-protocol-design.md §4), pure C so it runs in
// the host test build. It talks to the network only through `transport_t`
// (Task 5) and parses only through `http_*` (Task 4) and `json_scan.h`
// (this task).
//
// RULE: this file (device_client.c) may not include any pico-sdk or lwIP
// header -- only C standard headers and the project's own pure headers.
// That is the property that keeps it host-testable, and it degrades
// silently: one include and nothing announces the loss. If it seems to
// need one, the seam is in the wrong place.
#include <stdint.h>
#include <stdbool.h>
#include "transport.h"
#include "display_layout.h"   // pure: layout_t, for dc_display_verdict_t
#include "drive_store.h"
#include "orig_drive.h"      // pure: df1_mode_t

// Rev D's floppy power report (dc_set_floppy_power) is built only where the board has the sense (the combined board's
// rev D build, WF_BOARD_REVD) and in the host tests: every other image (the plain floppy, the rev B trial) is as it
// was, byte for byte.
#ifndef DC_FLOPPY_POWER
#if (defined(WF_BOARD_REVD) && WF_BOARD_REVD) || (defined(WFMF_HOST_TEST) && WFMF_HOST_TEST)
#define DC_FLOPPY_POWER 1
#else
#define DC_FLOPPY_POWER 0
#endif
#endif
struct i2c_scan;              // i2c_scan.h; dc_set_i2c_scan keeps a pointer

typedef enum {
    DC_UNPROVISIONED, DC_IDLE_POLL, DC_FETCHING, DC_VERIFYING,
    DC_SWAPPING, DC_BACKOFF, DC_HALTED
} dc_state_t;

typedef struct {
    char     sha256[65];
    char     disk_id[65];
    uint32_t version;
    bool     write_protected;
    bool     present;          // false => desired: null => eject
} dc_desired_t;

// ---------------------------------------------------------------------
// OBSERVATIONS: what this state machine is doing, for something that shows
// it to a human. Nothing here influences the protocol -- an observer that
// does nothing must leave behaviour identical, which is what keeps the
// display from being able to break a mount.
//
// A function pointer rather than a header include, for the same reason
// transport_t is one: this file may not reference the panel, the I2C bus or
// anything else device-only, or it stops building on the host.
//
// The server has ALWAYS sent the disk's title, number and label in the poll
// body (src/lib/mount.ts). Nothing here parsed them, so the device knew only
// a 64-character digest -- which is why "show the disk name" needs no server
// change and no protocol change, only reading fields already on the wire.
#define DC_TITLE_MAX 48
#define DC_LABEL_MAX 24

typedef enum {
    DC_OBS_FETCH_BEGIN,     // a new digest is wanted; title is known
    DC_OBS_FETCH_PROGRESS,  // got/total bytes; emitted only when % changes
    DC_OBS_VERIFY,          // body complete, checking the container
    DC_OBS_MOUNTED,         // published and servable
    DC_OBS_EJECTED,         // desired: null
} dc_obs_kind_t;

typedef struct {
    dc_obs_kind_t kind;
    char     title[DC_TITLE_MAX + 1];
    char     label[DC_LABEL_MAX + 1];
    uint32_t disk_no;
    uint32_t disk_count;
    uint32_t got;
    uint32_t total;
} dc_obs_t;

typedef void (*dc_observe_fn)(void *ctx, const dc_obs_t *o);

// Returning true means "unsent writes exist for the mounted disk" -- see
// dc_set_hold below.
typedef bool (*dc_hold_fn)(void *ctx);

// Read timeout for one request/response cycle. The server holds a poll
// open for up to 25s before answering 204 (spec §4.3); a timeout at or
// under that tears down a healthy poll mid-hold and looks exactly like a
// network fault. `dc_step` needs a concrete value to pass to `read()`
// starting now, even though Task 7 is where backoff/timeout policy is
// formalised and tested end to end.
#define DC_POLL_TIMEOUT_MS 30000u

// Backoff policy (Task 7): exponential from the floor, doubling on every
// consecutive failure, capped, plus jitter derived from the injected clock
// so tests stay deterministic (see dc_enter_backoff in device_client.c).
#define DC_BACKOFF_FLOOR_MS 1000u
#define DC_BACKOFF_CAP_MS   60000u
// Phase 3 (Task 4b review I-1): after a failed fetch on the driver disk's own
// route (/api/device/image/net/<sha>), that digest is not asked for again on
// that route for this long -- then it is, so a server fault heals without a
// reboot. The DF0 route's block list is never touched by it.
#define DC_NET_RETRY_MS     60000u

// Sized from the poll body's actual shape, not guessed. readDesired()
// (src/lib/mount.ts) emits, in this order: version, sha256 (64 hex),
// diskId, gameId, game, diskNo, diskCount, label, writeProtected. The
// fixed part -- keys, punctuation, the two 64-char-capable ids, the
// 64-hex digest and three small integers -- comes to under 400 bytes;
// everything above that is headroom for the two free-text fields (`game`,
// a title, and `label`), which are `text` columns with no length limit at
// all in the schema, so no buffer size can be *proved* sufficient here.
//
// Two things matter about the ordering: `sha256` is emitted first, so a
// truncated body still yields a plausible-looking digest, while
// `writeProtected` is emitted LAST, so it is the first field a long title
// pushes off the end. Losing it silently would be a disk presented as
// writable purely because its title was long -- so this is never resolved
// by a favourable default: a truncated body is refused outright (dc_step's
// DC_IDLE_POLL/backoff path below never calls dc_handle_poll_body on one),
// which means a lost writeProtected can never present a disk as writable.
// So: the buffer is generous (~1.1 KB for the two free-text fields), AND
// truncation is recorded rather than silently swallowed -- dc_step
// refuses to act on a truncated body at all (see its DC_IDLE_POLL/backoff
// path), which is the same "touch nothing" resolution every other
// malformed-response case takes.
// DF1 any disk (spec 2026-10-14 §4.2, plan ruling 5): the poll body gains `df1`,
// ,"df1":{"v":4294967295,"sha256":"<64 hex>"} -- 99 bytes -- on every body to a
// 1.12.0+ board. With it the worst case is 1,557 bytes (device-limits.test.ts),
// past 1,536. Five statics use this size (the three dc_body_buf_t, and the two
// lift copies in dc_take_next and dc_take_nfc_write): +640 B of .bss.
// Rev C's original drive (2026-11-19) adds ,"origDrive":{"seq":4294967295,"mode":"auto"} on every body to a board
// that sends &origAck=: the worst case goes to 1,696 bytes (device-limits.test.ts), past 1,664. 1,792: five statics,
// +640 B of .bss again.
// Quick boot (spec 2026-12-01) adds ,"quickBoot":{"version":N,"sha256":"<64 hex>","diskId":"...","title":"...",
// "label":"..."} to every body to a board that sends &qb=: 281 bytes with a 64-character id and plain text, 613 with
// a 36-character id and the worst JSON escaping of a DC_TITLE_MAX title and a DC_LABEL_MAX label (\u00XX, six bytes
// a code unit, the nfcWrite title's rule in device-limits.test.ts). 1,696 + 613 = 2,309 (the web half measured the
// same worst case), so 2,560 (coordinator, 2026-12-01). Five statics, +3,840 B of .bss.
#define DC_POLL_BODY_BYTES 2560
// The combined board (WiFiFloppy + ROM, WF_ROM_HOST; spec 2026-12-02-combined-board-design.md section 1): the poll body
// also carries the ROM host's `romJob` (wifi-rom mainboard rom_client.h: args up to 6656 bytes; the worst boot menu
// job's args are 5,628, device-limits.test.ts), beside everything above (2,309 at worst): 2,309 + ,"romJob":{"seq":
// 4294967295,"kind":"fwadapter","args":} (51) + 6,656 = 9,016, so 10,240. Not this static buffer: the poll's own, in
// PSRAM, handed over by dc_set_rom (wifi-floppy src/rom_combo.c). The status report's body grows by the `rom` object
// (rom_host.c s_rom_json, 2,816) and ,"kind":"combo" (15) and ,"rom": (7): 1,808 + 2,838 = 4,646, so 4,672; its request
// by as much: 4,672 + 320 of request line and headers (the 2,048's own margin) = 4,992, so 5,120. Both PSRAM too.
// The `rom` object's diag (2026-12-02, rom_host.h ROM_HOST_STATUS_JSON_MAX: 2,816 + 640 = 3,456 with its NUL): 1,808 +
// 3,455 + 22 = 5,285, so 5,376; its request 5,376 + 320 = 5,696, so 5,760. ,"board":"pim726" (17, 2026-12-02): 5,302.
#define DC_POLL_BODY_COMBO_BYTES   10240
#define DC_STATUS_BODY_COMBO_BYTES 5376
#define DC_STATUS_REQ_COMBO_BYTES  5760
//
// Moved here from device_client.c so the server side can assert against it:
// src/lib/device-limits.test.ts computes the worst-case body from the real
// field bounds and fails if it would not fit. That matters more than it
// looks, because dc_step REFUSES a truncated body outright rather than
// parsing a prefix -- an over-long body costs the whole instruction, so the
// board stops mounting and ejecting, not merely updating.

// The status report is the one request this file POSTs a body with, so it
// needs a bigger request buffer than a bare GET line (DC_REQ_BUF_BYTES):
// two 64-hex-char fields, a mount version, an escaped error string, the
// firmware version, and two ints, plus the request line and headers.
//
// Raised from 512/1024 when firmwareVersion joined the body. A maximal body
// -- 64-hex sha, 64-char disk id, 10-digit version, 256-byte error, 64-char
// firmware version, plus keys -- is ~560 bytes, and the old 512 would have
// overflowed. dc_report_status fails SILENTLY on overflow (it returns false
// with no log line), so that would have shown up as a heartbeat that stopped
// whenever an error string happened to be long, not as an error. Both
// buffers are `static` (see the STACK note in device_client.c), so the cost
// is .bss rather than stack. test_status_body_fits_at_maximum is what keeps
// the headroom honest when the next field is added.
// Raised for the four firmware-update fields dc_report_status may append
// (updateProtocol, firmwareUpdateState, firmwareUpdateError,
// firmwareInstructionAck): worst case adds ~
// ,"updateProtocol":1,"firmwareUpdateState":"downloading","firmwareUpdateError":"<200>","firmwareInstructionAck":4294967295
// -- about 300 bytes.
// Raised again for multi-disk's preload record (spec 2026-09-28 §4.3), which
// adds up to ,"preload":{"sha256":"<64 hex>","state":"loading"} -- 106 bytes --
// and pushed the maximal body past 1024 (test_status_body_fits_at_maximum
// failed at the old budget). Measured with a ready record: body 1053 bytes,
// whole request 1187.
// OLED layouts (spec 2026-10-04 §6) add
// ,"displayLayouts":true,"displayVersion":4294967295,"displayError":"<48 bytes escaped, up to 94>"
// -- 162 bytes at most. Measured with every field at its maximum
// (test_status_body_fits_at_maximum, the reason all quotes): body 1217 bytes,
// whole request 1351 with the test's 3-byte token (~1396 with a real 48-byte
// one). Both budgets still hold, so neither is raised -- but the body has 63
// bytes left, and the next field will need a raise.
// SEL1 telemetry (2026-10-08) adds 34; the body then has 29 left.
// DF1 (2026-10-08 Task 15) adds ,"df1Sha256":"<64 hex>" -- 79 -- which no
// longer fits, and Phase 3 owes 46 more: 1217 + 34 + 79 + 46 = 1376 at the
// worst case of every tail at once (159 over 1217), so the body goes to 1408
// (32 spare after Phase 3). The request is that plus the request line and
// headers -- ~134 bytes with the test's 3-byte token, ~180 with a real one --
// so ~1560 at most; 1920 keeps the same ~350 margin the old pair had.
// Phase 3 (2026-10-12) adds the `net` tail,
// ,"net":{"driver":999999,"amigaIp":"255.255.255.255","framesIn":999999999,"framesOut":999999999}: 95 bytes. The
// worst body then is 1376 + 95 = 1471, so the body goes to 1536 (65 spare) and the request to 2048.
// Server override (1.13.0) adds ,"server":{"custom":false,"tls":"noverify"} -- 43 bytes at most (the
// "true" form is 42): 1471 + 43 = 1514 <= 1536 (22 spare). The request: 1514 + request line, a 69-byte
// Host value (63-char host + ":65535"), a 127-char token and the other headers = 1514 + 310 = 1824 <= 2048.
// The boot I2C scan (1.17.0) adds ,"i2c":[<eight 3-digit addresses>] -- 40 bytes at most (I2C_SCAN_JSON_MAX):
// 1514 + 40 = 1554 (measured 1553), so the body goes to 1560 (6 spare), paid for by trimming preload_tail and display_tail to
// their measured maxima (device_client.c) -- .bss does not grow. The request: 1824 + 40 = 1864 <= 2048.
// The boot trail (1.18.2) adds ,"lastBoot":<object of at most BT_JSON_MAX (112)> and ,"nfcFail":"<reason of at
// most 23>" -- measured 1706 at maximum with a 16-character reason (nfc_ui_why's longest), so the body goes to 1712
// (6 spare). The request: measured 1840 <= 2048. A key that would not fit is left out, never the report. Both ride only until a report is heard (once per boot / failure).
// upKey (1.19.0) adds ,"upKey":"abcd" -- 15 bytes -- that does not fit beside every other tail at its maximum, so it
// rides like lastBoot: until heard, left out (still owed) when the body is full. The budget is not raised.
// Shared-IP mode (2026-11-15, pnet_shared.h) adds "shared":true, to the net tail -- 14 bytes: the body goes to 1728
// (+16 B of .bss), so every tail still fits at its maximum and upKey still waits. The request: ~1854 <= 2048.
// Rev C's original drive (2026-11-19) adds ,"origDrive":{"mode":"auto","version":4294967295,"present":false,"active":false}
// -- 81 bytes: the body goes to 1808 (+80 B of .bss; measured 1800 at maximum, upKey still waits). Request ~1935 <= 2048.
// writeFail (2026-12-20), ,"writeFail":{"n":65535,"track":159,"why":"wrong-track"} at most -- 56 bytes -- rides the
// same way: until heard, waiting when the body is full. The budget is not raised.
// test_status_body_fits_at_maximum prints the measured sizes.
#define DC_STATUS_BODY_BYTES  1808
#define DC_STATUS_REQ_BYTES   2048
// `err` is firmware-authored (a short static string or errno-derived text,
// never network input), but it still has to survive being embedded in a
// JSON string unescaped -- truncated well short of DC_STATUS_BODY_BYTES so
// there is always room left for the rest of the fields.
#define DC_STATUS_ERR_BYTES   256
// 64 characters plus the terminator: FIRMWARE_VERSION_MAX in
// src/lib/firmware-version.ts is the server's bound on the same string, and
// a board that could report a version the server rejects would be a gap with
// no reason to exist.
#define DC_STATUS_VER_BYTES   65

// Roughly how often dc_report_status should be called by the driving main
// loop (Task 7 only defines the constant and the report primitive; the
// periodic/on-transition call sites are wired up by whichever task owns the
// main loop).
#define DC_STATUS_PERIOD_MS 60000u

// Digests that returned 400/404/422 -- permanently unfetchable for this
// device. Small and fixed: the desired state rarely cycles through many bad
// digests, and an unbounded set on a device with no allocator is worse than
// forgetting the oldest.
#define DC_BLOCKED_MAX 4

// Firmware self-update (piece 2b): the wire fields this board can speak
// once it opts in. DC_UPDATE_PROTOCOL is the one version this firmware
// implements; dc_set_fw_report's update_protocol field is compared against
// it (well, is just the value sent) -- 0 means "say nothing, this build
// does not participate".
#define DC_UPDATE_PROTOCOL        1
// Sized like DC_POLL_BODY_BYTES's `update` object: version (up to
// FIRMWARE_VERSION_MAX), sequence, a 64-hex sha256, sizeBytes, an ed25519
// signature (base64, 88 chars), keyId and instructionVersion, plus keys and
// punctuation -- comfortably under 512.
#define DC_FW_UPDATE_JSON_BYTES   512

// What main.c (a later task) hands dc_report_status to describe, so this
// file never has to know what "downloading" or "applying" mean -- only how
// to put them on the wire. `state`/`error` are `const char *` rather than
// copied in, so the caller's own storage (a static string literal, or its
// own escaped buffer) is what dc_report_status reads at send time; NULL
// means an explicit JSON null for either, never an omitted key -- the same
// honesty rule every other optional field in this file follows.
typedef struct {
    int         update_protocol;   // 0 = omit the field (and send 0 at register)
    const char *state;             // NULL => JSON null
    const char *error;             // NULL => JSON null
    uint32_t    instruction_ack;
} dc_fw_report_t;

// Multi-disk spec 2026-09-28 §4.3: what the idle PSRAM slot holds, and what
// the server says comes next. `next_*` is the server's word, lifted out of the
// poll's `next` object; `slot`/`sha256` is what dc_preload_step actually put in
// the idle slot and verified. The two are separate on purpose: the poll that
// swaps to the preloaded disk also names the NEXT next, so the record must
// survive a change of `next_sha256` long enough for dc_handle_poll_body to use it.
//
// The record is trusted only while `slot == psram_inactive_slot()`, and it is
// dropped by every regular fetch (which overwrites that slot), by `next: null`,
// and by the swap that consumes it.
typedef struct {
    bool     known;              // a `next` came with a delivered poll
    char     next_sha256[65];    // what the server says comes next ("" = none)
    char     next_disk_id[37];
    uint32_t next_disk_no;
    int      slot;               // SLOT_NONE = nothing preloaded
    char     sha256[65];         // what `slot` holds, verified
    bool     loading;            // a preload fetch is in progress
    // Set by dc_preload_step when the record the status report carries
    // changed -- a preload verified, or a "ready" record dropped to make room
    // -- and cleared by the caller once it owes the server that report. A
    // failed preload that had no record to drop changes nothing reported.
    bool     changed;
    // The last dc_preload_step was cut short by the poll-interrupt (a tap
    // or a write waiting): no record, no backoff, state as on entry. Cleared
    // on entry.
    bool     interrupted;
} dc_preload_t;

// DF1 any disk (spec 2026-10-14 §5): the disk the user mounted into DF1 -- a "pick" -- and what SLOT_NET holds for
// it. `want_sha256` is the server's word, taken from every poll body's `df1` (dc_take_df1); `sha256` is what
// dc_df1_pick_step put in SLOT_NET and verified. Kept apart, like dc_preload_t's two halves: a re-pick of the disk
// SLOT_NET already holds needs no fetch. Meaningful only in DF1_MODE_NEXT ("On"); dc_set_df1 drops both on leaving
// it, because Network mode owns SLOT_NET for the driver disk.
typedef struct {
    char want_sha256[65];   // the server's pick ("" = none: DF1 follows the set)
    char sha256[65];        // what SLOT_NET holds for the pick, verified ("" = nothing)
    bool loading;           // a pick fetch is in progress
    // What DF1 serves for the pick changed (a new pick, verified, cleared or dropped): the status report's
    // df1Sha256 is stale until a report carries it. Cleared by the caller (main.c), as preload.changed is.
    bool changed;
    // The last dc_df1_pick_step was cut short by the poll-interrupt: no record, no backoff. Cleared on entry.
    bool interrupted;
} dc_df1_pick_t;

// How the most recent exchange ended, recorded by every attempt (and the
// reused-connection retry) so a failure can be NAMED rather than merely
// counted. Added 2026-10-09: OTA downloads on boards up for hours failed and
// retried for minutes, and every one of them reached fw_update.c as a bare -1.
typedef enum {
    DC_XFER_DONE = 0,     // the response was read to its framed end, or the peer closed
    DC_XFER_CONNECT,      // connect() failed: `rc` is the transport's code
    DC_XFER_WRITE,        // a write() of the request failed: `rc`
    DC_XFER_READ,         // a read() failed or timed out: `rc`
    DC_XFER_FRAMING,      // the bytes did not parse as HTTP
    DC_XFER_INTERRUPTED,  // the poll-interrupt said stop
} dc_xfer_stage_t;

typedef struct {
    uint8_t  stage;          // dc_xfer_stage_t
    int      rc;             // the transport's negative return at `stage`, else 0
    bool     reused;         // this attempt ran on a kept (keep-alive) connection
    bool     retried;        // a first attempt on a kept connection failed; this is the retry
    int      status;         // HTTP status, 0 if no status line was parsed
    long     body_got;       // body bytes framed so far
    long     content_length; // -1 if the response named none
    bool     body_complete;
    long     bytes_read;     // raw bytes read off the transport on this attempt
    uint32_t ms;             // how long the attempt took
} dc_xfer_t;

// Phase 3: Network mode's readings for the status report (see dc_set_net).
typedef struct {
    bool     on;            /* Network mode: the report carries "net" */
    bool     driver_seen;   /* the driver read cylinder 76 since Network mode began */
    uint32_t driver_s;      /* seconds since that read */
    uint32_t amiga_ip;      /* the Amiga's address as the sorter learned it, host order; 0 = not learned */
    bool     shared;        /* shared-IP mode, the default since 2026-11-16 (pnet_shared.h): amiga_ip is the board's
                             * own; "shared":true. false: a static Amiga address of its own, or no board address yet */
    uint32_t frames_in;     /* the Amiga's frames taken */
    uint32_t frames_out;    /* frames the Amiga acknowledged */
} dc_net_t;

typedef struct {
    transport_t *t;
    clock_ms_fn  now;
    const char  *host;         // DNS, SNI and the certificate name (the transport's job)
    const char  *token;
    // Server override (1.13.0): the TCP port and the Host: header every
    // request carries. dc_init defaults them to 443 and `host`; dc_set_server
    // changes both. `host_header` is borrowed, never copied.
    int          port;
    const char  *host_header;
    // dc_set_server_report: every status report carries "server". False
    // until it is called (a test client): the key is then omitted.
    bool         _server_report;
    bool         _server_custom;
    bool         _server_noverify;
    uint32_t     since;        // RAM ONLY. Never persisted. Always 0 at boot.
    dc_state_t   state;
    uint32_t     backoff_ms;
    uint32_t     mounted_version;
    char         mounted_sha256[65];
    char         mounted_disk_id[65];
    // The mounted disk's writeProtected flag, as last reported by the
    // server (dc_handle_poll_body fails this safe to true if the poll body
    // omits it or it isn't a JSON boolean). Meaningless while nothing is
    // mounted (mounted_sha256[0] == '\0') -- the driving main loop is
    // expected to treat "nothing mounted" as write-protected regardless of
    // this field's value, which is why dc_init's zero-init (false) here is
    // never itself read as an authoritative "writable".
    bool         mounted_write_protected;

    // --- observation, see dc_set_observer ---
    dc_observe_fn _obs;
    void         *_obs_ctx;

    // --- write-back, see dc_set_hold / dc_force_refetch ---
    dc_hold_fn _hold;
    void      *_hold_ctx;
    // True when THIS dc_step's poll asked for a disk change (swap, fetch,
    // eject) that the hold refused. The poll's `since` did not advance, so
    // the next poll is answered at once: the caller paces it (main.c) rather
    // than spin TLS requests until the hold lifts.
    bool       held;
    bool       _was_held;   // `held` of the previous step: log a hold once
    // True when THIS dc_step (or dc_preload_step) wanted to write the idle
    // PSRAM slot and core0 had not yet let go of it for DF1 (dc_df1_release):
    // nothing was written. A deferred dc_step's poll is redelivered at once
    // (`since` did not advance), so the caller paces it (main.c), as for `held`.
    bool       df1_deferred;
    // The DF1 setting (Phase 3). drive_ack: the highest secondDrive seq HANDLED
    // (seeded by main.c, echoed as &driveAck=, reported as driveVersion).
    // drive_want_*: the poll's latest instruction; drive_owed until taken.
    uint32_t   drive_ack;
    uint32_t   drive_want_seq;
    uint8_t    drive_want_mode;   // df1_mode_t
    bool       drive_owed;
    // Phase 3: the `net` tail (dc_set_net) and what the server last accepted of it (dc_net_owed).
    dc_net_t _net;
    bool     _net_sent_valid, _net_sent_on, _net_sent_seen, _net_sent_shared;
    uint32_t _net_sent_ip;
    // Rev C's original drive (orig_drive.h, 2026-11-19). orig_ack: the highest origDrive seq handled (seeded by
    // main.c from the store, echoed as &origAck=, reported as "version"). Only a board whose U8 answered at power-on
    // (dc_set_orig: _orig_capable) sends either. _orig_mode: the stored setting (what the next power-on does);
    // _orig_present/_orig_active: this power-on's facts.
    uint32_t   orig_ack;
    uint32_t   orig_want_seq;
    uint8_t    orig_want_mode;    // orig_mode_t
    bool       orig_owed;
    bool       _orig_capable, _orig_present, _orig_active;
#if DC_FLOPPY_POWER
    // Rev D's floppy power (floppy_power.h, dc_set_floppy_power): 0 none at power-on, 1 present; anything else (a
    // board without the sense, U8 silent) reports nothing. Zero from dc_init's memset is "not set": _floppy_sensed.
    bool       _floppy_sensed, _floppy_power;
#endif
    uint8_t    _orig_mode;
    bool       _orig_sent_valid;
    uint8_t    _orig_sent_mode;
    uint32_t   _orig_sent_ack;
    bool       _drive_sent_valid;  // a report carrying secondDrive was accepted
    uint8_t    _drive_sent_mode;
    uint32_t   _drive_sent_ack;
    bool       _refetch;

    // The in-flight disk's identity, so a progress observation can carry the
    // title without re-parsing the poll body it came from.
    char          _fetch_title[DC_TITLE_MAX + 1];
    char          _fetch_label[DC_LABEL_MAX + 1];
    uint32_t      _fetch_disk_no;
    uint32_t      _fetch_disk_count;
    int           _fetch_pct;     // last percent emitted, -1 = none yet

    // --- internal blocked-digest ring buffer; do not touch directly ---
    char _blocked[DC_BLOCKED_MAX][65];
    int  _blocked_count;
    int  _blocked_next;
    // Phase 3 (Task 4b review I-1): the driver disk's route keeps its own
    // block, apart from the ring above, so a failure there never refuses a
    // DF0 mount of the same digest. Expires after DC_NET_RETRY_MS (from
    // _net_blocked_at) and on any DF1 mode change (dc_set_df1).
    char     _net_blocked[65];
    uint32_t _net_blocked_at;

    // --- firmware self-update (piece 2b); see dc_take_fw_fields ---
    // Set by dc_step when instructionVersion moved past fw_instruction_version.
    bool     fw_instruction_new;
    // Fix round 1 (Task 11 review): true when this new instruction is the
    // FIRST cursor seen since dc_init (fw_instruction_version was still 0)
    // and no update object came with it. The server echoes its cursor on
    // every poll and sends `update` only while un-acked, so this is a cursor
    // sync to ack, NOT a cancel -- acting on it as one would wipe a boot-time
    // "failed" before it is reported. A later move with no update is a real
    // cancel. Meaningful only while fw_instruction_new is set.
    bool     fw_instruction_is_sync;
    uint32_t fw_instruction_version;
    bool     fw_offer_present;       // an "update" object came with it
    // Final review m2: an "update" key came with the moved cursor but could
    // not be lifted (too large, unterminated, not an object). Neither a cancel
    // nor a sync: main.c acks the cursor and refuses. Meaningful only while
    // fw_instruction_new is set.
    bool     fw_offer_malformed;
    char     fw_update_json[DC_FW_UPDATE_JSON_BYTES];
    // Set via dc_set_fw_report; the pointer is kept, not copied -- see its
    // own comment.
    const dc_fw_report_t *_fw_report;

    // --- NFC tap-to-mount (spec 2026-09-25 §4.2, §5.3) ---
    // The last write-request sequence the board has ACTED ON (armed, disarmed
    // or answered), echoed as &nfcAck= on every poll. A cursor rather than a
    // flag, like `since`: the server keeps the hold released while its
    // nfc_write_seq is ahead of this, so a request is re-delivered until the
    // board says it has it. dc_step never moves it -- the caller does, by
    // setting it to nfc_write_seq once it has acted, so a request that
    // arrived while the caller could not act is delivered again.
    uint32_t nfc_ack;
    // Set by dc_step when a poll carried nfcWrite with seq > nfc_ack; the
    // caller clears it. Left alone by a poll that carried nothing new.
    bool     nfc_write_new;
    uint32_t nfc_write_seq;
    // The disk to write, or "" = disarm: the server's null (cancelled,
    // expired or answered), and ALSO an id that is not the disk-id shape --
    // a malformed id is never armed, since a tag written with it could never
    // be read back as a disk.
    char     nfc_write_disk_id[37];
    char     nfc_write_title[DC_TITLE_MAX + 1];
    // Multi-disk: the armed write is the Next-disk card (nfcWrite.kind ==
    // "next"), not a disk. Only ever true with nfc_write_disk_id == "".
    bool     nfc_write_next;
    // True when the LAST dc_step ended because the poll-interrupt predicate
    // said so (see dc_set_poll_interrupt). Nothing else about the client
    // changed on that step -- not state, not backoff, not since.
    //
    // WHILE THIS IS SET, dc_step's return value IS NOT A RESULT and must not
    // be acted on: it is merely the state the client was already in. Entered
    // from DC_BACKOFF (a poll after a backoff sleep), it returns DC_BACKOFF
    // with backoff_ms intact -- and a caller that treated that as "sleep the
    // backoff" would hold the tap for up to DC_BACKOFF_CAP_MS (60 s), the
    // very delay the interrupt exists to remove. Check this FIRST: no backoff
    // sleep, no state handling -- send the pending tap, then poll again.
    bool     poll_interrupted;
    bool   (*_poll_intr)(void *ctx);
    void    *_poll_intr_ctx;
    // "present" / "absent" / "" (= omit the key); see dc_set_nfc_reader.
    char     _nfc_reader[8];
    // dc_set_i2c_scan: the boot I2C scan, appended as "i2c" once it is done.
    // A pointer (main.c owns the record) -- four bytes, not ten, in each client.
    const struct i2c_scan *_i2c;
    // dc_set_last_boot / dc_set_nfc_fail (1.18.2): sent until a status report is heard.
    const char *_last_boot;
    bool     _last_boot_owed;
    char     _nfc_fail[24];
    bool     _nfc_fail_owed;
    // dc_set_write_fail: main.c's word (write_back.h), and its value in the last report heard.
    const volatile uint32_t *_write_fail;
    uint32_t _write_fail_heard;
    // dc_set_join_log: main.c's record of the joins that failed since the server last heard (join_log.h).
    struct join_log *_join_log;
    // dc_set_up_key (fw 1.19.0): the board key, whose first 4 digits go out as "upKey" until a report is heard.
    const char *_up_key;
    bool     _up_key_owed;
    // dc_set_plays_hd: "playsHd":true in every status report.
    bool     _plays_hd;
    // dc_set_boot (Disk at startup, 2026-10-19): this boot's id (0 = not set: nothing sent) and whether the reboot
    // before it was the firmware's own, for an update.
    uint32_t _boot_id;
    bool     _boot_ota;

    // --- DF1 second drive (spec 2026-10-08) ---
    // SEL1 telemetry: sent as both values once main.c has said anything.
    bool     _sel1_known;
    bool     _sel1_wired;      // a SEL1 select was seen since boot
    bool     _df1_seen;        // bus_df1_seen(): a real DF1 stepped while ours was off
    // What the server last ACCEPTED (2xx): a change in the readings owes a report.
    bool     _sel1_sent_valid;
    bool     _sel1_sent_wired;
    bool     _df1_sent_seen;
    // DF1 serving (Task 15): what core1 lets DF1 hold -- see dc_df1_reconcile.
    uint8_t  _df1_mode;            // df1_mode_t, as core0 runs it (main.c keeps it current)
    bool     _df1_capable;         // dc_set_df1 was called: the build serves DF1
    bool     _df1_hd_ok;           // D2: DF1's buffer holds an HD track
    bool   (*_df1_quiesce)(void *ctx);
    void    *_df1_quiesce_ctx;

    // --- multi-disk Next disk (spec 2026-09-28 §4.3-4.4) ---
    dc_preload_t preload;
    bool (*_preload_ok)(void *ctx);   // dc_set_preload_gate
    void  *_preload_ok_ctx;

    // --- DF1 any disk (spec 2026-10-14 §5) ---
    // The pick cursor, echoed as &df1Ack= by every DF1-capable build: the `v` of the last `df1` TAKEN (plan ruling
    // 3 -- taken, not loaded: the server repeats `df1` on every body). RAM only, 0 at dc_init.
    uint32_t      df1_ack;
    dc_df1_pick_t df1_pick;

    // --- OLED layouts (spec 2026-10-04 §6) ---
    // The display cursor, echoed as &displayAck= on every poll: the highest
    // display version the board has HANDLED -- applied OR rejected. A rejected
    // layout advances it too, so the server stops waking the poll for it and
    // it can never loop. dc_step never moves it; dc_display_handled does.
    // main.c seeds it from display_store_load at boot (after dc_init).
    uint32_t display_ack;
    // The poll body's displayVersion, 0 until one arrives; left alone by a
    // body without the key. Owed = display_want > display_ack.
    uint32_t display_want;
    // The last handled version's reason for refusal, "" when it was applied.
    // Sent as displayError (null when empty).
    char     display_error[48];
    // displayLayouts:true in every status report; set by dc_init.
    bool     display_layouts;
    // Set by a poll body whose displayVersion is 0 and BELOW the ack: a reset
    // (re-paired board, new device row) with nothing published on the new
    // row, so no fetch will replace the old row's layout on the glass.
    // main.c consumes it with dc_display_take_reset_to_default and puts the
    // panel's default on under version 0. (A reset to a POSITIVE version
    // needs nothing extra: the fetch it owes replaces the layout.)
    bool     display_reset_to_default;

    // --- PaulaNET Phase 4 (spec 2026-10-16 §3): files sent to the Amiga ---
    // The poll's xfer.v (the server's send-queue cursor), 0 until a body carries it; send_seen once one has.
    uint32_t send_version;
    bool     send_seen;
    // The server's last-known Amiga address (xfer.ip, fw 1.16.0, host order; 0 = none): main.c seeds the PaulaNET
    // sorter with it when the sorter knows none (plan 2026-10-17 R17).
    uint32_t send_ip_hint;
    // One Amiga, two boards (romnet spec phase 5, rule 2): xfer.standby, the other board serves this Amiga (main.c:
    // as_set_standby). Echoed on every poll as &xferStandby=, which is what makes the server send it at all.
    bool     send_standby;
    // What the next poll reports (dc_set_send): &xferAck= (the queue version last fetched) and &rx= (the receiver
    // state). Absent from the poll until dc_set_send is first called, so a board that never sends polls as 1.13.
    bool     _send_on;
    uint32_t _send_ack;
    char     _send_rx;

    // --- NET: volumes (spec 2026-10-30 section 3, fw 1.22.0): the web app's requests to Transfer ---
    // The poll's req.v (the server's request cursor), 0 until a body carries it; req_seen once one has.
    uint32_t req_version;
    bool     req_seen;
    // What the next poll reports (dc_set_req): &reqAck=, and &rxv=&browse=&write= while Transfer is connected at protocol 2-6
    // (plan rulings F1, N3). Absent until dc_set_req is first called, so a board that cannot browse polls as 1.21.
    bool     _req_on;
    uint32_t _req_ack;
    uint8_t  _req_proto;
    bool     _req_browse;
    bool     _req_write;      // fw 1.23.0: Transfer 2.5's write switch (READY 4)

    // --- Wi-Fi networks from the web app (2026-11-15, wifi_ctl.h) ---
    // The poll's wifi.v (the server's instruction cursor), 0 until a body carries it; wifi_seen once one has.
    uint32_t wifi_version;
    bool     wifi_seen;
    // dc_set_wifi: &wifiAck= on every poll, and the status report's "wifi" tail, written by `_wifi_write` straight
    // into the body (no buffer of its own: .bss), only while owed (dc_wifi_owe) -- and left out, still owed, when
    // the body is too full for it (the lastBoot rule).
    bool     _wifi_on;
    uint32_t _wifi_ack;
    bool     _wifi_owed;
    int    (*_wifi_write)(void *ctx, char *buf, int cap);
    void    *_wifi_ctx;

    // --- Quick boot (spec docs/superpowers/specs/2026-12-01-quick-boot-design.md, "Protocol") ---
    // dc_set_qb turns it on: every poll then carries &qb= (what the slot holds now, 0 = empty) and &qbAck=. Its
    // presence is the capability -- the server offers quick boot only to a board that sends qb.
    bool     _qb_on;
    char     _qb_slot[65];        // "" = empty, sent as qb=0
    // dc_set_qb_boot: DF0 was loaded from the slot at this power-on -- &qbOn=1&qbT=<ready>.<first> on every poll of
    // the boot. ready: ms from reset to DF0 published from the slot; first: ms from reset to the Amiga's first DF0
    // access (0 = not seen yet), kept current by dc_set_qb_first.
    bool     _qb_boot;
    uint32_t _qb_ready_ms;
    uint32_t _qb_first_ms;
    // The cursor: the last quickBoot.version RECEIVED (0 after a boot: dc_init zeroes it), sent as &qbAck=. Moved the
    // moment a body has been read, whatever the board then does about it -- the board acts on the state in every
    // body, not on the cursor (spec), so the server's hold wakes only for news.
    uint32_t qb_ack;
    // The state the latest body carried. qb_known: some body this client read had quickBoot. qb_sha256 "" = null:
    // the slot must be empty. A body with a malformed sha256 moves qb_ack and leaves these as they were.
    bool     qb_known;
    uint32_t qb_version;
    char     qb_sha256[65];
    char     qb_disk_id[65];
    char     qb_title[DC_TITLE_MAX + 1];
    char     qb_label[DC_LABEL_MAX + 1];

    // How the most recent exchange (any request) ended -- see dc_xfer_t.
    dc_xfer_t last_xfer;
    // Exchanges the server answered (a status line was read: any status, a 5xx too -- the network works), any
    // request. Only ever counts up (wraps). main.c's Wi-Fi fallback reads it: no answer for minutes on an up link
    // means nothing gets through on this network (wifi_fallback.h, B).
    uint32_t answers;
    // Requests that ended with no answer at all (no status line), each counted once after its retry; an
    // interrupted poll is not one. Only ever counts up (wraps). The fallback needs two of them as well as the
    // time before it moves (one slow request alone must not), and the panel marks "no server" after one.
    uint32_t unanswered;
#if WF_ROM_HOST
    // The combined board (dc_set_rom): the ROM host's share of the poll and of every status report. NULL: none.
    const struct dc_rom_hooks *_rom;
#endif
} device_client_t;

void dc_init(device_client_t *c, transport_t *t, clock_ms_fn now,
             const char *host, const char *token);

// Server override (1.13.0). Call after dc_init, which defaults `port` to 443
// and `host_header` to `host`. Every request then connects to `port` on
// `host` and sends `Host: <host_header>` (main.c passes "host:port" when the
// port is not 443). `host_header` must outlive the client -- it is kept, not
// copied (main.c passes a static buffer).
void dc_set_server(device_client_t *c, int port, const char *host_header);

// The board just changed networks (main.c's Wi-Fi fallback, review M3): the kept connection belonged to the old
// one, and the backoff grown while nothing got through must not delay the first request on the new one.
void dc_network_changed(device_client_t *c);

// Server override (1.13.0). Call after dc_init: every status report from now
// on carries ,"server":{"custom":<bool>,"tls":"verify"|"noverify"} -- both
// values, so the default is said, not implied by an absent key. Before it is
// called (a test client) the key is omitted.
void dc_set_server_report(device_client_t *c, bool custom, bool noverify);

/** Watch what this client does. Call AFTER dc_init, which zeroes the struct.
 *  `fn` may be NULL to stop observing. Called on the caller's thread, from
 *  inside dc_step -- including from the image read loop, so it must be cheap
 *  and must not block: on this device that loop is the 2 MB transfer. */
void dc_set_observer(device_client_t *c, dc_observe_fn fn, void *ctx);
// One iteration: poll, and act on whatever comes back. Returns the new state
// -- EXCEPT when c->poll_interrupted is set afterwards: then the poll was cut
// short by the interrupt (dc_set_poll_interrupt), nothing was decided, and
// the return value is just the unchanged prior state (DC_BACKOFF included).
// The caller must check poll_interrupted BEFORE reading the return value, and
// on true do no backoff sleep and no state handling: send what it interrupted
// the poll for, then call dc_step again.
dc_state_t dc_step(device_client_t *c);

bool dc_digest_is_blocked(const device_client_t *c, const char *sha256);

// Task 7: a 400 invalid_or_used_code is not the same failure as a
// transient network or server fault -- spec D-4b-4 says it is terminal
// (the pairing code is single-use with a 10-minute TTL and will never
// become valid again), while every other non-success is worth retrying
// under backoff. DC_REG_BAD_CODE lets the caller (main.c) route the
// former back to provisioning.h's prov_on_pairing_code_rejected() instead
// of looping on dc_register() forever.
// Review round 2, Minor 2: DC_REG_OK == 0, so `if (!dc_register(...))`
// -- the old bool idiom, and the shape every call site used before this
// task -- now means SUCCESS, the exact opposite of what it meant when
// dc_register() returned bool. device_client.c's dc_enter_backoff() carries
// the same warning for DC_BACKOFF (nonzero) inside dc_register()'s own
// body; this is the same class of trap at the call site instead. Every one
// of the 7 call sites this task touched (main.c's production caller, plus
// the six in test/test_device_client.c) is an explicit `== DC_REG_OK` /
// `== DC_REG_BAD_CODE` comparison, never a bare truthiness check -- keep it
// that way in any new call site.
typedef enum {
    DC_REG_OK,          // 200 with a token; persisted via token_store_save().
    DC_REG_RETRY,       // transport failure, non-200 other than the case
                        // below, or a 200 body missing `token`. Worth
                        // retrying under c->backoff_ms.
    DC_REG_BAD_CODE,    // 400 {"error":"invalid_or_used_code"}. Terminal --
                        // see provisioning.h's prov_on_pairing_code_rejected.
} dc_register_result_t;

// One-shot registration: POST /api/device/register with
// {pairingCode, firmwareVersion, macAddress}. `c` need only have `t` and
// `host` set (dc_init with any token, even NULL, works, since this call
// never reads c->token) -- spec §7: the pairing code itself is the
// credential, so unlike every other request in this file, no bearer is
// sent regardless of what c->token holds. On a 200 with a `token` field,
// persists it via token_store_save() and returns DC_REG_OK; on a 400 body
// whose `error` field is exactly "invalid_or_used_code" returns
// DC_REG_BAD_CODE and stores nothing; on any other outcome (transport
// failure, non-200, or a 200 body missing `token`) returns DC_REG_RETRY
// and stores nothing. The caller (main.c) still owns turning a successful
// registration into a usable device_client_t: reload the token with
// token_store_load() and dc_init() again with it.
//
// Never logs `pairing_code` or the token the server returns -- the token
// is returned exactly once, by this call.
dc_register_result_t dc_register(device_client_t *c, const char *pairing_code,
                 const char *firmware_version, const char *mac);

// Sends one status heartbeat: POST /api/device/status with all six fields
// (spec §4.3 -- "send everything the firmware knows, every time it
// reports") -- mountedSha256, mountedDiskId, version, error, psramFree,
// rssi. `err` may be NULL (reported as JSON null); mountedSha256/
// mountedDiskId are reported as explicit null when nothing is mounted,
// never omitted -- an absent key means "leave the column alone" server
// side, while null means "I hold no disk" (spec §10, F-2). Best-effort as
// far as `backoff_ms`/`state` go -- a transport failure or unexpected
// status here does not touch either, except a 401 (token dead), which
// halts exactly as it does for the poll and image endpoints.
//
// Returns true iff a complete response with a 2xx status (204 included)
// actually arrived; false otherwise (a transport failure, a truncated
// response, a non-2xx status, or the 401 case above). Fix round 1 (write-
// back piece 2b task 8): the caller (main.c) MUST NOT treat the mounted
// disk's identity/version as reported to the server unless this returns
// true -- the server decides an upload's not_mounted/behind verdict from
// the mountedVersion it last successfully heard (HANDOFF 4g), and a caller
// that advanced its own bookkeeping on a failed send would let the two
// drift apart with no way to notice.
// `fw_version` may be NULL, which reports firmwareVersion as null rather
// than omitting the key. It travels as a parameter, the way dc_register
// already takes it, so that device_client.c never includes the generated
// version header -- host tests compile this file without the firmware build.
bool dc_report_status(device_client_t *c, int psram_free, int rssi, const char *err,
                      const char *fw_version);

// Registers `r` as the firmware-update report dc_report_status and
// dc_register append to their bodies (updateProtocol, firmwareUpdateState,
// firmwareUpdateError, firmwareInstructionAck) -- the pointer is kept, not
// copied, so the caller's own storage must outlive it. `r` may be NULL to
// stop reporting. update_protocol <= 0 means "say nothing, this build does
// not participate": dc_report_status omits all four fields entirely (not
// merely as null) and dc_register omits updateProtocol -- a board that has
// not opted in must never claim the capability.
void dc_set_fw_report(device_client_t *c, const dc_fw_report_t *r);

// Write-back (piece 2b): what an uploader needs from the poll/fetch state
// machine to hold a disk open while writes are still on the way to the
// server, and to push those writes out itself.

// Registers `fn` (with `ctx`) as the hold check: while something is mounted
// (mounted_sha256[0] != '\0') and `fn(ctx)` returns true, dc_handle_poll_body
// treats a `desired` that would eject or replace the mounted disk as a
// no-op -- nothing is ejected, fetched or published, `since` does not
// advance, and backoff is untouched, so the poll is retried again once the
// hold lifts. `fn` may be NULL to stop holding. With nothing mounted the
// hold is ignored -- there is nothing to protect.
void dc_set_hold(device_client_t *c, dc_hold_fn fn, void *ctx);

// Forces the next poll to take the fetch path even if it names the digest
// already mounted -- for when the server's copy of a disk must win over the
// board's own (e.g. after closing a write session server-side). Resets
// `since` to 0 so the poll is answered immediately rather than waiting for
// the next version bump; dc_complete_transition() clears the flag once the
// resulting transition completes.
void dc_force_refetch(device_client_t *c);

// Adopts `sha256` as the mounted digest without fetching or verifying
// anything -- for when a write session on this same disk has already been
// closed server-side and the server's new digest is known to match what is
// already sitting in PSRAM. Nothing else (version, disk id, PSRAM slot)
// changes; the next poll naming this digest is then a no-op, exactly as if
// it had arrived by a normal fetch.
void dc_adopt_image(device_client_t *c, const char *sha256);

// Largest body dc_post sends in one call: one upload chunk from the Amiga (spec 2026-10-18 §4: 16 KB), more than
// an HD track's sector data (11,264, HD writes spec §4.4). Only the head is built into a static buffer
// (DC_POST_HEAD_BYTES); the body goes out from the caller's memory -- a PSRAM ring, a track in PSRAM -- so the size
// costs no SRAM (plan 2026-10-19 ruling P3; until 1.19.0 the static was head + 11,264).
// NET: volumes (fw 1.22.0, plan ruling F2): an answer piece is a 32 KB JSON body, so 32768. Content-Length stays five
// digits, so DC_POST_HEAD_BYTES is unchanged; the body is the caller's (PSRAM), so this costs no SRAM.
#define DC_POST_BODY_MAX 32768

// Sends one POST with a binary body (`body`/`body_len`, up to
// DC_POST_BODY_MAX -- NUL bytes and all, unlike http_build_request's
// C-string body) and copies the response body, NUL-terminated, into `resp`
// (`resp_cap` bytes, truncated if it doesn't fit; `resp` may be NULL to
// discard it). Returns the HTTP status on a well-formed exchange, or -1 for
// a transport/framing failure, an incomplete body, `body_len` out of range,
// or a request head that does not fit. A 401 halts (state = DC_HALTED) the
// same as every other endpoint in this file, and still returns 401.
int dc_post(device_client_t *c, const char *path, const char *content_type,
            const uint8_t *body, int body_len, char *resp, int resp_cap);

// --- NFC tap-to-mount (spec 2026-09-25) ---------------------------------

// Registers `fn` (with `ctx`) as the poll's interrupt: while the poll is
// WAITING for the server's answer (the held long poll), the transport asks
// `fn`, and true ends dc_step at once -- the connection abandoned (the
// response is still owed on it), c->poll_interrupted set, and nothing else
// touched: no backoff (nothing failed), no reused-connection retry (the
// socket was not dead), `since` and state as they were. Installed on the
// transport ONLY for the poll request: dc_tap, dc_tap_write_report and every
// other request run to completion whatever `fn` says. NULL stops it.
// Must be cheap and must not block; it runs in the transport's wait loop.
void dc_set_poll_interrupt(device_client_t *c, bool (*fn)(void *ctx), void *ctx);

typedef enum {
    DC_TAP_MOUNTING,    // the server set the tag's disk as desired; `title` given
    DC_TAP_ALREADY,     // that disk is already the desired one
    DC_TAP_NOT_FOUND,   // not in this device's library (foreign and unknown alike)
    DC_TAP_TOO_LONG,    // the disk's tracks are too long for this board
    DC_TAP_IGNORED,     // within the server's 1 s per-device tap rate limit
    DC_TAP_FAILED,      // no usable answer: offline, non-2xx, or a body we
                        // could not read. The tap is NOT queued (spec §6).
    // Multi-disk (dc_tap_next only). Appended, so existing values keep theirs.
    DC_TAP_SINGLE,      // the mounted title has one disk: nothing to move to
    DC_TAP_NO_DISK,     // nothing is mounted, so there is no "next"
} dc_tap_outcome_t;

// POST /api/device/tap {"diskId":"<disk_id>"} and returns the server's
// verdict. `title_out` (`title_cap` bytes, may be NULL/0) receives the
// disk's title, clipped to fit -- "" when the answer carried none. A 401
// halts, as everywhere, and reads as DC_TAP_FAILED. Call between dc_steps,
// never from inside one (see the STACK note in device_client.c).
dc_tap_outcome_t dc_tap(device_client_t *c, const char *disk_id, char *title_out, int title_cap);

// POST /api/device/tap {"action":"next"} -- the Next-disk card (multi-disk
// spec §4.2). Same rules as dc_tap. On DC_TAP_MOUNTING, `disk_no`/`disk_count`
// (each may be NULL) receive the disk being moved to and the title's disk
// count, and `title_out` its title; all are 0/"" when the answer carries none.
dc_tap_outcome_t dc_tap_next(device_client_t *c, uint32_t *disk_no, uint32_t *disk_count,
                             char *title_out, int title_cap);

// Multi-disk preload gate: `fn(ctx)` true means the idle slot may be used for a
// preload right now -- no dirty or unsent tracks, no firmware staging (spec
// §4.3). NULL (dc_init's default) means never preload.
void dc_set_preload_gate(device_client_t *c, bool (*fn)(void *ctx), void *ctx);

// Fetches the server's `next` into the inactive slot WITHOUT publishing it, if
// the client is idle, the gate allows, the digest is not blocked, and it is
// neither mounted nor already preloaded, and no forced refetch is pending.
// Returns true if it did any work (a request went out and was answered or
// failed), whatever the result. A failure leaves no record and backs off;
// 400/404/422 or an invalid container block the digest, exactly as a fetch
// does; 401 halts. The poll-interrupt (dc_set_poll_interrupt) is installed for
// the transfer: when it fires, the fetch is abandoned, `preload.interrupted`
// is set, no record is left, NO backoff is entered, and this returns false.
// `preload.changed` says whether the record the status report carries moved.
// Call between dc_steps, never from inside one.
bool dc_preload_step(device_client_t *c);

// DF1 any disk (spec 2026-10-14 §5): fetches the pick (df1_pick.want_sha256) into SLOT_NET from
// /api/device/image/net/<sha>, WITHOUT publishing it, when: DF1 is On (DF1_MODE_NEXT), the client is idle, no
// forced refetch is pending, SLOT_NET has storage, SLOT_NET does not already hold the pick verified, the net route
// has not refused it within DC_NET_RETRY_MS, and the preload gate allows (plan ruling 8). DF1 is ejected first if it
// serves SLOT_NET (dc_df1_release); a deferred release sets df1_deferred. Returns true if a request went out
// (answered or failed). 400/404/422 or an invalid container hold the digest off the net route only (dc_net_block,
// plan ruling 9), never DF0's ring; 401 halts. Interruptible like dc_preload_step: `df1_pick.interrupted`, no
// record, no backoff, false. DF1 is reconciled on return. Call between dc_steps, never from inside one.
bool dc_df1_pick_step(device_client_t *c);

// POST /api/device/tap-write {"seq":N,"ok":true|false,"uid":"..","reason":".."}
// -- the read-back verdict of a tag write. `why` is sent only when !ok (and
// may be NULL then); `uid_hex` and `why` are clipped to the server's bounds
// (32 and 64 characters) rather than risking a 400 that would lose the
// report. Returns true iff the server answered 2xx: it heard the report,
// whether or not it stored it (a stale seq is acknowledged and ignored).
bool dc_tap_write_report(device_client_t *c, uint32_t seq, bool ok, const char *uid_hex,
                         const char *why);

// What dc_report_status says about the reader: "present" or "absent", or
// NULL to omit the key (older firmware's shape -- the server leaves its
// column alone). Anything else is also treated as NULL: the server accepts
// only those two words, and a third would be dropped there anyway.
void dc_set_nfc_reader(device_client_t *c, const char *state);

// What dc_report_status says about the boot I2C scan (i2c_scan.h): "i2c":[..]
// once the record is done -- the addresses that answered, [] for none -- and
// no key at all before then, or for NULL (older firmware's shape: the server
// keeps null). Kept as a pointer: the record must outlive the client (main.c
// holds it in a static, written once on core0 before core1 starts).
void dc_set_i2c_scan(device_client_t *c, const struct i2c_scan *scan);

// The boot trail (boot_trail.h, 1.18.2): the previous boot as a JSON object, sent as "lastBoot" in status reports
// until one is heard (any 2xx) -- once a boot. A pointer: the string must outlive the client (main.c's is
// boot_trail_hw.c's static). NULL or "" sends nothing.
void dc_set_last_boot(device_client_t *c, const char *json_object);
// Whether lastBoot is still owed (no status report carrying it has been heard).
bool dc_last_boot_owed(const device_client_t *c);
// The newest failed tag event's reason (nfc_ui_why: "locked:0x14@A2"), sent as "nfcFail" until a report is heard.
// A newer one replaces an unsent older one. Copied (at most 23 characters).
void dc_set_nfc_fail(device_client_t *c, const char *reason);
// Disk writes lost since boot (write_back.h write_fail_add; 0 = none), sent as "writeFail":{"n":2,"track":133,
// "why":"partial"} in status reports until one carrying the current value is heard. A pointer: core0 keeps writing it.
void dc_set_write_fail(device_client_t *c, const volatile uint32_t *word);
// The failed joins (join_log.h), sent as "joinFail" once the board is online and CLEARED when a report carrying them is
// heard. A pointer into core1's own record; the reports are core1's too. Left out, and still owed, if it does not fit.
struct join_log;
void dc_set_join_log(device_client_t *c, struct join_log *log);
// The board key (32 hex digits, key_store.c), whose first 4 digits are sent as "upKey" until a status report carrying
// them is heard, so the web app can show them beside Receive's "Trusted board AB12" (spec 2026-10-18 §6). A pointer:
// the string must outlive the client. NULL sends nothing.
void dc_set_up_key(device_client_t *c, const char *key_hex);
bool dc_up_key_owed(const device_client_t *c);

// Whether dc_report_status says "playsHd":true (HD spec §4.3, §5.5). main.c
// sets it once from WF_DRIVE_ID: the drive-ID responder is what lets the
// Amiga read an HD disk as HD. False (dc_init's zero) omits the key -- the
// shape older firmware sends, which the server reads as "cannot play HD".
void dc_set_plays_hd(device_client_t *c, bool on);

// SEL1 telemetry (spec §3/§6 step 0). Both values are always sent once set.
void dc_set_sel1(device_client_t *c, bool wired, bool df1_seen);
// True when the readings differ from the last status report the server accepted
// (or none was accepted yet): a status report is OWED. Cleared by a successful
// dc_report_status, so repeating dc_set_sel1 with the same values owes nothing.
bool dc_sel1_owed(const device_client_t *c);

// Phase 3 (plan 2026-10-12 ruling 13): Network mode's readings for the status report; NULL = not Network (no
// key). dc_net_owed: Network mode began or ended, the driver was first heard, the Amiga's address changed, or
// shared-IP mode began or ended since the last report the server accepted -- counters and ages ride the 60 s heartbeat.
void dc_set_net(device_client_t *c, const dc_net_t *n);
bool dc_net_owed(const device_client_t *c);
// Whole seconds from `seen` to `now` (ms clocks). core0 stamps seen as clock_ms() | 1, which can be 1 ms ahead of
// core1's now: a seen in the future is age 0, never a 32-bit wrap.
uint32_t dc_net_driver_age_s(uint32_t now, uint32_t seen);

// DF1 setting (Phase 3). dc_drive_take: true once per owed secondDrive change
// (the poll's seq and mode; an unknown mode is acked and never taken). dc_drive_handled: record the
// seq as handled (applied or refused) -- it is what the poll echoes.
bool dc_drive_take(device_client_t *c, uint32_t *seq, df1_mode_t *mode);
// Rev C's original drive (orig_drive.h). dc_set_orig: this power-on's facts and the stored setting (main.c, on
// every core1 entry; a board without U8 never calls it and sends nothing). dc_orig_take: true once per owed
// origDrive change. dc_orig_handled: the stored setting is now `mode` (core0 took it), acked as `seq`.
// dc_orig_report_owed: the server has not yet heard the current setting and ack.
void dc_set_orig(device_client_t *c, bool present, bool active, orig_mode_t mode);
#if DC_FLOPPY_POWER
// Rev D's floppy power at power-on (floppy_power.h): the status report then carries "floppy":{"power":true|false}.
// A board without the sense never calls it and sends nothing.
void dc_set_floppy_power(device_client_t *c, bool present);
#endif
bool dc_orig_take(device_client_t *c, uint32_t *seq, orig_mode_t *mode);
void dc_orig_handled(device_client_t *c, uint32_t seq, orig_mode_t mode);
bool dc_orig_report_owed(const device_client_t *c);
void dc_drive_handled(device_client_t *c, uint32_t seq);
// True when the mode/ack differ from the last status report the server
// accepted: a report is OWED, or the server never learns the board applied it.
bool dc_drive_report_owed(const device_client_t *c);

// --- DF1 second drive (spec 2026-10-08 §4) --------------------------------
//
// DF1 serves exactly one thing, by mode, read-only:
//   On (DF1_MODE_NEXT) with a pick: SLOT_NET once the pick is verified there, whatever DF0 holds -- including
//     nothing -- and nothing until then (spec 2026-10-14 §5, plan ruling 4);
//   On without a pick: the verified preload record (the idle slot holding the server's current `next`), while DF0
//     holds a disk and the disk fits DF1's track buffer;
//   Network: SLOT_NET with the driver disk; Off: nothing.
// core1 is the only writer of what DF1 holds (psram_publish_df1); nothing writes into a PSRAM slot while DF1 holds
// it or core0 has not acknowledged letting go of it.

// The DF1 mode core0 runs and whether DF1's buffer takes an HD track. Calling
// this at all marks the build DF1-capable: the status report then always
// carries "df1Sha256" (null or the digest DF1 holds).
void dc_set_df1(device_client_t *c, df1_mode_t mode, bool hd_ok);

// `fn(ctx)` waits (up to its own timeout) for core0 to acknowledge the current
// DF1 word, true when it has -- i.e. when no DF1 read of a slot can still be
// in flight. NULL: no wait, only psram_df1_quiescent() as it stands.
void dc_set_df1_quiesce(device_client_t *c, bool (*fn)(void *ctx), void *ctx);

// Makes what DF1 holds match the policy above: inserts the preload's slot, or
// ejects. A no-op when they already match. dc_step and dc_preload_step call it
// on every return; main.c calls it after dc_set_df1.
void dc_df1_reconcile(device_client_t *c);

// GET /api/device/firmware/<version>. Body bytes go to `sink`. Returns the HTTP status of a
// COMPLETE response, or -1 (transport, framing, incomplete). 401 halts, as everywhere.
// Anything but 200 logs, once per call, where it ended and how far it got
// (dc_xfer_describe of last_xfer) -- the caller adds what only it knows (heap).
int dc_fetch_firmware(device_client_t *c, const char *version,
                      void (*sink)(void *ctx, const uint8_t *b, int n), void *ctx);

// A transport return code as words: "read timeout", "closed during handshake
// or refused", ... -- "error" for any negative it does not know (the host
// fake's -1), "" for 0.
const char *dc_transport_rc_text(int rc);

// `x` as two short log lines (wf_log keeps 87 characters a line): `how` says
// where the exchange ended and why, `got` what had arrived by then. Both are
// always NUL-terminated, truncated to their caps.
void dc_xfer_describe(const dc_xfer_t *x, char *how, int how_cap, char *got, int got_cap);

// --- OLED layouts (spec 2026-10-04 §6) -----------------------------------

// GET /api/device/display into `buf` (at most `cap` bytes kept; a longer body
// is cut, and dc_display_parse then refuses it). Returns the bytes kept from
// a COMPLETE 200 response, or -1: transport, framing, incomplete, or any other
// status. 401 halts, as everywhere. Call between dc_steps, never inside one.
int dc_fetch_display(device_client_t *c, uint8_t *buf, int cap);

// The display version the last poll named is ahead of the one handled.
bool dc_display_owed(const device_client_t *c);

// True ONCE after a poll body reset the display cursor to version 0 (see
// display_reset_to_default): the caller must show the panel's default layout
// under version 0 and report it. Clears the flag.
bool dc_display_take_reset_to_default(device_client_t *c);

// Pure. The endpoint's body: [u32 big-endian version][u8 panel][u8 has_layout]
// [blob, only when has_layout]. True with the fields out, `blob` pointing
// into `buf` (NULL and 0 for the panel's default). Refused: shorter than 6,
// panel not a panel_t, has_layout not 0/1, a layout with no blob or one over
// LAYOUT_BLOB_MAX, and a default with bytes after it. The blob itself is
// NOT validated here -- that is layout_decode's job.
bool dc_display_parse(const uint8_t *buf, int n, uint32_t *version, uint8_t *panel,
                      const uint8_t **blob, int *blob_len);

// `version` was handled: the ack moves to it, and `error` (NULL = applied)
// becomes displayError, clipped to the field.
void dc_display_handled(device_client_t *c, uint32_t version, const char *error);

// What to do with a dc_fetch_display result -- every decision main.c's fetch
// acts on, pure, so main.c keeps only the side effects:
//   RETRY     n < 0 (nothing complete arrived), or a body OLDER than the
//             version the poll named (a lagging server read): neither applied
//             nor acked -- the caller backs off and fetches again.
//   MALFORMED a complete 200 dc_display_parse refuses: acked as the version
//             the POLL named (display_want), reason "malformed display body",
//             or it would be fetched forever.
//   REJECT    the blob fails layout_decode, or its panel is not the body's:
//             acked under the body's version, with the reason.
//   APPLY     publish it (layout is decoded when blob_len > 0; a 0 blob_len
//             is the panel's default), then ack it with no error.
typedef enum { DC_DISP_RETRY, DC_DISP_MALFORMED, DC_DISP_REJECT, DC_DISP_APPLY } dc_display_action_t;
typedef struct {
    uint32_t       version;      // what to ack (MALFORMED: display_want)
    uint8_t        panel;
    const uint8_t *blob;         // into the caller's buffer; NULL = default
    int            blob_len;
    layout_t       layout;       // APPLY with blob_len > 0
    char           why[48];      // REJECT / MALFORMED; "" otherwise
} dc_display_verdict_t;
dc_display_action_t dc_display_decide(const device_client_t *c, const uint8_t *buf, int n,
                                      dc_display_verdict_t *out);

// --- PaulaNET Phase 4: files sent to the Amiga (amiga_send.c drives these) ---
// GET /api/device/send/queue: the queue as protocol text. Body length, or -1.
int dc_fetch_send_queue(device_client_t *c, char *buf, int cap);
// GET /api/device/send/<id>?offset=&length=: exactly `len` bytes into buf. Bytes, -status for a non-200, or -1
// (transport failure, or a body of any other length -- refused, never overrun).
int dc_fetch_send_chunk(device_client_t *c, const char *id, uint32_t off, uint32_t len, uint8_t *buf);
// POST /api/device/send/<id>/done with a JSON body. HTTP status, or -1.
int dc_post_send_done(device_client_t *c, const char *id, const char *json);
// What the next poll reports: &xferAck=<acked>&rx=<rx>.
void dc_set_send(device_client_t *c, uint32_t acked_version, char rx);

// --- NET: volumes (fw 1.22.0; amiga_send.c drives these) ---
// GET /api/device/req: up to 8 request lines (Latin-1). Body length, or -1. Never retried over a stale connection:
// the server marks what it returns as sent (plan ruling F9).
int dc_fetch_req(device_client_t *c, char *buf, int cap);
// POST /api/device/req/<rid> with one answer piece's JSON (n bytes, 1..DC_POST_BODY_MAX). HTTP status, or -1.
int dc_post_req(device_client_t *c, const char *rid, const char *json, int n);
// What the next poll reports: &reqAck=<acked>, plus &rxv=<proto>&browse=<0|1>&write=<0|1> when proto is 2-5
// (fw 1.23.0, ruling N3: write is 1 only at protocol 4 or 5; 5 since fw 1.23.1).
void dc_set_req(device_client_t *c, uint32_t acked_version, int proto, bool browse, bool write);

// --- Uploads from the Amiga (spec 2026-10-18 §4; amiga_send.c drives these). HTTP status, or -1. resp gets the body.
// POST /api/device/upload with {size, date, protection, path, comment}: 200 {id, offset}, or 4xx {code}.
int dc_upload_open(device_client_t *c, const char *json, char *resp, int resp_cap);
// POST /api/device/upload/<id>?offset=<o> with 1..DC_POST_BODY_MAX raw bytes: 200 {received}, 409 {received}.
int dc_upload_chunk(device_client_t *c, const char *id, uint32_t offset, const uint8_t *b, int n, char *resp, int resp_cap);
// POST /api/device/upload/<id>/close with {crc32}: 200 {name}, or 409 {code}.
int dc_upload_close(device_client_t *c, const char *id, const char *json, char *resp, int resp_cap);
// Disk at startup (2026-10-19): names this boot on every poll (&boot=<8 hex>) and tap (?boot=<8 hex>), plus
// &ota=1 when the reboot before it was the firmware's own for an update (fw_boot_after_ota). The id is chosen once
// per boot and never changes within it -- a Wi-Fi reconnect re-sends the same one -- so the server can act on the
// FIRST request of a boot exactly once (src/lib/boot-disk-store.ts). 0 = not set: nothing is sent, as before.
// Set after dc_init (which zeroes it), on every entry of main.c's poll branch, with the same id.
void dc_set_boot(device_client_t *c, uint32_t id, bool ota);

// --- Wi-Fi networks from the web app (2026-11-15, wifi_ctl.h) ---
// Turns the feature on for this client: every poll then carries &wifiAck= (`ack` until a body carried wifi.v, then
// the latest wifi.v seen: the server wakes the poll only for a cursor the board has not seen) and every status report the
// "wifi" tail while it is owed. `write(ctx, buf, cap)` renders the tail (wifi_report_json) and returns its length,
// or -1 when it does not fit `cap`. Call after dc_init (which zeroes it); set the ack on every change of it.
void dc_set_wifi(device_client_t *c, uint32_t ack, int (*write)(void *ctx, char *buf, int cap), void *ctx);
// What changed since the server last heard it: the tail is owed until a report carrying it is accepted.
void dc_wifi_owe(device_client_t *c);
bool dc_wifi_owed(const device_client_t *c);
// GET /api/device/wifi: the instruction behind wifi.v (wifi_cmd_parse). Body length, or -1.
int dc_fetch_wifi(device_client_t *c, char *buf, int cap);

// A strict dotted quad ("192.168.1.57" -> 0xC0A80139). False for anything else, and for 0.0.0.0; *out untouched then.
bool dc_parse_ipv4(const char *s, uint32_t *out);

// --- Quick boot (spec 2026-12-01, "Protocol") ---
// On for this client, with what the slot holds now (64 lowercase hex, "" = empty). Call after dc_init (which zeroes
// it), and again whenever the slot changes (stored, erased, or found bad).
void dc_set_qb(device_client_t *c, const char *slot_sha256);
// DF0 came from the slot at this power-on, published `ready_ms` after reset: &qbOn=1&qbT= on every poll.
void dc_set_qb_boot(device_client_t *c, uint32_t ready_ms);
// ms from reset to the Amiga's first DF0 access, 0 while none has been seen (qbT's second number).
void dc_set_qb_first(device_client_t *c, uint32_t first_ms);
// GET /api/device/image/<sha256>, the container DF0 mounts, streamed to `sink` -- never into a PSRAM slot: the store
// stages it itself, and DF0's slots are not touched. `stop` (may be NULL) is installed as the transport's interrupt
// for this exchange: the store's sink sets what it reads when it has given up (the ring stayed full), so a read that
// is waiting ends at once. Returns the HTTP status of a whole response, -1 for an incomplete or failed exchange, or
// DC_QB_FETCH_STOPPED. 401 halts the client, as everywhere.
#define DC_QB_FETCH_STOPPED (-2)
int dc_fetch_qb(device_client_t *c, const char *sha256, void (*sink)(void *ctx, const uint8_t *b, int n), void *ctx,
                bool (*stop)(void *ctx), void *stop_ctx);

#if WF_ROM_HOST
// --- The combined board (WiFiFloppy + ROM host, WF_ROM_HOST; spec 2026-12-02-combined-board-design.md section 1) ---
// The floppy's poll and status report carry the ROM host's fields too: one poll, one status report, one device.
typedef struct dc_rom_hooks {
    // The poll's &romAck=<ack>&romBoot=<8 lowercase hex> (rom_host_poll_params): every poll, before the boot parameters;
    // neither when it says 0xFFFFFFFF (rom_report.h ROM_ACK_NONE: a ROM run under way).
    void (*poll_params)(void *ctx, uint32_t *rom_ack, uint32_t *rom_boot);
    // A 200 poll body, before anything of the floppy's reads it: the romJob lifted out and blanked (its args must never
    // be read as the floppy's keys), then Transfer-over-romnet's cursors (xfer.v, req.v: read, not blanked).
    void (*take_body)(void *ctx, char *body);
    // The `rom` object ("" for none) of the report being built, and that it went into one (rom_host_status_sent: counted
    // as sent even when the report then fails).
    const char *(*status_json)(void *ctx);
    void (*status_sent)(void *ctx);
    void *ctx;
    // The buffers (PSRAM, the caller's): the poll body (DC_POLL_BODY_COMBO_BYTES), the status body and its request.
    char *poll_body;
    int poll_body_cap;
    char *status_body;
    int status_body_cap;
    char *status_req;
    int status_req_cap;
    // The web app's romnet switch (wifi-rom mainboard net_setting.h, 2026-12-02): &romNetAck=<ack> after romBoot on every
    // poll (its presence is the capability: the server sends "romNet" only to such a poll). NULL: not sent.
    uint32_t (*net_ack)(void *ctx);
    // The board under the firmware, for the server's per-board firmware line (2026-12-02: "pim726" the rev B trial,
    // "revd"), sent as "board":"..." beside "kind":"combo". NULL: not sent (the server takes the trial's line).
    const char *(*board)(void *ctx);
    // The report that carried the last status_sent was accepted (2xx; rom_host_status_heard). NULL: not told.
    void (*status_heard)(void *ctx);
} dc_rom_hooks_t;
// After dc_init (which zeroes it); h must outlive the client. Every status report from then on that names its firmware
// also says "kind":"combo" (the server moves the row floppy <-> combo by it: spec section 6, Ruling 3).
void dc_set_rom(device_client_t *c, const dc_rom_hooks_t *h);
// True once any byte of the answer to the exchange in progress has been read (the ROM host's hold hook must not end a
// poll then: the server may have marked a romJob in it sent).
bool dc_answer_started(void);
#endif

#endif
