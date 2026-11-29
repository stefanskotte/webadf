// The main board's own update (rom_fw.c) wired to the floppy's updater (fw_offer, fw_verify, fw_update, fw_stage,
// compiled in place): what a poll's `update` offer comes to, the ops the updater drives from it, and the status fields.
// Offers are signed here, by a test key (Monocypher), over the exact manifest the server signs (fw_manifest).
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "fw_stage.h"
#include "fw_update.h"
#include "fw_verify.h"
#include "json_scan.h"
#include "monocypher-ed25519.h"
#include "rom_fw.h"
#include "sha256.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)
#define KEY_ID "wr-test"

static uint8_t g_sk[64], g_pk[32];
static uint8_t g_img[3000];
static char g_img_sha[65];

static void b64(const uint8_t *in, int n, char *out) {
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    int o = 0;
    for (int i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)in[i] << 16 | (i + 1 < n ? (uint32_t)in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
        out[o++] = t[v >> 18 & 63];
        out[o++] = t[v >> 12 & 63];
        out[o++] = i + 1 < n ? t[v >> 6 & 63] : '=';
        out[o++] = i + 2 < n ? t[v & 63] : '=';
    }
    out[o] = 0;
}

// The `update` object the server would send for version/sequence over g_img (size bytes of it), signed by the test key.
static void offer_json(char *out, int cap, const char *version, uint32_t sequence, uint32_t size, const char *key_id) {
    fw_offer_t o;
    memset(&o, 0, sizeof o);
    snprintf(o.version, sizeof o.version, "%s", version);
    o.sequence = sequence;
    snprintf(o.sha256, sizeof o.sha256, "%s", g_img_sha);
    o.size_bytes = size;
    char manifest[256];
    int mn = fw_manifest(&o, manifest, sizeof manifest);
    assert(mn > 0);
    uint8_t sig[64];
    crypto_ed25519_sign(sig, g_sk, (const uint8_t *)manifest, (size_t)mn);
    char sig64[100];
    b64(sig, 64, sig64);
    snprintf(out, (size_t)cap,
             "{\"version\":\"%s\",\"sequence\":%lu,\"sha256\":\"%s\",\"sizeBytes\":%lu,\"signature\":\"%s\",\"keyId\":\"%s\"}",
             version, (unsigned long)sequence, g_img_sha, (unsigned long)size, sig64, key_id);
}

// A poll body as the server builds it (update before the top-level version: the flat lookup must still read 9).
static void poll_body(char *out, int cap, uint32_t iv, const char *update) {
    if (update)
        snprintf(out, (size_t)cap, "{\"update\":%s,\"desired\":null,\"instructionVersion\":%lu,\"version\":9}", update,
                 (unsigned long)iv);
    else
        snprintf(out, (size_t)cap, "{\"desired\":null,\"instructionVersion\":%lu,\"version\":9}", (unsigned long)iv);
}

// --- fake ops (net_main.c's: GET /api/device/firmware/<v>, fw_apply_image into the other slot, fw_state_save, reboot)
static struct {
    int fetches, fetch_status;
    char fetched[65];
    int applies;
    uint32_t applied_len;
    char applied_sha[65];
    bool corrupt;
    int saves;
    fw_state_t saved;
    int reboots;
    uint32_t reboot_off;
} F;

static int op_fetch(void *ctx, const char *version, fw_stage_t *stage) {
    F.fetches++;
    snprintf(F.fetched, sizeof F.fetched, "%s", version);
    if (F.fetch_status != 200) return F.fetch_status;
    uint8_t copy[sizeof g_img];
    memcpy(copy, g_img, sizeof copy);
    if (F.corrupt) copy[100] ^= 1;
    for (uint32_t o = 0; o < sizeof copy; o += 512)   // in pieces, as the HTTP body arrives
        fw_stage_sink(stage, copy + o, (int)(sizeof copy - o < 512 ? sizeof copy - o : 512));
    return 200;
}
static fw_apply_result_t op_apply(void *ctx, const uint8_t *img, uint32_t len, const char *sha, uint32_t *slot_off) {
    F.applies++;
    F.applied_len = len;
    snprintf(F.applied_sha, sizeof F.applied_sha, "%s", sha);
    assert(!memcmp(img, g_img, len));   // the staged bytes, whole
    *slot_off = 0x408000;               // partition B
    return FWA_OK;
}
static bool op_save(void *ctx, const fw_state_t *st) { F.saves++; F.saved = *st; return true; }
static void op_reboot(void *ctx, uint32_t off) { F.reboots++; F.reboot_off = off; }
static const fwu_ops_t OPS = {op_fetch, op_apply, op_save, op_reboot, NULL};

static uint8_t g_stage[4096];

static int test_take_lifts_the_update(void) {
    rom_fw_t f;
    rom_fw_init(&f, 1);
    char upd[400], body[800];
    offer_json(upd, sizeof upd, "0.3.0", 2, sizeof g_img, KEY_ID);
    poll_body(body, sizeof body, 4, upd);
    rom_fw_take(&f, body);
    CHECK(f.fresh && f.offer_present && !f.is_sync && !f.malformed && f.cursor == 4);
    // Out of the body: the flat lookups after it read the top-level version, never the offer's.
    uint32_t v = 0;
    CHECK(json_u32(body, "version", &v) && v == 9);
    CHECK(!json_has(body, "sha256"));
    CHECK(strstr(f.update_json, "\"0.3.0\"") != NULL);
    // The same cursor again, with the update: stale, not acted on.
    rom_fw_t g = f;
    g.fresh = false;
    poll_body(body, sizeof body, 4, upd);
    rom_fw_take(&g, body);
    CHECK(!g.fresh && !g.offer_present);
    return 0;
}

static int test_offer_runs_the_updater_through_the_ops(void) {
    rom_fw_t f;
    rom_fw_init(&f, 1);
    fwu_t u;
    fwu_init(&u, g_stage, sizeof g_stage);
    fw_state_t st;
    memset(&st, 0, sizeof st);
    st.installed_sequence = 1;
    memset(&F, 0, sizeof F);
    F.fetch_status = 200;
    char upd[400], body[800], note[160];
    offer_json(upd, sizeof upd, "0.3.0", 2, sizeof g_img, KEY_ID);
    poll_body(body, sizeof body, 5, upd);
    rom_fw_take(&f, body);
    CHECK(rom_fw_handle(&f, &u, st.installed_sequence, KEY_ID, g_pk, note, sizeof note));
    CHECK(strstr(note, "offered 0.3.0 (seq 2)") != NULL);
    CHECK(f.ack == 5 && u.phase == FWU_QUEUED);
    char tail[400];
    CHECK(rom_fw_status_tail(tail, sizeof tail, &f, &u) > 0);
    CHECK(!strcmp(tail, ",\"updateProtocol\":1,\"firmwareUpdateState\":\"queued\",\"firmwareUpdateError\":null,"
                        "\"firmwareInstructionAck\":5"));
    // Handled once: the next call has nothing.
    CHECK(!rom_fw_handle(&f, &u, st.installed_sequence, KEY_ID, g_pk, note, sizeof note) && !note[0]);
    // The steps, as net_main.c's poll loop takes them: each one that returns true is reported before the next.
    CHECK(fwu_step(&u, &OPS, &st, true, 1000) && u.phase == FWU_DOWNLOADING);
    rom_fw_status_tail(tail, sizeof tail, &f, &u);
    CHECK(strstr(tail, "\"downloading\"") != NULL);
    CHECK(fwu_step(&u, &OPS, &st, true, 1100) && u.phase == FWU_STAGED);
    CHECK(F.fetches == 1 && !strcmp(F.fetched, "0.3.0"));
    CHECK(!fwu_step(&u, &OPS, &st, false, 1200) && u.phase == FWU_STAGED);   // a report owed: not yet
    CHECK(fwu_step(&u, &OPS, &st, true, 1300) && u.phase == FWU_APPLYING);
    CHECK(fwu_step(&u, &OPS, &st, true, 1400) && u.phase == FWU_REBOOTING);
    CHECK(F.applies == 1 && F.applied_len == sizeof g_img && !strcmp(F.applied_sha, g_img_sha));
    CHECK(F.saves == 1 && F.saved.pending && F.saved.pending_sequence == 2 && !strcmp(F.saved.pending_version, "0.3.0"));
    CHECK(F.reboots == 1 && F.reboot_off == 0x408000);
    rom_fw_status_tail(tail, sizeof tail, &f, &u);
    CHECK(strstr(tail, "\"applying\"") != NULL);
    // Past the point of no return: a cancel now changes nothing.
    poll_body(body, sizeof body, 6, NULL);
    rom_fw_take(&f, body);
    CHECK(rom_fw_handle(&f, &u, st.installed_sequence, KEY_ID, g_pk, note, sizeof note));
    CHECK(u.phase == FWU_REBOOTING && f.ack == 6);
    return 0;
}

static int test_a_bad_download_fails_and_is_reported(void) {
    rom_fw_t f;
    rom_fw_init(&f, 1);
    fwu_t u;
    fwu_init(&u, g_stage, sizeof g_stage);
    fw_state_t st;
    memset(&st, 0, sizeof st);
    memset(&F, 0, sizeof F);
    F.fetch_status = 200;
    F.corrupt = true;
    char upd[400], body[800], note[160], tail[400];
    offer_json(upd, sizeof upd, "0.3.0", 2, sizeof g_img, KEY_ID);
    poll_body(body, sizeof body, 1, upd);
    rom_fw_take(&f, body);
    rom_fw_handle(&f, &u, 0, KEY_ID, g_pk, note, sizeof note);
    fwu_step(&u, &OPS, &st, true, 0);
    fwu_step(&u, &OPS, &st, true, 0);
    CHECK(u.phase == FWU_FAILED && F.applies == 0);
    rom_fw_status_tail(tail, sizeof tail, &f, &u);
    CHECK(strstr(tail, "\"firmwareUpdateState\":\"failed\",\"firmwareUpdateError\":\"download did not match the signed "
                       "hash\"") != NULL);
    // A server error is retried later, not failed.
    fwu_init(&u, g_stage, sizeof g_stage);
    memset(&F, 0, sizeof F);
    F.fetch_status = 503;
    poll_body(body, sizeof body, 2, upd);
    rom_fw_take(&f, body);
    rom_fw_handle(&f, &u, 0, KEY_ID, g_pk, note, sizeof note);
    fwu_step(&u, &OPS, &st, true, 10000);
    fwu_step(&u, &OPS, &st, true, 10000);
    CHECK(u.phase == FWU_QUEUED && F.fetches == 1);
    CHECK(!fwu_step(&u, &OPS, &st, true, 10001));   // backing off
    return 0;
}

static int test_refusals(void) {
    char upd[400], body[800], note[160], tail[400];
    fwu_t u;
    rom_fw_t f;
    // Rollback: the installed sequence is already there.
    rom_fw_init(&f, 1);
    fwu_init(&u, g_stage, sizeof g_stage);
    offer_json(upd, sizeof upd, "0.3.0", 2, sizeof g_img, KEY_ID);
    poll_body(body, sizeof body, 1, upd);
    rom_fw_take(&f, body);
    CHECK(rom_fw_handle(&f, &u, 2, KEY_ID, g_pk, note, sizeof note));
    CHECK(u.phase == FWU_FAILED && f.ack == 1);
    rom_fw_status_tail(tail, sizeof tail, &f, &u);
    CHECK(strstr(tail, "\"firmwareUpdateError\":\"refused: ") != NULL);
    // Another key's signature (the release key, here: the test key's signature can't pass for it).
    rom_fw_init(&f, 1);
    fwu_init(&u, g_stage, sizeof g_stage);
    offer_json(upd, sizeof upd, "0.3.0", 2, sizeof g_img, KEY_ID);
    poll_body(body, sizeof body, 1, upd);
    rom_fw_take(&f, body);
    uint8_t other[32];
    memcpy(other, g_pk, 32);
    other[0] ^= 0x40;
    rom_fw_handle(&f, &u, 0, KEY_ID, other, note, sizeof note);
    CHECK(u.phase == FWU_FAILED);
    // An unknown key id.
    rom_fw_init(&f, 1);
    fwu_init(&u, g_stage, sizeof g_stage);
    offer_json(upd, sizeof upd, "0.3.0", 2, sizeof g_img, "someone-else");
    poll_body(body, sizeof body, 1, upd);
    rom_fw_take(&f, body);
    rom_fw_handle(&f, &u, 0, KEY_ID, g_pk, note, sizeof note);
    CHECK(u.phase == FWU_FAILED);
    // A board that cannot update: refused, and it says nothing in its status at all.
    rom_fw_init(&f, 0);
    fwu_init(&u, g_stage, sizeof g_stage);
    offer_json(upd, sizeof upd, "0.3.0", 2, sizeof g_img, KEY_ID);
    poll_body(body, sizeof body, 1, upd);
    rom_fw_take(&f, body);
    rom_fw_handle(&f, &u, 0, KEY_ID, g_pk, note, sizeof note);
    CHECK(u.phase == FWU_FAILED && strstr(note, "cannot update"));
    CHECK(rom_fw_status_tail(tail, sizeof tail, &f, &u) == 0 && !tail[0]);
    CHECK(rom_fw_register_tail(tail, sizeof tail, &f) == 0 && !tail[0]);
    // Malformed: an update that isn't an object; refused, never a cancel or a sync.
    rom_fw_init(&f, 1);
    fwu_init(&u, g_stage, sizeof g_stage);
    snprintf(body, sizeof body, "{\"update\":\"0.3.0\",\"instructionVersion\":1,\"version\":9}");
    rom_fw_take(&f, body);
    CHECK(f.fresh && f.malformed && !f.is_sync);
    rom_fw_handle(&f, &u, 0, KEY_ID, g_pk, note, sizeof note);
    CHECK(u.phase == FWU_FAILED && f.ack == 1);
    // An offer whose fields don't parse (a short sha256).
    rom_fw_init(&f, 1);
    fwu_init(&u, g_stage, sizeof g_stage);
    snprintf(body, sizeof body, "{\"update\":{\"version\":\"0.3.0\",\"sequence\":2,\"sha256\":\"ab\",\"sizeBytes\":1,"
                                "\"signature\":\"x\",\"keyId\":\"k\"},\"instructionVersion\":1,\"version\":9}");
    rom_fw_take(&f, body);
    rom_fw_handle(&f, &u, 0, KEY_ID, g_pk, note, sizeof note);
    CHECK(u.phase == FWU_FAILED && strstr(note, "malformed"));
    return 0;
}

static int test_sync_cancel_and_repair(void) {
    char upd[400], body[800], note[160], tail[400];
    rom_fw_t f;
    rom_fw_init(&f, 1);
    fwu_t u;
    fwu_init(&u, g_stage, sizeof g_stage);
    // A boot-time failure (a revert) stands through the first cursor's echo: acked, not a cancel.
    fwu_fail(&u, "reverted: no heartbeat within 5 minutes");
    poll_body(body, sizeof body, 3, NULL);
    rom_fw_take(&f, body);
    CHECK(f.is_sync);
    CHECK(rom_fw_handle(&f, &u, 0, KEY_ID, g_pk, note, sizeof note) && strstr(note, "sync"));
    CHECK(u.phase == FWU_FAILED && f.ack == 3);
    rom_fw_status_tail(tail, sizeof tail, &f, &u);
    CHECK(strstr(tail, "\"reverted: no heartbeat within 5 minutes\"") && strstr(tail, "\"firmwareInstructionAck\":3"));
    // An offer, then a cursor without one: cancelled.
    offer_json(upd, sizeof upd, "0.3.0", 2, sizeof g_img, KEY_ID);
    poll_body(body, sizeof body, 4, upd);
    rom_fw_take(&f, body);
    rom_fw_handle(&f, &u, 0, KEY_ID, g_pk, note, sizeof note);
    CHECK(u.phase == FWU_QUEUED);
    poll_body(body, sizeof body, 5, NULL);
    rom_fw_take(&f, body);
    CHECK(!f.is_sync);   // not the first cursor: a cancel
    rom_fw_handle(&f, &u, 0, KEY_ID, g_pk, note, sizeof note);
    CHECK(u.phase == FWU_IDLE && strstr(note, "cancelled"));
    rom_fw_status_tail(tail, sizeof tail, &f, &u);
    CHECK(strstr(tail, "\"firmwareUpdateState\":null,\"firmwareUpdateError\":null,\"firmwareInstructionAck\":5"));
    // Re-paired: the new row's cursor starts at 1 again, and a queued offer from the old one is dropped.
    poll_body(body, sizeof body, 6, upd);
    rom_fw_take(&f, body);
    rom_fw_handle(&f, &u, 0, KEY_ID, g_pk, note, sizeof note);
    CHECK(u.phase == FWU_QUEUED);
    rom_fw_repaired(&f, &u);
    CHECK(u.phase == FWU_IDLE && f.ack == 0 && f.cursor == 0);
    poll_body(body, sizeof body, 1, NULL);
    rom_fw_take(&f, body);
    CHECK(f.fresh && f.is_sync);
    return 0;
}

static int test_trial_reports_applying(void) {
    rom_fw_t f;
    rom_fw_init(&f, 1);
    f.trial = true;
    fwu_t u;
    fwu_init(&u, g_stage, sizeof g_stage);
    char tail[400];
    rom_fw_status_tail(tail, sizeof tail, &f, &u);
    CHECK(strstr(tail, "\"firmwareUpdateState\":\"applying\",\"firmwareUpdateError\":null"));
    f.trial = false;
    rom_fw_status_tail(tail, sizeof tail, &f, &u);
    CHECK(strstr(tail, "\"firmwareUpdateState\":null"));
    CHECK(rom_fw_register_tail(tail, sizeof tail, &f) > 0 && !strcmp(tail, ",\"updateProtocol\":1"));
    // Too small a buffer: refused whole, never half a field.
    CHECK(rom_fw_status_tail(tail, 40, &f, &u) == -1 && !tail[0]);
    // An error is escaped.
    fwu_fail(&u, "a \"quoted\"\\ thing\n");
    rom_fw_status_tail(tail, sizeof tail, &f, &u);
    CHECK(strstr(tail, "\"a \\\"quoted\\\"\\\\ thing\\u000a\""));
    return 0;
}

// A release whose trial failed and was reverted: the same release offered again is refused (no download); a higher
// sequence is taken. The record survives a reboot (encode/decode), and a plain boot changes nothing.
static int test_a_failed_release_is_not_taken_again(void) {
    char upd[400], body[800], note[200], tail[400];
    // The boot after the revert: the record still names the pending release the trial ran.
    fw_state_t before;
    memset(&before, 0, sizeof before);
    before.installed_sequence = 1;
    before.pending = true;
    before.pending_sequence = 2;
    snprintf(before.pending_version, sizeof before.pending_version, "0.3.0");
    snprintf(before.failure, sizeof before.failure, "version mismatch");
    fw_state_t st = before;
    char why[FWU_ERROR_MAX + 1];
    fw_boot_t b = fw_boot_reconcile(&st, "0.2.0", why, (int)sizeof why);
    CHECK(b == FW_BOOT_REVERTED && !st.pending && st.installed_sequence == 1);
    rom_fw_t f;
    rom_fw_init(&f, 1);
    CHECK(rom_fw_note_boot(&f, &before, b));
    CHECK(f.bad.sequence == 2 && !strcmp(f.bad.version, "0.3.0"));
    CHECK(!rom_fw_note_boot(&f, &before, b));                          // already noted: nothing to save
    // ... saved and read back on the next boot.
    uint8_t rec[ROM_FW_BAD_RECORD_BYTES];
    rom_fw_bad_encode(&f.bad, rec);
    rom_fw_t g;
    rom_fw_init(&g, 1);
    CHECK(rom_fw_bad_decode(rec, &g.bad) && g.bad.sequence == 2 && !strcmp(g.bad.version, "0.3.0"));
    rec[10] ^= 1;
    rom_fw_bad_t junk;
    CHECK(!rom_fw_bad_decode(rec, &junk) && junk.sequence == 0);
    memset(rec, 0xFF, sizeof rec);                                      // an erased sector
    CHECK(!rom_fw_bad_decode(rec, &junk));
    // The same release offered again: refused, never downloaded.
    fwu_t u;
    fwu_init(&u, g_stage, sizeof g_stage);
    memset(&F, 0, sizeof F);
    F.fetch_status = 200;
    offer_json(upd, sizeof upd, "0.3.0", 2, sizeof g_img, KEY_ID);
    poll_body(body, sizeof body, 7, upd);
    rom_fw_take(&g, body);
    CHECK(rom_fw_handle(&g, &u, st.installed_sequence, KEY_ID, g_pk, note, sizeof note));
    CHECK(u.phase == FWU_FAILED && g.ack == 7);
    CHECK(!fwu_step(&u, &OPS, &st, true, 0) && F.fetches == 0);
    rom_fw_status_tail(tail, sizeof tail, &g, &u);
    CHECK(strstr(tail, "\"firmwareUpdateError\":\"refused: release 0.3.0 failed on this board\""));
    // A higher sequence: a new release, taken.
    offer_json(upd, sizeof upd, "0.3.1", 3, sizeof g_img, KEY_ID);
    poll_body(body, sizeof body, 8, upd);
    rom_fw_take(&g, body);
    rom_fw_handle(&g, &u, st.installed_sequence, KEY_ID, g_pk, note, sizeof note);
    CHECK(u.phase == FWU_QUEUED);
    fwu_step(&u, &OPS, &st, true, 0);
    fwu_step(&u, &OPS, &st, true, 0);
    CHECK(F.fetches == 1 && !strcmp(F.fetched, "0.3.1") && u.phase == FWU_STAGED);
    // A plain or confirmed boot notes nothing.
    rom_fw_t h;
    rom_fw_init(&h, 1);
    CHECK(!rom_fw_note_boot(&h, &before, FW_BOOT_CONFIRMED_LATE) && !rom_fw_note_boot(&h, &before, FW_BOOT_CLEAN));
    CHECK(h.bad.sequence == 0);
    return 0;
}

int main(void) {
    uint8_t seed[32];
    for (int i = 0; i < 32; i++) seed[i] = (uint8_t)(i * 7 + 1);
    crypto_ed25519_key_pair(g_sk, g_pk, seed);
    for (unsigned i = 0; i < sizeof g_img; i++) g_img[i] = (uint8_t)(i * 31 + 5);
    sha256_t s;
    uint8_t d[32];
    sha256_init(&s);
    sha256_update(&s, g_img, sizeof g_img);
    sha256_final(&s, d);
    sha256_hex(d, g_img_sha);
    int (*tests[])(void) = {test_take_lifts_the_update, test_offer_runs_the_updater_through_the_ops,
                            test_a_bad_download_fails_and_is_reported, test_refusals, test_sync_cancel_and_repair,
                            test_trial_reports_applying, test_a_failed_release_is_not_taken_again};
    for (unsigned i = 0; i < sizeof tests / sizeof tests[0]; i++)
        if (tests[i]()) return 1;
    printf("test_fw: %u tests passed\n", (unsigned)(sizeof tests / sizeof tests[0]));
    return 0;
}
