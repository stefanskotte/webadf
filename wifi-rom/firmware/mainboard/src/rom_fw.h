#pragma once
/*
 * The main board's own firmware update, the board side of the floppy's path (wifi-floppy/firmware/src fw_*.c,
 * compiled in place): the poll's `update` offer and `instructionVersion` cursor, what the board makes of each
 * instruction, and the status fields that report it. Pure (host-tested: test/test_fw.c); net_main.c does the I/O and
 * runs the updater (fw_update.c's fwu_step) with its ops.
 *
 * The wire is the floppy's (wifi-floppy/firmware/src/device_client.c dc_take_fw_fields and dc_report_status):
 *   poll 200 body: "instructionVersion": n always, "update": {version, sequence, sha256, sizeBytes, signature, keyId}
 *                  only while the server has one for this board (Task 5: the latest rom release, offered by itself).
 *   status:        ,"updateProtocol":1,"firmwareUpdateState":<"queued"|"downloading"|"applying"|"failed"|null>,
 *                  "firmwareUpdateError":<string|null>,"firmwareInstructionAck":<n>
 *                  -- all four only from a board that can update (updateProtocol 0 says nothing: never offered one).
 * An instruction is acked (firmwareInstructionAck) whatever it came to; the server stops sending it once the ack is in.
 */
#include <stdbool.h>
#include <stdint.h>
#include "fw_trial.h"
#include "fw_update.h"

#define ROM_FW_UPDATE_JSON_BYTES 512   // as the floppy's DC_FW_UPDATE_JSON_BYTES: the offer is ~400 bytes

// The release that failed on this board: its trial gave up (no status heard in 5 minutes, a version mismatch, ...) and
// the boot ROM went back to the old image. Kept in flash (net_main.c: its own sector, the fifth from the top) so an
// offer of the SAME release is refused instead of installed, failed and reverted again, round after round, whatever
// the server keeps sending; a higher sequence is a new release and is taken. The floppy's fw_state record is left as
// it is (shared format): this is the main board's own record beside it.
typedef struct {
    uint32_t sequence;   // 0: none
    char version[65];
} rom_fw_bad_t;
#define ROM_FW_BAD_RECORD_BYTES 80
// Layout (little-endian): "RFB1", sequence, version NUL-padded (68), CRC-32 over [4..75]. Decode: false (and *out
// zeroed) for anything else (an erased sector included).
void rom_fw_bad_encode(const rom_fw_bad_t *b, uint8_t out[ROM_FW_BAD_RECORD_BYTES]);
bool rom_fw_bad_decode(const uint8_t *p, rom_fw_bad_t *out);

typedef struct {
    int update_protocol;            // 1: this board can update itself (partitioned, a PSRAM stage); 0: says nothing
    bool trial;                     // a trial boot: "applying" is reported until it is bought (the server must not
                                    // count the version as installed yet)
    uint32_t cursor;                // the last instructionVersion seen (0 since boot or a re-pair)
    uint32_t ack;                   // the last instruction handled: firmwareInstructionAck
    // What the last poll carried (rom_fw_take); `fresh` until rom_fw_handle has dealt with it.
    bool fresh;                     // instructionVersion moved past the cursor
    bool is_sync;                   // ... the first cursor since boot, without an update: an echo to ack, not a cancel
    bool offer_present;             // an `update` object came with it
    bool malformed;                 // an `update` that is there but could not be lifted (never read as a cancel)
    char update_json[ROM_FW_UPDATE_JSON_BYTES];
    rom_fw_bad_t bad;               // the release that failed here (loaded at boot; rom_fw_note_boot)
} rom_fw_t;

void rom_fw_init(rom_fw_t *f, int update_protocol);

// A 200 poll body, BEFORE any flat key lookup reads it: lifts `update` out (blanked in body, so its version and
// sha256 keys can't be found by the lookups after) and reads `instructionVersion` against the cursor. An `update`
// without a moved cursor is stale: never acted on.
void rom_fw_take(rom_fw_t *f, char *body);

// Acts on what rom_fw_take found, if it is fresh: the offer is parsed (fw_offer_parse), checked against the signing
// key and the installed sequence (fw_check_offer_with_key: anti-rollback, the ed25519 signature), refused if it is
// the release that already failed here (f->bad: "refused: release <v> failed on this board"), and handed to the
// updater (fwu_on_instruction), or refused (fwu_refuse), or a cancel. True when an instruction was handled: the ack
// moved, a status report is owed (and the updater must wait for it: rom_fw_handle's ack must land before a flash
// write). note (cap bytes) gets one line for the log ("" when nothing happened).
bool rom_fw_handle(rom_fw_t *f, fwu_t *u, uint32_t installed_sequence, const char *key_id, const uint8_t pubkey[32],
                   char *note, int cap);

// At boot, with the update record as it was BEFORE fw_boot_reconcile and what that came to: a revert names the
// release that failed (pending_sequence/pending_version) as f->bad. True when f->bad changed (to be saved).
bool rom_fw_note_boot(rom_fw_t *f, const fw_state_t *before, fw_boot_t outcome);

// The board paired again (a new device row, its cursor starting at 0): an offer the old row sent no longer applies.
void rom_fw_repaired(rom_fw_t *f, fwu_t *u);

// The status tail (from ","; "" when update_protocol is 0). Returns its length, -1 if it doesn't fit.
int rom_fw_status_tail(char *out, int cap, const rom_fw_t *f, const fwu_t *u);
// The register body's tail: ,"updateProtocol":1 (as the floppy's dc_register), "" when 0. Its length, -1 if too long.
int rom_fw_register_tail(char *out, int cap, const rom_fw_t *f);
