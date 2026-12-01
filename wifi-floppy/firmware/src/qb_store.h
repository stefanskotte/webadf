#ifndef QB_STORE_H
#define QB_STORE_H
// Quick boot (spec docs/superpowers/specs/2026-12-01-quick-boot-design.md): one disk kept in the board's own flash,
// loaded into DF0 at every power-on before Kickstart looks, read-only, until the web app removes it.
//
// This header is the pure half -- the flash layout, the header codec, the container check, the boot load, and the
// rules that decide what the board does with the server's word and in what order core0 writes -- so all of it runs
// in the host tests. Only qb_flash_* and qb_region() touch flash, and they have a host backing (a RAM buffer) like
// drive_store's.
//
// RULE: no pico-sdk include here or in qb_store.c outside its #ifndef WFMF_HOST_TEST device block.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// ---- the flash region ------------------------------------------------------------------------------------------
// Above partition B (partitions.json: A 32K+4096K, B 4128K+4096K, so B ends at 8224K), far below the settings stores
// (the top 8 sectors of the 16 MB part: token, config, fw_state, display, drive, override, boot trail, key). An OTA
// writes only the other partition (fw_rom.c refuses any offset outside it), so the slot survives an update.
#define QB_FLASH_OFFSET   (8224u * 1024u)
#define QB_REGION_BYTES   (2560u * 1024u)
#define QB_SECTOR_BYTES   4096u
#define QB_PAGE_BYTES     256u
// Sector 0 is the header; the container starts at sector 1, exactly as GET /api/device/image/<sha> served it.
#define QB_BODY_OFFSET    (QB_FLASH_OFFSET + QB_SECTOR_BYTES)
#define QB_BODY_MAX       (QB_REGION_BYTES - QB_SECTOR_BYTES)          // 2,617,344
// The largest container a DF0 slot takes: a WFMF of 160 tracks at TRACK_MAX_BYTES (psram_image.h), each with its
// u32 bit count, after the 16-byte header. 2,294,416 B. (A WFAD is 16 + 1,802,240.)
#define QB_CONTAINER_MAX  (16u + 160u * (4u + 14336u))

#define QB_MAGIC          0x42514657u    // 'WFQB', little-endian
#define QB_LAYOUT         1u
#define QB_HEADER_BYTES   QB_PAGE_BYTES  // one program page; the rest of sector 0 stays erased
// The same lengths as the poll's desired disk (DC_TITLE_MAX / DC_LABEL_MAX, device_client.h; checked in qb_store.c).
#define QB_TITLE_MAX      48
#define QB_LABEL_MAX      24
#define QB_DISK_ID_MAX    64

typedef struct {
    uint32_t length;                      // container bytes in sectors 1..
    uint32_t version;                     // the quickBoot.version this was stored for (logged; the cursor is RAM)
    uint8_t  sha256[32];                  // the disk as the server names it: quickBoot.sha256, sent back as qb=
    uint8_t  body_sha256[32];             // sha256 of the container bytes, read back from flash before the header
    char     disk_id[QB_DISK_ID_MAX + 1];
    char     title[QB_TITLE_MAX + 1];
    char     label[QB_LABEL_MAX + 1];
} qb_header_t;

uint32_t qb_crc32(const uint8_t *p, size_t n);
// False, nothing written: a length of 0 or past QB_CONTAINER_MAX.
bool qb_header_encode(const qb_header_t *h, uint8_t page[QB_HEADER_BYTES]);
// True only for the magic, layout 1, a length in range, NUL-terminated strings, and the CRC.
bool qb_header_decode(const uint8_t page[QB_HEADER_BYTES], qb_header_t *h);
// True when `p` is not the erased header (any byte other than 0xFF in the first page): a slot that was being written.
bool qb_header_blank(const uint8_t page[QB_HEADER_BYTES]);

// The container's shape as image_loader takes it into a DF0 slot: a WFAD of 160 x 22 sectors and exactly its size,
// or a WFMF v1 of 160 tracks, each <= TRACK_MAX_BYTES, padded to 4, ending exactly at `len`. Checked before the header
// is written, so a slot never holds what the boot load would refuse.
bool qb_container_ok(const uint8_t *p, uint32_t len);

typedef enum { QB_SLOT_EMPTY = 0, QB_SLOT_OK, QB_SLOT_BAD_HEADER, QB_SLOT_BAD_BODY } qb_slot_t;
const char *qb_slot_name(qb_slot_t s);
// The header, then the body's sha256 against it. `region` is the whole region (header sector first).
qb_slot_t qb_slot_check(const uint8_t *region, qb_header_t *h);
// The power-on load (spec "Power-on"): the header, then ONE pass over the body that both hashes it and feeds
// image_parse_begin/feed/end into PSRAM slot `slot`. QB_SLOT_OK only when the header, the parse and the sha256 all
// hold; anything else leaves `slot` reset (image_parse_end / psram_image_reset_slot) and must not be published.
qb_slot_t qb_boot_load(const uint8_t *region, int slot, qb_header_t *h);

// ---- the act-on-state rules (spec "Protocol") ------------------------------------------------------------------
// The board acts on the state in every poll body, never on the cursor: the server's sha differs from the slot's,
// store it; null with a slot full, erase the header.
typedef struct {
    bool        known;          // a body has carried quickBoot this boot
    const char *want_sha;       // the server's sha256, "" for null (the slot must be empty)
    const char *slot_sha;       // what the header says right now, "" = empty
    bool        job_active;     // a job is running (core1 started it, core0 has not let go)
    bool        job_erase;      // ...and it is an erase
    const char *job_sha;        // ...a store of this digest
    bool        blocked;        // want_sha failed its sha256 3 times this boot, or the server refused it for good
    bool        waiting;        // a failed job's backoff is running
    bool        can_stage;      // the stage is free (no firmware update holds it) and the board may fetch now
} qb_decide_in_t;
typedef enum { QB_ACT_NONE = 0, QB_ACT_STORE, QB_ACT_ERASE, QB_ACT_CANCEL } qb_act_t;
qb_act_t qb_decide(const qb_decide_in_t *in);

// Retries (spec: "A job that fails is retried with backoff. A digest that fails its sha256 3 times is blocked for
// this boot (like dc_block_digest)"). One record: the board stores one disk at a time.
#define QB_RETRY_FLOOR_MS 5000u
#define QB_RETRY_CAP_MS   300000u
#define QB_SHA_FAILS_MAX  3u
typedef struct {
    char     sha[65];           // the digest the counts are for
    uint32_t sha_fails;         // read-back or container failures of `sha`
    bool     blocked;
    uint32_t backoff_ms;
    uint32_t retry_at;
    bool     waiting;
} qb_retry_t;
void qb_retry_init(qb_retry_t *r);
// A failed job for `sha`. `sha_failure`: the bytes were wrong (read back, or not a container), which counts towards
// the block; `permanent`: the server said 400/404/422, blocked at once. Anything else backs off only.
void qb_retry_fail(qb_retry_t *r, const char *sha, bool sha_failure, bool permanent, uint32_t now);
void qb_retry_ok(qb_retry_t *r);
bool qb_retry_blocked(const qb_retry_t *r, const char *sha);
bool qb_retry_waiting(qb_retry_t *r, uint32_t now);     // clears itself once the time has come

// ---- the store job, shared by core1 (fetch, decide, verify) and core0 (every flash write) ----------------------
// Erasing and programming stall the QMI, flash AND PSRAM, so they happen only on core0, in its loop, while the drive
// is idle (drive_store_idle: the deferred-write rule the settings stores use), one sector per pass under
// flash_safe_execute. core1 never writes flash for a job; it fills the stage and decides.
//
// The stage is a ring (QB_STAGE is the caller's: main.c lends the 2 MB firmware-update stage). A container up to the
// ring's size is staged whole and written after the fetch; a longer one (a long-track WFMF, up to QB_CONTAINER_MAX)
// has its first sectors written while the rest arrives, and the fetch waits for room.
//
// Ownership: core1 sets `active` (only when it is false) and everything marked core1; core0 writes the rest and is
// the only one that clears `active`, when it sees `cancel` -- so a job's fields are never reset under an op.
typedef enum { QB_FETCH_RUNNING = 0, QB_FETCH_DONE, QB_FETCH_FAILED } qb_fetch_t;
typedef struct {
    volatile bool     active;
    volatile bool     cancel;        // core1: end the job (done, failed or replaced); core0 clears it with `active`
    volatile bool     erase_only;    // core1: the server said null -- the header sector only
    volatile uint8_t  fetch;         // core1: qb_fetch_t
    volatile uint32_t got;           // core1: container bytes in the stage, published after the bytes
    volatile uint32_t len;           // core1: the whole container, set before fetch becomes DONE
    volatile bool     hdr_ready;     // core1: hdr_page holds the header to program
    uint8_t           hdr_page[QB_HEADER_BYTES];
    volatile bool     hdr_erased;    // core0: the header sector is erased (the slot is empty from here)
    volatile uint32_t written;       // core0: body bytes programmed from offset 0
    volatile bool     hdr_written;   // core0: the header is programmed (the slot is valid from here)
    volatile bool     op_failed;     // core0: a flash op returned an error; the job stops
} qb_xfer_t;

typedef enum { QB_OP_NONE = 0, QB_OP_ERASE_HEADER, QB_OP_WRITE_SECTOR, QB_OP_PROGRAM_HEADER } qb_op_t;
// While the fetch runs, a sector is written only once the ring is this close to full: writes stall core1 (the
// lockout parks it), and a download that is not short of room is better left to run. 64 KB: with the 2 MB stage,
// every DD WFMF (2,027,536 B) and HD WFAD (1,802,256 B) is staged whole first; only a long-track WFMF writes early.
#define QB_EARLY_MARGIN   (64u * 1024u)
// core0's next op, and for QB_OP_WRITE_SECTOR the body sector and its byte count (the last one may be short).
qb_op_t qb_writer_next(const qb_xfer_t *x, uint32_t stage_bytes, uint32_t *sector, uint32_t *n);
// Room in the ring for the next bytes of the fetch.
uint32_t qb_ring_room(const qb_xfer_t *x, uint32_t stage_bytes);
// core1 has something to do for the job (cut the long poll short for it): the header erased for an erase job, the
// body all written, the header written, or an op failed.
bool qb_core1_due(const qb_xfer_t *x);
// Starts a job (core1, only while !active). The stage is the caller's.
void qb_xfer_start(qb_xfer_t *x, bool erase_only);

// ---- flash -----------------------------------------------------------------------------------------------------
const uint8_t *qb_region(void);                    // the region for reading (XIP, no cache, no translation)
bool qb_flash_erase_header(void);
// Erase body sector `sector` and program `n` (<= QB_SECTOR_BYTES) bytes from `src` into it (0xFF past n).
bool qb_flash_write_sector(uint32_t sector, const uint8_t *src, uint32_t n);
// Program the header page into the (already erased) header sector.
bool qb_flash_program_header(const uint8_t page[QB_HEADER_BYTES]);

#ifdef WFMF_HOST_TEST
void qb_flash_test_reset(void);                    // the whole region erased
void qb_flash_test_fail_next(void);                // the next flash op returns false
uint8_t *qb_flash_test_region(void);               // write access, to corrupt a slot
#endif
#endif
