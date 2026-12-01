// Quick boot's store (spec docs/superpowers/specs/2026-12-01-quick-boot-design.md): the header codec, the container
// check against image_loader's own parse, the boot load, the act-on-state rules, retries, and a whole store job run
// through the two-core writer rules on the host flash backing -- including a power cut after every flash op.
#include "harness.h"
#include "../src/qb_store.h"
#include "../src/image_loader.h"
#include "../src/psram_image.h"
#include "../src/sha256.h"
#include <stdlib.h>
#include <string.h>

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

static uint8_t *img;          // a container under test
static uint32_t img_len;

// A full WFMF: every track `bits` long, payload bytes a pattern of the track and offset, padded to 4.
static void build_wfmf(uint32_t bits, uint32_t tracks) {
    uint32_t at = 16;
    put32(img, IMAGE_MAGIC); put32(img + 4, IMAGE_VERSION); put32(img + 8, tracks); put32(img + 12, 0);
    for (uint32_t t = 0; t < tracks; t++) {
        put32(img + at, bits); at += 4;
        const uint32_t bytes = (bits + 7) / 8, padded = (bytes + 3) & ~3u;
        for (uint32_t i = 0; i < bytes; i++) img[at + i] = (uint8_t)(t * 7 + i);
        memset(img + at + bytes, 0, padded - bytes);
        at += padded;
    }
    img_len = at;
}

static void build_wfad(uint32_t sectors) {
    put32(img, WFAD_MAGIC); put32(img + 4, WFAD_VERSION); put32(img + 8, WFAD_TRACKS); put32(img + 12, sectors);
    const uint32_t body = WFAD_TRACKS * sectors * 512u;
    for (uint32_t i = 0; i < body; i++) img[16 + i] = (uint8_t)(i * 13);
    img_len = 16 + body;
}

static void digest(const uint8_t *p, uint32_t n, uint8_t out[32]) {
    sha256_t s; sha256_init(&s); sha256_update(&s, p, n); sha256_final(&s, out);
}

static qb_header_t make_header(uint32_t len) {
    qb_header_t h;
    memset(&h, 0, sizeof h);
    h.length = len;
    h.version = 7;
    for (int i = 0; i < 32; i++) h.sha256[i] = (uint8_t)(0xA0 + i);
    digest(img, len, h.body_sha256);
    strcpy(h.disk_id, "0123456789abcdef0123456789abcdef0123");
    strcpy(h.title, "Amiga Test Kit");
    strcpy(h.label, "ATK");
    return h;
}

// The slot as the store job leaves it: the container in the body sectors, the header in sector 0.
static void store_directly(const qb_header_t *h) {
    qb_flash_test_reset();
    uint8_t *r = qb_flash_test_region();
    memcpy(r + QB_SECTOR_BYTES, img, h->length);
    uint8_t page[QB_HEADER_BYTES];
    CHECK(qb_header_encode(h, page), "encode");
    memcpy(r, page, sizeof page);
}

// ---------------------------------------------------------------------------------------------------------------
static void header_round_trips(void) {
    build_wfmf(128, 160);
    qb_header_t h = make_header(img_len), out;
    uint8_t page[QB_HEADER_BYTES];
    CHECK(qb_header_encode(&h, page), "a header encodes");
    CHECK(!qb_header_blank(page), "an encoded header is not blank");
    CHECK(qb_header_decode(page, &out), "and decodes");
    CHECK(memcmp(&h, &out, sizeof h) == 0, "to the same fields");
    // Every byte the CRC covers matters.
    for (unsigned i = 0; i < QB_HEADER_BYTES - 4; i++) {
        page[i] ^= 0x01;
        if (qb_header_decode(page, &out)) { CHECK(0, "a flipped byte must fail the CRC"); break; }
        page[i] ^= 0x01;
    }
    page[QB_HEADER_BYTES - 1] ^= 0x80;
    CHECK(!qb_header_decode(page, &out), "a flipped CRC byte fails");
    page[QB_HEADER_BYTES - 1] ^= 0x80;
    CHECK(qb_header_decode(page, &out), "restored");
}

static void header_refuses_what_it_cannot_hold(void) {
    build_wfmf(128, 160);
    qb_header_t h = make_header(img_len);
    uint8_t page[QB_HEADER_BYTES];
    h.length = 0;
    CHECK(!qb_header_encode(&h, page), "length 0 is not a slot");
    h.length = QB_CONTAINER_MAX + 1;
    CHECK(!qb_header_encode(&h, page), "longer than any DF0 container is not a slot");
    h.length = QB_CONTAINER_MAX;
    CHECK(qb_header_encode(&h, page), "the largest container is");
    // Strings are cut, never overrun: a title longer than the field keeps QB_TITLE_MAX characters.
    memset(h.title, 'T', sizeof h.title - 1);
    CHECK(qb_header_encode(&h, page), "a full title encodes");
    qb_header_t out;
    CHECK(qb_header_decode(page, &out) && strlen(out.title) == QB_TITLE_MAX, "and comes back whole");
    // An erased page and a wrong magic are not headers.
    memset(page, 0xFF, sizeof page);
    CHECK(qb_header_blank(page), "erased is blank");
    CHECK(!qb_header_decode(page, &out), "erased does not decode");
}

static void header_needs_terminated_strings(void) {
    build_wfmf(128, 160);
    qb_header_t h = make_header(img_len), out;
    uint8_t page[QB_HEADER_BYTES];
    qb_header_encode(&h, page);
    // The label field (offset 194, 25 bytes) filled with no NUL, CRC recomputed: still refused.
    memset(page + 194, 'L', 25);
    put32(page + QB_HEADER_BYTES - 4, qb_crc32(page, QB_HEADER_BYTES - 4));
    CHECK(!qb_header_decode(page, &out), "an unterminated string is refused even with a good CRC");
}

// ---------------------------------------------------------------------------------------------------------------
// qb_container_ok must agree with image_parse_buffer into a DF0 slot on everything a server can send.
static void agree(const char *what, bool expect) {
    const bool ok = qb_container_ok(img, img_len);
    const bool parsed = image_parse_buffer(0, img, img_len);
    if (ok != expect) { printf("  (%s: container_ok %d)\n", what, ok); CHECK(0, what); }
    if (parsed != expect) { printf("  (%s: image_parse %d)\n", what, parsed); CHECK(0, what); }
    checks_run++;
}

static void container_check_agrees_with_the_loader(void) {
    build_wfmf(101344, 160); agree("a DD WFMF (12,668-byte tracks)", true);
    CHECK_EQ_INT(img_len, 2027536);
    build_wfmf(TRACK_MAX_BYTES * 8u, 160); agree("the longest WFMF", true);
    CHECK_EQ_INT(img_len, QB_CONTAINER_MAX);
    build_wfmf(100001, 160); agree("a WFMF with padded tracks", true);
    build_wfad(WFAD_SECTORS); agree("an HD WFAD", true);
    build_wfad(WFAD_SECTORS_DD); agree("a DD WFAD is SLOT_NET's, never DF0's", false);
    build_wfmf(128, 159); agree("159 tracks", false);
    build_wfmf(TRACK_MAX_BYTES * 8u + 1u, 160); agree("a track one bit too long", false);
    build_wfmf(101344, 160); img_len -= 1; agree("one byte short", false);
    build_wfad(WFAD_SECTORS); img_len -= 1; agree("a WFAD one byte short", false);
    build_wfad(WFAD_SECTORS); img_len += 1; img[img_len - 1] = 0; agree("a WFAD one byte long", false);
    build_wfmf(101344, 160); img[0] ^= 1; agree("a bad magic", false);
    build_wfmf(101344, 160); put32(img + 4, 2); agree("WFMF version 2", false);
    // Stricter than the loader on purpose: a WFMF with a byte after its last track is not what the server serves.
    build_wfmf(101344, 160); img_len += 4; memset(img + img_len - 4, 0, 4);
    CHECK(!qb_container_ok(img, img_len), "trailing bytes after a WFMF are refused for the slot");
    CHECK(!qb_container_ok(img, 8), "shorter than a header");
}

// ---------------------------------------------------------------------------------------------------------------
static void slot_check_and_boot_load(void) {
    build_wfmf(101344, 160);
    qb_header_t h = make_header(img_len), got;
    qb_flash_test_reset();
    CHECK_EQ_INT(qb_slot_check(qb_region(), &got), QB_SLOT_EMPTY);
    CHECK_EQ_INT(qb_boot_load(qb_region(), 0, &got), QB_SLOT_EMPTY);

    store_directly(&h);
    CHECK_EQ_INT(qb_slot_check(qb_region(), &got), QB_SLOT_OK);
    CHECK(memcmp(got.sha256, h.sha256, 32) == 0 && strcmp(got.title, "Amiga Test Kit") == 0, "the header's fields");
    psram_image_reset_slot(0);
    CHECK_EQ_INT(qb_boot_load(qb_region(), 0, &got), QB_SLOT_OK);
    CHECK_EQ_INT(psram_image_missing_count(0), 0);
    CHECK_EQ_INT(psram_image_slot_kind(0), SLOT_KIND_MFM);
    uint8_t trk[TRACK_MAX_BYTES]; uint32_t bits = 0;
    CHECK(psram_image_read(0, 37, trk, &bits) && bits == 101344 && trk[5] == (uint8_t)(37 * 7 + 5),
          "track 37 is the container's");

    // One body byte changed: the parse still succeeds, the sha256 does not -- and the slot is left empty.
    qb_flash_test_region()[QB_SECTOR_BYTES + 5000] ^= 0x40;
    CHECK_EQ_INT(qb_slot_check(qb_region(), &got), QB_SLOT_BAD_BODY);
    CHECK_EQ_INT(qb_boot_load(qb_region(), 0, &got), QB_SLOT_BAD_BODY);
    CHECK_EQ_INT(psram_image_missing_count(0), NUM_TRACKS);
    qb_flash_test_region()[QB_SECTOR_BYTES + 5000] ^= 0x40;

    // A header byte changed: bad header, nothing loaded.
    qb_flash_test_region()[20] ^= 1;
    CHECK_EQ_INT(qb_slot_check(qb_region(), &got), QB_SLOT_BAD_HEADER);
    CHECK_EQ_INT(qb_boot_load(qb_region(), 0, &got), QB_SLOT_BAD_HEADER);
    qb_flash_test_region()[20] ^= 1;

    // A body that is not a container at all, with a header that vouches for it: refused by the parse.
    memset(qb_flash_test_region() + QB_SECTOR_BYTES, 0x55, 64);
    digest(qb_region() + QB_SECTOR_BYTES, h.length, h.body_sha256);
    uint8_t page[QB_HEADER_BYTES];
    qb_header_encode(&h, page);
    memcpy(qb_flash_test_region(), page, sizeof page);
    CHECK_EQ_INT(qb_boot_load(qb_region(), 0, &got), QB_SLOT_BAD_BODY);
    CHECK_EQ_INT(psram_image_missing_count(0), NUM_TRACKS);

    // HD: a WFAD loads as an ADF_HD slot (the drive then answers HD, main.c's df0_present).
    build_wfad(WFAD_SECTORS);
    h = make_header(img_len);
    store_directly(&h);
    CHECK_EQ_INT(qb_boot_load(qb_region(), 0, &got), QB_SLOT_OK);
    CHECK_EQ_INT(psram_image_slot_kind(0), SLOT_KIND_ADF_HD);
    psram_image_reset_slot(0);
}

// ---------------------------------------------------------------------------------------------------------------
#define A "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
#define B "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
static qb_decide_in_t in_of(const char *want, const char *slot) {
    qb_decide_in_t in = { true, want, slot, false, false, "", false, false, true };
    return in;
}

static void the_rules_act_on_state(void) {
    qb_decide_in_t in = in_of(A, "");
    in.known = false;
    CHECK_EQ_INT(qb_decide(&in), QB_ACT_NONE);                       // nothing heard: the slot stays
    in = in_of("", A);  in.known = false;
    CHECK_EQ_INT(qb_decide(&in), QB_ACT_NONE);                       // not even an erase

    in = in_of(A, "");  CHECK_EQ_INT(qb_decide(&in), QB_ACT_STORE);  // empty slot, a disk wanted
    in = in_of(A, B);   CHECK_EQ_INT(qb_decide(&in), QB_ACT_STORE);  // a different disk wanted
    in = in_of(A, A);   CHECK_EQ_INT(qb_decide(&in), QB_ACT_NONE);   // already holds it
    in = in_of("", A);  CHECK_EQ_INT(qb_decide(&in), QB_ACT_ERASE);  // null with a slot full
    in = in_of("", ""); CHECK_EQ_INT(qb_decide(&in), QB_ACT_NONE);   // null, already empty

    in = in_of(A, ""); in.blocked = true;   CHECK_EQ_INT(qb_decide(&in), QB_ACT_NONE);
    in = in_of(A, ""); in.waiting = true;   CHECK_EQ_INT(qb_decide(&in), QB_ACT_NONE);
    in = in_of(A, ""); in.can_stage = false; CHECK_EQ_INT(qb_decide(&in), QB_ACT_NONE);
    in = in_of("", A); in.waiting = true;   CHECK_EQ_INT(qb_decide(&in), QB_ACT_NONE);   // an erase backs off too
    in = in_of("", A); in.can_stage = false; CHECK_EQ_INT(qb_decide(&in), QB_ACT_ERASE); // an erase needs no stage

    // A job running: the same digest carries on, anything else ends it; an erase job always finishes.
    in = in_of(A, ""); in.job_active = true; in.job_sha = A; CHECK_EQ_INT(qb_decide(&in), QB_ACT_NONE);
    in = in_of(B, ""); in.job_active = true; in.job_sha = A; CHECK_EQ_INT(qb_decide(&in), QB_ACT_CANCEL);
    in = in_of("", ""); in.job_active = true; in.job_sha = A; CHECK_EQ_INT(qb_decide(&in), QB_ACT_CANCEL);
    in = in_of(A, B); in.job_active = true; in.job_erase = true; CHECK_EQ_INT(qb_decide(&in), QB_ACT_NONE);
}

static void retries_back_off_and_block(void) {
    qb_retry_t r;
    qb_retry_init(&r);
    CHECK(!qb_retry_waiting(&r, 0) && !qb_retry_blocked(&r, A), "fresh");
    qb_retry_fail(&r, A, false, false, 1000);
    CHECK(qb_retry_waiting(&r, 1000 + QB_RETRY_FLOOR_MS - 1), "waits the floor");
    CHECK(!qb_retry_waiting(&r, 1000 + QB_RETRY_FLOOR_MS), "then may try");
    qb_retry_fail(&r, A, false, false, 0);
    CHECK_EQ_INT(r.backoff_ms, 2 * QB_RETRY_FLOOR_MS);
    for (int i = 0; i < 20; i++) qb_retry_fail(&r, A, false, false, 0);
    CHECK_EQ_INT(r.backoff_ms, QB_RETRY_CAP_MS);
    CHECK(!qb_retry_blocked(&r, A), "network failures never block");

    qb_retry_init(&r);
    qb_retry_fail(&r, A, true, false, 0);
    qb_retry_fail(&r, A, true, false, 0);
    CHECK(!qb_retry_blocked(&r, A), "two sha failures: not yet");
    qb_retry_fail(&r, A, true, false, 0);
    CHECK(qb_retry_blocked(&r, A), "the third blocks the digest for this boot");
    CHECK(!qb_retry_blocked(&r, B), "only that digest");
    qb_retry_fail(&r, B, true, false, 0);
    CHECK(!qb_retry_blocked(&r, B) && r.sha_fails == 1, "another digest counts from 1");

    qb_retry_init(&r);
    qb_retry_fail(&r, A, false, true, 0);
    CHECK(qb_retry_blocked(&r, A), "a 404/422 blocks at once");
    qb_retry_ok(&r);
    CHECK(!qb_retry_blocked(&r, A) && !qb_retry_waiting(&r, 0), "a stored slot clears it");
}

// ---------------------------------------------------------------------------------------------------------------
// The job, both cores modelled: core1 feeds `img` into the ring as room allows (`chunk` bytes at a time, the fetch
// sink's job), core0 runs whatever qb_writer_next says when the drive is idle. After EVERY flash op the slot is
// checked as a power cut would leave it: the old disk (before the header erase), empty, or the new disk -- never
// anything that loads wrong.
static uint8_t *stage;
static uint32_t stage_bytes;
static qb_xfer_t X;
static int ops, early_writes;

static bool core0_pass(const qb_header_t *old) {
    uint32_t sector = 0, n = 0;
    const qb_op_t op = qb_writer_next(&X, stage_bytes, &sector, &n);
    bool ok = true;
    switch (op) {
    case QB_OP_NONE: return false;
    case QB_OP_ERASE_HEADER: {
        CHECK(X.fetch == QB_FETCH_DONE || X.got - X.written >= QB_SECTOR_BYTES,
              "the header is erased only when a body sector is about to be written");
        bool erased;
        ok = qb_erase_header_if_needed(&erased);
        if (ok) X.hdr_erased = true;
        break;
    }
    case QB_OP_WRITE_SECTOR:
        CHECK(X.hdr_erased, "no body sector before the header is erased");
        CHECK(sector * QB_SECTOR_BYTES == X.written, "sectors in order");
        if (X.fetch == QB_FETCH_RUNNING) early_writes++;
        ok = qb_flash_write_sector(sector, stage + (X.written % stage_bytes), n);
        if (ok) X.written += n;
        break;
    case QB_OP_PROGRAM_HEADER:
        CHECK(X.written >= X.len && X.hdr_ready, "the header only after the body and core1's check");
        ok = qb_flash_program_header(X.hdr_page);
        if (ok) X.hdr_written = true;
        break;
    }
    if (!ok) X.op_failed = true;
    ops++;
    qb_header_t now;
    const qb_slot_t s = qb_slot_check(qb_region(), &now);
    const bool as_old = s == QB_SLOT_OK && old && memcmp(now.sha256, old->sha256, 32) == 0 && !X.hdr_erased;
    const bool empty = s == QB_SLOT_EMPTY && !X.hdr_written;
    const bool as_new = s == QB_SLOT_OK && X.hdr_written;
    if (!(as_old || empty || as_new)) { printf("  (after op %d: slot %s)\n", ops, qb_slot_name(s)); CHECK(0, "a power cut here is safe"); }
    return true;
}

// Returns the slot state at the end. `idle_every`: core0 gets a pass only every Nth step (a busy Amiga).
static qb_slot_t run_job(uint32_t chunk, int idle_every, const qb_header_t *old, bool corrupt_readback) {
    ops = early_writes = 0;
    memset(&X, 0, sizeof X);
    qb_xfer_start(&X, false);
    uint32_t fed = 0;
    for (int step = 0; step < 10000000; step++) {
        // core1: the fetch
        if (X.fetch == QB_FETCH_RUNNING) {
            uint32_t room = qb_ring_room(&X, stage_bytes);
            uint32_t take = img_len - fed < chunk ? img_len - fed : chunk;
            if (take > room) take = room;
            // A chunk may wrap the ring's end: in two parts, as the sink does.
            for (uint32_t k = 0; k < take; ) {
                const uint32_t off = (fed + k) % stage_bytes;
                uint32_t part = take - k < stage_bytes - off ? take - k : stage_bytes - off;
                memcpy(stage + off, img + fed + k, part);
                k += part;
            }
            fed += take;
            X.got = fed;
            if (fed == img_len) { X.len = img_len; X.fetch = QB_FETCH_DONE; }
        }
        // core1: the check and the header, when due. F1: a wake (qb_core1_due) always names a step for core1, and
        // the step clears it -- a wake nothing clears would cut every long poll short for good.
        if (qb_core1_due(&X)) {
            const qb_due_t due = qb_core1_pending(&X);
            CHECK(due != QB_DUE_NONE, "a wake names a step");
            if (X.op_failed || X.hdr_written) {
                CHECK(due == QB_DUE_FAILED || due == QB_DUE_STORED, "the end of a job");
                X.cancel = true;   // qb_job_end
                CHECK(!qb_core1_due(&X), "ending the job clears the wake");
                break;
            }
            CHECK_EQ_INT(due, QB_DUE_READBACK);
            uint8_t d[32];
            if (corrupt_readback) qb_flash_test_region()[QB_SECTOR_BYTES + 77] ^= 1;
            digest(qb_region() + QB_SECTOR_BYTES, X.len, d);
            uint8_t want[32];
            digest(img, img_len, want);
            if (memcmp(d, want, 32) != 0 || !qb_container_ok(qb_region() + QB_SECTOR_BYTES, X.len)) {
                X.cancel = true;
                break;
            }
            qb_header_t h = make_header(img_len);
            memcpy(h.body_sha256, d, 32);
            qb_header_encode(&h, X.hdr_page);
            X.hdr_ready = true;
            CHECK(!qb_core1_due(&X), "the read-back step clears the wake (core0 owns the header now)");
        }
        // The old disk stays the slot's until a body sector is about to be written (F3): the whole fetch of a
        // container that fits the ring, and a fetch that fails, never erase it.
        if (old && X.fetch == QB_FETCH_RUNNING && img_len <= stage_bytes) {
            qb_header_t now;
            CHECK(qb_slot_check(qb_region(), &now) == QB_SLOT_OK && memcmp(now.sha256, old->sha256, 32) == 0,
                  "the old disk is still bootable while the new one arrives");
        }
        // core0
        if (step % idle_every == 0) core0_pass(old);
    }
    qb_header_t got;
    return qb_slot_check(qb_region(), &got);
}

static void a_job_stores_the_disk_with_a_safe_state_after_every_op(void) {
    stage_bytes = 2u * 1024u * 1024u;   // the firmware-update stage main.c lends
    stage = malloc(stage_bytes);

    // A DD disk replaces a stored one: fits the ring whole, so nothing is written until the fetch is done.
    build_wfmf(101344, 160);
    qb_header_t old = make_header(img_len);
    old.sha256[0] = 0x11;
    store_directly(&old);
    build_wfmf(100001, 160);
    CHECK_EQ_INT(run_job(4096, 1, &old, false), QB_SLOT_OK);
    CHECK_EQ_INT(early_writes, 0);
    CHECK(memcmp(qb_region() + QB_SECTOR_BYTES, img, img_len) == 0, "the body is the container, byte for byte");
    CHECK_EQ_INT(ops, 1 + (int)((img_len + QB_SECTOR_BYTES - 1) / QB_SECTOR_BYTES) + 1);

    // The longest WFMF is past the ring: its first sectors go while the rest arrives, and it still lands whole.
    build_wfmf(TRACK_MAX_BYTES * 8u, 160);
    CHECK_EQ_INT(run_job(4096, 1, NULL, false), QB_SLOT_OK);
    CHECK(early_writes > 0, "sectors written during the fetch");
    CHECK(memcmp(qb_region() + QB_SECTOR_BYTES, img, img_len) == 0, "the long container lands whole");

    // An odd chunk size (the TLS reads are not sector-aligned) and a core0 that is idle one step in 7.
    build_wfad(WFAD_SECTORS);
    CHECK_EQ_INT(run_job(1460, 7, NULL, false), QB_SLOT_OK);
    CHECK(memcmp(qb_region() + QB_SECTOR_BYTES, img, img_len) == 0, "the WFAD lands whole");
    psram_image_reset_slot(0);
    qb_header_t got;
    CHECK_EQ_INT(qb_boot_load(qb_region(), 0, &got), QB_SLOT_OK);

    // A read-back that does not match: no header is ever written, and the slot is empty.
    build_wfmf(101344, 160);
    CHECK_EQ_INT(run_job(4096, 1, NULL, true), QB_SLOT_EMPTY);

    // A flash op that fails stops the job; the slot is empty, not half-written.
    build_wfmf(101344, 160);
    store_directly(&old);
    ops = 0;
    memset(&X, 0, sizeof X);
    qb_xfer_start(&X, false);
    memcpy(stage, img, img_len);
    X.got = X.len = img_len;
    X.fetch = QB_FETCH_DONE;
    qb_flash_test_fail_next();
    core0_pass(&old);
    CHECK(X.op_failed && qb_core1_due(&X) && qb_core1_pending(&X) == QB_DUE_FAILED, "the failure is core1's to see");
    uint32_t s, n;
    CHECK_EQ_INT(qb_writer_next(&X, stage_bytes, &s, &n), QB_OP_NONE);
    free(stage);
}

static void an_erase_job_erases_the_header_only(void) {
    build_wfmf(101344, 160);
    qb_header_t h = make_header(img_len), got;
    store_directly(&h);
    memset(&X, 0, sizeof X);
    qb_xfer_start(&X, true);
    stage_bytes = 4096;
    uint32_t s, n;
    CHECK_EQ_INT(qb_writer_next(&X, stage_bytes, &s, &n), QB_OP_ERASE_HEADER);
    CHECK(!qb_core1_due(&X), "nothing for core1 yet");
    bool erased = false;
    CHECK(qb_erase_header_if_needed(&erased) && erased, "a full slot is erased");
    X.hdr_erased = true;
    CHECK_EQ_INT(qb_writer_next(&X, stage_bytes, &s, &n), QB_OP_NONE);
    CHECK(qb_core1_due(&X) && qb_core1_pending(&X) == QB_DUE_ERASED, "core1 ends it");
    CHECK_EQ_INT(qb_slot_check(qb_region(), &got), QB_SLOT_EMPTY);
    CHECK(memcmp(qb_region() + QB_SECTOR_BYTES, img, img_len) == 0, "the body stays (overwritten next time)");
    // A cancelled job asks core0 for nothing more.
    X.cancel = true;
    CHECK_EQ_INT(qb_writer_next(&X, stage_bytes, &s, &n), QB_OP_NONE);
    CHECK(!qb_core1_due(&X), "nor core1");
    // A second erase finds the header blank: no erase at all (flash wear), and the job ends the same way.
    const unsigned before = qb_flash_test_header_erases();
    memset(&X, 0, sizeof X);
    qb_xfer_start(&X, true);
    CHECK(qb_erase_header_if_needed(&erased) && !erased, "already blank: skipped");
    CHECK_EQ_INT(qb_flash_test_header_erases(), before);
}

// F3: a store whose fetch fails -- a lasting 5xx, a refused container -- never erases anything, retry after retry,
// and the old disk stays bootable; a store onto a blank slot erases nothing either.
static void a_failing_fetch_never_erases_the_old_disk(void) {
    stage_bytes = 2u * 1024u * 1024u;
    stage = malloc(stage_bytes);
    build_wfmf(101344, 160);
    qb_header_t old = make_header(img_len), got;
    old.sha256[0] = 0x22;
    store_directly(&old);
    for (int attempt = 0; attempt < 3; attempt++) {
        memset(&X, 0, sizeof X);
        qb_xfer_start(&X, false);
        // Half the container arrives, then the fetch fails (core1 sets FAILED and ends the job).
        memcpy(stage, img, img_len / 2);
        X.got = img_len / 2;
        for (int i = 0; i < 50; i++) core0_pass(&old);
        X.fetch = QB_FETCH_FAILED;
        X.cancel = true;
        for (int i = 0; i < 50; i++) core0_pass(&old);
    }
    CHECK_EQ_INT(qb_flash_test_header_erases(), 0);
    CHECK(qb_slot_check(qb_region(), &got) == QB_SLOT_OK && memcmp(got.sha256, old.sha256, 32) == 0,
          "the old disk survives three failed fetches");
    // Onto a blank slot (the first Set): the store erases nothing, and lands.
    qb_flash_test_reset();
    build_wfmf(100001, 160);
    CHECK_EQ_INT(run_job(4096, 1, NULL, false), QB_SLOT_OK);
    CHECK_EQ_INT(qb_flash_test_header_erases(), 0);
    free(stage);
}

// F3: the wait for an idle drive is capped at QB_IDLE_WAIT_MAX_MS without an op done -- but only when the updater
// wants the stage (an update queued): with no update waiting, a long trackloader session must not make the board
// throw the fetched container away and download it again every 10-15 minutes. Any op restarts the count; it counts
// only while core0 owes an op of a store whose body is not yet verified (never once hdr_ready: the header is finished
// when the drive goes idle, not thrown away), and never for an erase job (it does not hold the stage).
static void the_wait_for_an_idle_drive_is_capped(void) {
    qb_stall_t st;
    const uint32_t SB = 2u << 20;
    memset(&X, 0, sizeof X);
    qb_xfer_start(&X, false);
    qb_stall_reset(&st, 0);
    X.got = 100000;
    CHECK(!qb_stall_expired(&st, &X, SB, true, 0), "arriving: no wait");
    CHECK(!qb_stall_expired(&st, &X, SB, true, QB_IDLE_WAIT_MAX_MS * 3u), "the fetch has its own cap");
    X.len = 100000; X.fetch = QB_FETCH_DONE;           // core0 owes the header erase from here
    const uint32_t t0 = QB_IDLE_WAIT_MAX_MS * 3u;
    CHECK(!qb_stall_expired(&st, &X, SB, true, t0), "the wait starts");
    CHECK(!qb_stall_expired(&st, &X, SB, true, t0 + QB_IDLE_WAIT_MAX_MS - 1u), "not yet");
    X.hdr_erased = true;                               // an op was done: the count starts again
    CHECK(!qb_stall_expired(&st, &X, SB, true, t0 + QB_IDLE_WAIT_MAX_MS), "progress restarts it");
    const uint32_t t1 = t0 + 2u * QB_IDLE_WAIT_MAX_MS;
    CHECK(!qb_stall_expired(&st, &X, SB, false, t1), "ten minutes, but no update wants the stage: the job keeps it");
    CHECK(!qb_stall_expired(&st, &X, SB, false, t1 + 5u * QB_IDLE_WAIT_MAX_MS), "...however long the Amiga plays");
    CHECK(qb_stall_expired(&st, &X, SB, true, t1 + 5u * QB_IDLE_WAIT_MAX_MS), "an update queued: given up at once");
    // core1 owes the read-back: core0 owes nothing, so no wait counts.
    qb_stall_reset(&st, 0);
    X.written = X.len;
    CHECK(!qb_stall_expired(&st, &X, SB, true, 1), "core1's turn");
    CHECK(!qb_stall_expired(&st, &X, SB, true, 1 + 9u * QB_IDLE_WAIT_MAX_MS), "still core1's turn");
    // The body is written and verified (hdr_ready): only the header is left. Never capped, update or not.
    X.hdr_ready = true;
    CHECK(!qb_stall_expired(&st, &X, SB, true, 2), "the header is owed");
    CHECK(!qb_stall_expired(&st, &X, SB, true, 2 + 9u * QB_IDLE_WAIT_MAX_MS), "never thrown away for an update");
    // An erase job holds no stage: never capped.
    memset(&X, 0, sizeof X);
    qb_xfer_start(&X, true);
    qb_stall_reset(&st, 0);
    CHECK(!qb_stall_expired(&st, &X, SB, true, 10), "erase");
    CHECK(!qb_stall_expired(&st, &X, SB, true, 10 + 9u * QB_IDLE_WAIT_MAX_MS), "an erase is never capped");
}

// F4: core1 cancels while core0 is already programming the header (it read PROGRAM_HEADER before the cancel). The
// header lands after core1 let go; re-reading the slot when `active` clears sees it, and the next state erases it.
static void a_header_programmed_in_a_cancel_race_is_seen_and_erased(void) {
    stage_bytes = 2u * 1024u * 1024u;
    stage = malloc(stage_bytes);
    qb_flash_test_reset();
    build_wfmf(101344, 160);
    memset(&X, 0, sizeof X);
    qb_xfer_start(&X, false);
    memcpy(stage, img, img_len);
    X.got = X.len = img_len; X.fetch = QB_FETCH_DONE;
    uint32_t s, n;
    while (qb_writer_next(&X, stage_bytes, &s, &n) != QB_OP_PROGRAM_HEADER) {
        if (!core0_pass(NULL)) {   // core1's read-back
            qb_header_t h = make_header(img_len);
            qb_header_encode(&h, X.hdr_page);
            X.hdr_ready = true;
        }
    }
    // core0 has decided PROGRAM_HEADER; core1 now cancels (Remove arrived), believing the slot empty.
    X.cancel = true;
    char slot[65] = "";
    CHECK(qb_flash_program_header(X.hdr_page), "core0 finishes the op it began");
    X.hdr_written = true;
    X.active = false;                                   // core0 lets go
    CHECK_EQ_INT(qb_slot_now(qb_region(), slot), QB_SLOT_OK);
    char want[65];
    qb_header_t h = make_header(img_len);
    sha256_hex(h.sha256, want);
    CHECK(strcmp(slot, want) == 0, "the re-read names the disk the race left in the slot");
    qb_decide_in_t in = { true, "", slot, false, false, "", false, false, true };
    CHECK_EQ_INT(qb_decide(&in), QB_ACT_ERASE);         // the server wants none: erased on the next state
    qb_flash_test_region()[0] = 0x00;                   // a header that does not decode reads as nothing
    CHECK(qb_slot_now(qb_region(), slot) == QB_SLOT_BAD_HEADER && slot[0] == '\0', "bad: reported empty");
    free(stage);
}

// F5: an erase that fails backs off without touching the store digest's 3-strike count.
static void an_erase_failure_keeps_the_digests_count(void) {
    qb_retry_t r;
    qb_retry_init(&r);
    qb_retry_fail(&r, A, true, false, 0);
    qb_retry_fail(&r, A, true, false, 0);
    qb_retry_backoff(&r, 100);
    CHECK(strcmp(r.sha, A) == 0 && r.sha_fails == 2, "the count stays");
    CHECK(qb_retry_waiting(&r, 100), "and it backs off");
    qb_retry_fail(&r, A, true, false, 0);
    CHECK(qb_retry_blocked(&r, A), "the third strike still blocks");
}

// F2: rev C's power-on reads the header alone; the body is checked later (qb_slot_now on core1).
static void the_header_alone_is_read_without_the_body(void) {
    build_wfmf(101344, 160);
    qb_header_t h = make_header(img_len), got;
    store_directly(&h);
    qb_flash_test_region()[QB_SECTOR_BYTES + 5] ^= 0xFF;   // a bad body
    CHECK_EQ_INT(qb_slot_header(qb_region(), &got), QB_SLOT_OK);
    CHECK_EQ_INT(qb_slot_check(qb_region(), &got), QB_SLOT_BAD_BODY);
    char hex[65] = "x";
    CHECK(qb_slot_now(qb_region(), hex) == QB_SLOT_BAD_BODY && hex[0] == '\0', "a bad body is reported empty");
    qb_flash_test_reset();
    CHECK_EQ_INT(qb_slot_header(qb_region(), &got), QB_SLOT_EMPTY);
}

int main(void) {
    const size_t len = (size_t)(SLOT_COUNT * NUM_TRACKS) * TRACK_MAX_BYTES + (size_t)NUM_TRACKS * NET_TRACK_BYTES;
    psram_image_set_backing(malloc(len), len);
    psram_image_init();
    img = malloc(QB_CONTAINER_MAX + 64);
    RUN(header_round_trips);
    RUN(header_refuses_what_it_cannot_hold);
    RUN(header_needs_terminated_strings);
    RUN(container_check_agrees_with_the_loader);
    RUN(slot_check_and_boot_load);
    RUN(the_rules_act_on_state);
    RUN(retries_back_off_and_block);
    RUN(a_job_stores_the_disk_with_a_safe_state_after_every_op);
    RUN(an_erase_job_erases_the_header_only);
    RUN(a_failing_fetch_never_erases_the_old_disk);
    RUN(the_wait_for_an_idle_drive_is_capped);
    RUN(a_header_programmed_in_a_cancel_race_is_seen_and_erased);
    RUN(an_erase_failure_keeps_the_digests_count);
    RUN(the_header_alone_is_read_without_the_body);
    return REPORT();
}
