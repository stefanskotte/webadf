// The main board's update instructions and status fields: see rom_fw.h.
#include "rom_fw.h"

#include <stdio.h>
#include <string.h>
#include "fw_offer.h"
#include "fw_verify.h"
#include "crc32.h"
#include "json_scan.h"

void rom_fw_init(rom_fw_t *f, int update_protocol) {
    memset(f, 0, sizeof *f);
    f->update_protocol = update_protocol;
}

// The floppy's dc_take_fw_fields (device_client.c), on this board's state.
void rom_fw_take(rom_fw_t *f, char *body) {
    f->offer_present = json_object(body, "update", f->update_json, sizeof f->update_json, true);
    // An `update` that is there but could not be lifted (too big, unterminated, not an object) is malformed: never
    // read as "no update", which would make it a cancel (or, on the first cursor, a sync).
    bool malformed = !f->offer_present && json_has(body, "update") && !json_is_null(body, "update");
    uint32_t iv = 0;
    if (json_u32(body, "instructionVersion", &iv) && iv > f->cursor) {
        f->is_sync = f->cursor == 0 && !f->offer_present && !malformed;
        f->malformed = malformed;
        f->cursor = iv;
        f->fresh = true;
    } else if (f->offer_present) {
        f->offer_present = false;   // an update with no moved cursor is stale: never acted on
    }
}

bool rom_fw_handle(rom_fw_t *f, fwu_t *u, uint32_t installed_sequence, const char *key_id, const uint8_t pubkey[32],
                   char *note, int cap) {
    if (cap > 0) note[0] = 0;
    if (!f->fresh) return false;
    f->fresh = false;
    f->ack = f->cursor;
    if (f->is_sync) {
        // The server's echo of the cursor: acked, but NOT a cancel -- a boot-time "failed" (reverted, a trial that
        // gave up) must survive to be reported.
        snprintf(note, (size_t)cap, "fw: instruction cursor %lu (sync)", (unsigned long)f->cursor);
    } else if (f->malformed) {
        snprintf(note, (size_t)cap, "fw: malformed update instruction %lu", (unsigned long)f->cursor);
        fwu_refuse(u, "refused: malformed update instruction");
    } else if (f->offer_present && f->update_protocol == 0) {
        // Never stage into memory that isn't there or flash an unpartitioned board; the server should never offer.
        snprintf(note, (size_t)cap, "fw: offer refused -- this board cannot update");
        fwu_refuse(u, "refused: this board cannot update");
    } else if (f->offer_present) {
        fw_offer_t o;
        if (fw_offer_parse(f->update_json, &o)) {
            fw_verdict_t v = fw_check_offer_with_key(&o, installed_sequence, key_id, pubkey);
            if (v == FW_OK && f->bad.sequence && o.sequence == f->bad.sequence) {
                // The same release failed its trial here: never again (a higher sequence is a new one).
                char why[FWU_ERROR_MAX + 1];
                snprintf(why, sizeof why, "refused: release %s failed on this board", o.version);
                snprintf(note, (size_t)cap, "fw: offered %s (seq %lu): %s", o.version, (unsigned long)o.sequence, why);
                fwu_refuse(u, why);
            } else {
                snprintf(note, (size_t)cap, "fw: offered %s (seq %lu): %s", o.version, (unsigned long)o.sequence,
                         fw_verdict_text(v));
                fwu_on_instruction(u, &o, v);
            }
        } else {
            snprintf(note, (size_t)cap, "fw: malformed update instruction %lu", (unsigned long)f->cursor);
            fwu_refuse(u, "refused: malformed update instruction");
        }
    } else {
        snprintf(note, (size_t)cap, "fw: instruction %lu carries no update (cancelled)", (unsigned long)f->cursor);
        fwu_on_instruction(u, NULL, FW_OK);
    }
    f->offer_present = false;
    f->malformed = false;
    f->is_sync = false;
    return true;
}

void rom_fw_repaired(rom_fw_t *f, fwu_t *u) {
    fwu_on_instruction(u, NULL, FW_OK);   // a no-op past the point of no return (applying, rebooting)
    f->cursor = 0;
    f->ack = 0;
    f->fresh = false;
    f->offer_present = false;
    f->malformed = false;
    f->is_sync = false;
}

// A JSON string ("..." escaped) or null.
static int json_text(char *out, int cap, const char *s) {
    if (!s) return snprintf(out, (size_t)cap, "null");
    int o = 0;
    if (o < cap) out[o] = '"';
    o++;
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        char esc[8];
        int n;
        if (ch == '"' || ch == '\\') n = snprintf(esc, sizeof esc, "\\%c", ch);
        else if (ch < 0x20) n = snprintf(esc, sizeof esc, "\\u%04x", ch);
        else { esc[0] = (char)ch; n = 1; }
        for (int i = 0; i < n; i++, o++)
            if (o < cap) out[o] = esc[i];
    }
    if (o < cap) out[o] = '"';
    o++;
    if (o < cap) out[o] = 0;
    else if (cap > 0) out[cap - 1] = 0;
    return o;
}

int rom_fw_status_tail(char *out, int cap, const rom_fw_t *f, const fwu_t *u) {
    if (cap <= 0) return -1;
    out[0] = 0;
    if (f->update_protocol <= 0) return 0;
    // A trial runs the new version but has not kept it: "applying" until it is bought (the floppy's main.c).
    const char *state = f->trial ? "applying" : fwu_state_text(u);
    const char *error = f->trial ? NULL : fwu_error_text(u);
    char st[24], er[2 * FWU_ERROR_MAX + 8];
    if (json_text(st, sizeof st, state) >= (int)sizeof st) return -1;
    if (json_text(er, sizeof er, error) >= (int)sizeof er) return -1;
    int n = snprintf(out, (size_t)cap,
                     ",\"updateProtocol\":%d,\"firmwareUpdateState\":%s,\"firmwareUpdateError\":%s,"
                     "\"firmwareInstructionAck\":%lu",
                     f->update_protocol, st, er, (unsigned long)f->ack);
    if (n < 0 || n >= cap) { out[0] = 0; return -1; }
    return n;
}

int rom_fw_register_tail(char *out, int cap, const rom_fw_t *f) {
    if (cap <= 0) return -1;
    out[0] = 0;
    if (f->update_protocol <= 0) return 0;
    int n = snprintf(out, (size_t)cap, ",\"updateProtocol\":%d", f->update_protocol);
    if (n < 0 || n >= cap) { out[0] = 0; return -1; }
    return n;
}

// --- the release that failed here ---

#define BAD_MAGIC 0x31424652u   // "RFB1"
#define BAD_OFF_SEQ 4
#define BAD_OFF_VER 8
#define BAD_OFF_CRC 76
_Static_assert(BAD_OFF_VER + 68 == BAD_OFF_CRC && BAD_OFF_CRC + 4 == ROM_FW_BAD_RECORD_BYTES, "record layout");

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

void rom_fw_bad_encode(const rom_fw_bad_t *b, uint8_t out[ROM_FW_BAD_RECORD_BYTES]) {
    memset(out, 0, ROM_FW_BAD_RECORD_BYTES);
    put32(out, BAD_MAGIC);
    put32(out + BAD_OFF_SEQ, b->sequence);
    size_t n = strnlen(b->version, sizeof b->version - 1);
    memcpy(out + BAD_OFF_VER, b->version, n);
    put32(out + BAD_OFF_CRC, crc32_update(0, out + 4, BAD_OFF_CRC - 4));
}

bool rom_fw_bad_decode(const uint8_t *p, rom_fw_bad_t *out) {
    memset(out, 0, sizeof *out);
    if (get32(p) != BAD_MAGIC) return false;
    if (get32(p + BAD_OFF_CRC) != crc32_update(0, p + 4, BAD_OFF_CRC - 4)) return false;
    if (!memchr(p + BAD_OFF_VER, 0, 65)) return false;
    out->sequence = get32(p + BAD_OFF_SEQ);
    memcpy(out->version, p + BAD_OFF_VER, 65);
    return true;
}

bool rom_fw_note_boot(rom_fw_t *f, const fw_state_t *before, fw_boot_t outcome) {
    if (outcome != FW_BOOT_REVERTED || !before->pending || before->pending_sequence == 0) return false;
    if (f->bad.sequence == before->pending_sequence && !strcmp(f->bad.version, before->pending_version)) return false;
    f->bad.sequence = before->pending_sequence;
    snprintf(f->bad.version, sizeof f->bad.version, "%s", before->pending_version);
    return true;
}
