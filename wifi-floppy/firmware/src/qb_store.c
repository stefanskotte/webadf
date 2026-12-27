// Quick boot's store: see qb_store.h. Pure except the #ifndef WFMF_HOST_TEST block at the bottom.
#include "qb_store.h"
#include "image_loader.h"
#include "psram_image.h"
#include "sha256.h"
#include "device_client.h"   // DC_TITLE_MAX / DC_LABEL_MAX, for the checks below
#include <string.h>

_Static_assert(QB_TITLE_MAX == DC_TITLE_MAX, "the header keeps the title the poll sends (spec: DC_TITLE_MAX)");
_Static_assert(QB_LABEL_MAX == DC_LABEL_MAX, "the header keeps the label the poll sends (spec: DC_LABEL_MAX)");
_Static_assert(QB_CONTAINER_MAX == 16u + NUM_TRACKS * (4u + TRACK_MAX_BYTES), "the largest WFMF a DF0 slot takes");
_Static_assert(QB_CONTAINER_MAX <= QB_BODY_MAX, "the largest container fits the region after its header sector");
_Static_assert(16u + WFAD_BODY_BYTES <= QB_CONTAINER_MAX, "an HD WFAD fits too");
_Static_assert(QB_FLASH_OFFSET == 4128u * 1024u + 4096u * 1024u, "the region starts where partition B ends");
_Static_assert(QB_FLASH_OFFSET % QB_SECTOR_BYTES == 0 && QB_REGION_BYTES % QB_SECTOR_BYTES == 0, "sector-aligned");

// ---- the header ------------------------------------------------------------------------------------------------
// One 256-byte page, little-endian:
//   0 magic 'WFQB' . 4 layout (1) . 8 length . 12 version . 16 sha256[32] . 48 body_sha256[32]
//   80 disk_id[65] . 145 title[49] . 194 label[25] . 219..251 zero . 252 crc32 of bytes 0..251
#define H_MAGIC    0
#define H_LAYOUT   4
#define H_LENGTH   8
#define H_VERSION  12
#define H_SHA      16
#define H_BODYSHA  48
#define H_DISKID   80
#define H_TITLE    (H_DISKID + QB_DISK_ID_MAX + 1)
#define H_LABEL    (H_TITLE + QB_TITLE_MAX + 1)
#define H_END      (H_LABEL + QB_LABEL_MAX + 1)
#define H_CRC      (QB_HEADER_BYTES - 4)
_Static_assert(H_END <= H_CRC, "the header fields fit one page before the CRC");

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint32_t get32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

// The same CRC-32 (IEEE, reflected) the settings stores use (drive_store.c).
uint32_t qb_crc32(const uint8_t *p, size_t n) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++) crc = (crc >> 1) ^ (0xEDB88320u & -(crc & 1u));
    }
    return ~crc;
}

static void put_str(uint8_t *dst, size_t cap, const char *s) {
    memset(dst, 0, cap);
    size_t n = strnlen(s, cap - 1);
    memcpy(dst, s, n);
}

static bool get_str(const uint8_t *src, size_t cap, char *out) {
    const void *nul = memchr(src, 0, cap);
    if (!nul) return false;
    memcpy(out, src, cap);
    return true;
}

bool qb_header_encode(const qb_header_t *h, uint8_t page[QB_HEADER_BYTES]) {
    if (h->length == 0 || h->length > QB_CONTAINER_MAX) return false;
    memset(page, 0, QB_HEADER_BYTES);
    put32(page + H_MAGIC, QB_MAGIC);
    put32(page + H_LAYOUT, QB_LAYOUT);
    put32(page + H_LENGTH, h->length);
    put32(page + H_VERSION, h->version);
    memcpy(page + H_SHA, h->sha256, 32);
    memcpy(page + H_BODYSHA, h->body_sha256, 32);
    put_str(page + H_DISKID, QB_DISK_ID_MAX + 1, h->disk_id);
    put_str(page + H_TITLE, QB_TITLE_MAX + 1, h->title);
    put_str(page + H_LABEL, QB_LABEL_MAX + 1, h->label);
    put32(page + H_CRC, qb_crc32(page, H_CRC));
    return true;
}

bool qb_header_decode(const uint8_t page[QB_HEADER_BYTES], qb_header_t *h) {
    if (get32(page + H_MAGIC) != QB_MAGIC || get32(page + H_LAYOUT) != QB_LAYOUT) return false;
    if (qb_crc32(page, H_CRC) != get32(page + H_CRC)) return false;
    qb_header_t t;
    memset(&t, 0, sizeof t);
    t.length = get32(page + H_LENGTH);
    t.version = get32(page + H_VERSION);
    if (t.length == 0 || t.length > QB_CONTAINER_MAX) return false;
    memcpy(t.sha256, page + H_SHA, 32);
    memcpy(t.body_sha256, page + H_BODYSHA, 32);
    if (!get_str(page + H_DISKID, QB_DISK_ID_MAX + 1, t.disk_id) ||
        !get_str(page + H_TITLE, QB_TITLE_MAX + 1, t.title) ||
        !get_str(page + H_LABEL, QB_LABEL_MAX + 1, t.label)) return false;
    *h = t;
    return true;
}

bool qb_header_blank(const uint8_t page[QB_HEADER_BYTES]) {
    for (unsigned i = 0; i < QB_HEADER_BYTES; i++) if (page[i] != 0xFF) return false;
    return true;
}

// ---- the container ---------------------------------------------------------------------------------------------
bool qb_container_ok(const uint8_t *p, uint32_t len) {
    if (len < 16u || len > QB_CONTAINER_MAX) return false;
    const uint32_t magic = get32(p);
    if (magic == WFAD_MAGIC) {
        // DF0 takes an HD WFAD only (image_loader.c: a DD one goes to SLOT_NET alone), and every byte of it.
        return get32(p + 4) == WFAD_VERSION && get32(p + 8) == WFAD_TRACKS && get32(p + 12) == WFAD_SECTORS &&
               len == 16u + WFAD_BODY_BYTES;
    }
    if (magic != IMAGE_MAGIC || get32(p + 4) != IMAGE_VERSION) return false;
    // Every track: image_parse_end refuses a slot with one missing.
    if (get32(p + 8) != NUM_TRACKS) return false;
    uint32_t off = 16u;
    for (unsigned t = 0; t < NUM_TRACKS; t++) {
        if (len - off < 4u) return false;
        const uint32_t bits = get32(p + off);
        off += 4u;
        if (bits > TRACK_MAX_BYTES * 8u) return false;
        const uint32_t bytes = (bits + 7u) / 8u;
        const uint32_t padded = (bytes + 3u) & ~3u;
        if (len - off < padded) return false;
        off += padded;
    }
    // Exactly the container: image_loader ignores bytes after a WFMF's last track, but the server never sends any,
    // and a slot that carries them is not the bytes GET /image/<sha> serves.
    return off == len;
}

// ---- the slot --------------------------------------------------------------------------------------------------
const char *qb_slot_name(qb_slot_t s) {
    switch (s) {
    case QB_SLOT_EMPTY:      return "empty";
    case QB_SLOT_OK:         return "ok";
    case QB_SLOT_BAD_HEADER: return "bad header";
    case QB_SLOT_BAD_BODY:   return "bad body";
    }
    return "?";
}

qb_slot_t qb_slot_header(const uint8_t *region, qb_header_t *h) {
    if (qb_header_blank(region)) return QB_SLOT_EMPTY;
    return qb_header_decode(region, h) ? QB_SLOT_OK : QB_SLOT_BAD_HEADER;
}

qb_slot_t qb_slot_check(const uint8_t *region, qb_header_t *h) {
    const qb_slot_t hs = qb_slot_header(region, h);
    if (hs != QB_SLOT_OK) return hs;
    static sha256_t s;   // static: ~110 bytes, off core1's 2 KB stack
    uint8_t d[32];
    sha256_init(&s);
    sha256_update(&s, region + QB_SECTOR_BYTES, h->length);
    sha256_final(&s, d);
    return memcmp(d, h->body_sha256, 32) == 0 ? QB_SLOT_OK : QB_SLOT_BAD_BODY;
}

qb_slot_t qb_slot_now(const uint8_t *region, char hex[65]) {
    static qb_header_t h;   // static: ~250 bytes, off core1's stack
    const qb_slot_t st = qb_slot_check(region, &h);
    if (st == QB_SLOT_OK) sha256_hex(h.sha256, hex);
    else hex[0] = '\0';
    return st;
}

qb_slot_t qb_boot_load(const uint8_t *region, int slot, qb_header_t *h) {
    const qb_slot_t hs = qb_slot_header(region, h);
    if (hs != QB_SLOT_OK) return hs;
    // One pass, hash and parse together: the body is read from flash once (2.2 MB at most), not twice.
    static sha256_t s;
    uint8_t d[32];
    sha256_init(&s);
    image_parse_begin(slot);
    const uint8_t *body = region + QB_SECTOR_BYTES;
    for (uint32_t off = 0; off < h->length;) {
        const uint32_t n = h->length - off < 16384u ? h->length - off : 16384u;
        sha256_update(&s, body + off, n);
        image_parse_feed(body + off, (int)n);
        off += n;
    }
    sha256_final(&s, d);
    const bool parsed = image_parse_end();   // resets the slot itself when false
    if (!parsed) return QB_SLOT_BAD_BODY;
    if (memcmp(d, h->body_sha256, 32) != 0) {
        psram_image_reset_slot(slot);        // parsed, but not the bytes the header vouches for: never published
        return QB_SLOT_BAD_BODY;
    }
    return QB_SLOT_OK;
}

// ---- the rules -------------------------------------------------------------------------------------------------
qb_act_t qb_decide(const qb_decide_in_t *in) {
    if (!in->known) return QB_ACT_NONE;   // nothing said yet: the slot stays as it is (a server that is down)
    const bool want_empty = in->want_sha[0] == '\0';
    if (in->job_active) {
        if (in->job_erase) return QB_ACT_NONE;   // one op; it finishes, and the next body is judged afresh
        if (!want_empty && strcmp(in->job_sha, in->want_sha) == 0) return QB_ACT_NONE;
        return QB_ACT_CANCEL;                    // the server wants something else now (or nothing)
    }
    if (in->waiting) return QB_ACT_NONE;
    if (want_empty) return in->slot_sha[0] ? QB_ACT_ERASE : QB_ACT_NONE;
    if (strcmp(in->slot_sha, in->want_sha) == 0) return QB_ACT_NONE;
    if (in->blocked || !in->can_stage) return QB_ACT_NONE;
    return QB_ACT_STORE;
}

void qb_retry_init(qb_retry_t *r) { memset(r, 0, sizeof *r); }

void qb_retry_fail(qb_retry_t *r, const char *sha, bool sha_failure, bool permanent, uint32_t now) {
    if (strcmp(r->sha, sha) != 0) {
        // A different digest: its own count. The backoff carries on -- it paces the board, not the disk.
        memset(r->sha, 0, sizeof r->sha);
        strncpy(r->sha, sha, sizeof r->sha - 1);
        r->sha_fails = 0;
        r->blocked = false;
    }
    if (sha_failure && ++r->sha_fails >= QB_SHA_FAILS_MAX) r->blocked = true;
    if (permanent) r->blocked = true;
    qb_retry_backoff(r, now);
}

void qb_retry_backoff(qb_retry_t *r, uint32_t now) {
    r->backoff_ms = r->backoff_ms == 0 ? QB_RETRY_FLOOR_MS
                  : (r->backoff_ms > QB_RETRY_CAP_MS / 2u ? QB_RETRY_CAP_MS : r->backoff_ms * 2u);
    r->retry_at = now + r->backoff_ms;
    r->waiting = true;
}

void qb_retry_ok(qb_retry_t *r) { qb_retry_init(r); }

bool qb_retry_blocked(const qb_retry_t *r, const char *sha) {
    return r->blocked && sha[0] && strcmp(r->sha, sha) == 0;
}

bool qb_retry_waiting(qb_retry_t *r, uint32_t now) {
    if (r->waiting && (int32_t)(now - r->retry_at) >= 0) r->waiting = false;
    return r->waiting;
}

// ---- the job ---------------------------------------------------------------------------------------------------
void qb_xfer_start(qb_xfer_t *x, bool erase_only) {
    x->cancel = false;
    x->erase_only = erase_only;
    x->fetch = QB_FETCH_RUNNING;
    x->got = 0;
    x->len = 0;
    x->hdr_ready = false;
    x->hdr_erased = false;
    x->written = 0;
    x->hdr_written = false;
    x->op_failed = false;
    // `active` last, behind a full barrier (a DMB on the RP2350): core0 never sees a job with the last one's fields.
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    x->active = true;
}

qb_op_t qb_writer_next(const qb_xfer_t *x, uint32_t stage_bytes, uint32_t *sector, uint32_t *n) {
    if (!x->active || x->cancel || x->op_failed) return QB_OP_NONE;
    // An erase job is the header sector and nothing else.
    if (x->erase_only) return x->hdr_erased ? QB_OP_NONE : QB_OP_ERASE_HEADER;
    const uint8_t fetch = x->fetch;
    const uint32_t got = x->got, written = x->written;
    if (fetch == QB_FETCH_FAILED) return QB_OP_NONE;
    bool write = false;
    if (fetch == QB_FETCH_RUNNING) {
        // Only when the ring runs short, and only a whole sector.
        const uint32_t margin = stage_bytes > QB_EARLY_MARGIN ? QB_EARLY_MARGIN : stage_bytes / 2u;
        if (got - written >= QB_SECTOR_BYTES && got - written > stage_bytes - margin) {
            *sector = written / QB_SECTOR_BYTES;
            *n = QB_SECTOR_BYTES;
            write = true;
        }
    } else {
        const uint32_t len = x->len;
        if (written < len) {
            *sector = written / QB_SECTOR_BYTES;
            *n = len - written < QB_SECTOR_BYTES ? len - written : QB_SECTOR_BYTES;
            write = true;
        } else if (x->hdr_ready && !x->hdr_written) {
            // The header LAST, and only once core1 has read the body back and vouched for it (hdr_ready).
            return QB_OP_PROGRAM_HEADER;
        }
    }
    if (!write) return QB_OP_NONE;
    // The header is erased just before the FIRST body sector, not before (qb_op_t's note): from here a power cut
    // leaves an empty slot, never a half one -- and until here the old disk is still the slot's.
    return x->hdr_erased ? QB_OP_WRITE_SECTOR : QB_OP_ERASE_HEADER;
}

uint32_t qb_ring_room(const qb_xfer_t *x, uint32_t stage_bytes) {
    const uint32_t used = x->got - x->written;
    return used >= stage_bytes ? 0u : stage_bytes - used;
}

qb_due_t qb_core1_pending(const qb_xfer_t *x) {
    if (!x->active || x->cancel) return QB_DUE_NONE;
    if (x->op_failed) return QB_DUE_FAILED;
    if (x->erase_only) return x->hdr_erased ? QB_DUE_ERASED : QB_DUE_NONE;
    if (x->hdr_written) return QB_DUE_STORED;
    if (x->fetch == QB_FETCH_DONE && x->written >= x->len && !x->hdr_ready) return QB_DUE_READBACK;
    return QB_DUE_NONE;
}

bool qb_core1_due(const qb_xfer_t *x) { return qb_core1_pending(x) != QB_DUE_NONE; }

// ---- the wait for an idle drive ---------------------------------------------------------------------------------
static uint32_t progress_mark(const qb_xfer_t *x) {
    return x->written ^ (x->hdr_erased ? 0x80000000u : 0u) ^ (x->hdr_written ? 0x40000000u : 0u);
}

void qb_stall_reset(qb_stall_t *s, uint32_t now) {
    s->mark = 0;
    s->since = now;
    s->waiting = false;
}

bool qb_stall_expired(qb_stall_t *s, const qb_xfer_t *x, uint32_t stage_bytes, bool stage_wanted, uint32_t now) {
    uint32_t sector, n;
    // core0 owes an op of a store's unverified body that it can only do with the drive idle. Not while the container
    // is still arriving (the fetch has its own cap on the ring staying full), not while core1 owes the read-back, not
    // once the body is verified (hdr_ready: the header is finished, never thrown away), not for an erase job.
    const bool owed = x->active && !x->cancel && !x->erase_only && x->fetch == QB_FETCH_DONE && !x->hdr_ready &&
                      qb_writer_next(x, stage_bytes, &sector, &n) != QB_OP_NONE;
    const uint32_t mark = progress_mark(x);
    if (!owed || !s->waiting || mark != s->mark) {
        s->mark = mark;
        s->since = now;
        s->waiting = owed;
        return false;
    }
    // Counted whether or not the updater wants the stage; given back only when it does.
    return stage_wanted && now - s->since >= QB_IDLE_WAIT_MAX_MS;
}

bool qb_erase_header_if_needed(bool *erased) {
    *erased = false;
    if (qb_header_blank(qb_region())) return true;   // already empty: no erase, no wear
    if (!qb_flash_erase_header()) return false;
    *erased = true;
    return true;
}

// ---- flash -----------------------------------------------------------------------------------------------------
#ifndef WFMF_HOST_TEST
#include "hardware/flash.h"
#include "hardware/address_mapped.h"   // XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE
#include "pico/flash.h"                // flash_safe_execute

// Every floppy build is the Pimoroni Pico Plus 2 W (CMakeLists.txt, PICO_BOARD; CI builds the same): 16 MB.
_Static_assert(QB_FLASH_OFFSET + QB_REGION_BYTES <= PICO_FLASH_SIZE_BYTES - 11u * FLASH_SECTOR_SIZE,
               "the region ends below the eleven settings sectors at the top of flash (-11: chan_store.c)");
_Static_assert(QB_SECTOR_BYTES == FLASH_SECTOR_SIZE && QB_PAGE_BYTES == FLASH_PAGE_SIZE, "the flash geometry");

const uint8_t *qb_region(void) {
    // NOTRANSLATE: see config_store_load() (partitioned boots fault on XIP_BASE).
    return (const uint8_t *)(XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE + QB_FLASH_OFFSET);
}

// The bytes to program are copied into SRAM BEFORE each lockout: while flash is being erased or programmed the QMI
// is in direct mode and PSRAM (QMI CS1), where the stage lives, cannot be read. One page at a time, so the buffer is
// 256 bytes of .bss rather than a sector's 4 KB: a sector is an erase and sixteen page programs, each its own short
// flash_safe_execute (a page program is well under a millisecond). static: one op at a time (core0).
static uint8_t s_page[QB_PAGE_BYTES];

static void do_erase(void *p) { flash_range_erase(*(const uint32_t *)p, FLASH_SECTOR_SIZE); }
static void do_program(void *p) { flash_range_program(*(const uint32_t *)p, s_page, FLASH_PAGE_SIZE); }

static bool erase_at(uint32_t off) { return flash_safe_execute(do_erase, &off, 1000) == PICO_OK; }
static bool program_at(uint32_t off) { return flash_safe_execute(do_program, &off, 1000) == PICO_OK; }

bool qb_flash_erase_header(void) { return erase_at(QB_FLASH_OFFSET); }

bool qb_flash_write_sector(uint32_t sector, const uint8_t *src, uint32_t n) {
    if (n == 0 || n > QB_SECTOR_BYTES || (sector + 1u) * QB_SECTOR_BYTES > QB_BODY_MAX) return false;
    const uint32_t off = QB_BODY_OFFSET + sector * QB_SECTOR_BYTES;
    if (!erase_at(off)) return false;
    for (uint32_t p = 0; p < n; p += QB_PAGE_BYTES) {
        const uint32_t k = n - p < QB_PAGE_BYTES ? n - p : QB_PAGE_BYTES;
        memcpy(s_page, src + p, k);
        memset(s_page + k, 0xFF, QB_PAGE_BYTES - k);   // erased state past the container's end
        if (!program_at(off + p)) return false;
    }
    return true;
}

bool qb_flash_program_header(const uint8_t page[QB_HEADER_BYTES]) {
    memcpy(s_page, page, QB_HEADER_BYTES);
    return program_at(QB_FLASH_OFFSET);
}

#else   // WFMF_HOST_TEST

#include <stdlib.h>
static uint8_t *g_region;
static bool     g_fail_next;
static unsigned g_header_erases;

static void ensure(void) {
    if (!g_region) { g_region = malloc(QB_REGION_BYTES); memset(g_region, 0xFF, QB_REGION_BYTES); }
}
static bool failing(void) { bool f = g_fail_next; g_fail_next = false; return f; }

const uint8_t *qb_region(void) { ensure(); return g_region; }
uint8_t *qb_flash_test_region(void) { ensure(); return g_region; }
void qb_flash_test_reset(void) { ensure(); memset(g_region, 0xFF, QB_REGION_BYTES); g_fail_next = false; g_header_erases = 0; }
unsigned qb_flash_test_header_erases(void) { return g_header_erases; }
void qb_flash_test_fail_next(void) { g_fail_next = true; }

bool qb_flash_erase_header(void) {
    ensure();
    if (failing()) return false;
    memset(g_region, 0xFF, QB_SECTOR_BYTES);
    g_header_erases++;
    return true;
}

bool qb_flash_write_sector(uint32_t sector, const uint8_t *src, uint32_t n) {
    ensure();
    if (n == 0 || n > QB_SECTOR_BYTES || (sector + 1u) * QB_SECTOR_BYTES > QB_BODY_MAX) return false;
    if (failing()) return false;
    uint8_t *dst = g_region + QB_SECTOR_BYTES + sector * QB_SECTOR_BYTES;
    memset(dst, 0xFF, QB_SECTOR_BYTES);
    memcpy(dst, src, n);
    return true;
}

bool qb_flash_program_header(const uint8_t page[QB_HEADER_BYTES]) {
    ensure();
    if (failing()) return false;
    // NOR programming only clears bits: model it, so a header programmed over a sector nobody erased reads wrong.
    for (unsigned i = 0; i < QB_HEADER_BYTES; i++) g_region[i] &= page[i];
    return true;
}
#endif
