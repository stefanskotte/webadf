#pragma once
/*
 * The adapters' own firmware, brought to the version this main board carries (adapter_fw.h: one version for both).
 * Pure (the link and the clock come in through au_env_t), so it runs on the host against a fake adapter
 * (test/test_adapter_update.c); net_main.c drives it on core0, between polls.
 *
 * Due: an adapter that answers HELLO with a version other than the board's (fw_version.h reads it from the fw
 * string). Not every adapter can take one: before link proto 6, or booted unpartitioned (HELLO's fw slot 3: never given
 * `swd.sh install`), it has no FW_* commands: "needs SWD install", never tried (and an FW_BEGIN answered "unknown
 * command" says the same).
 *
 * When. The user's rule: an adapter is restarted into new firmware only while the Amiga is off, or when the web's
 * "Update now" job (fwadapter) says the user accepts that the Amiga needs a reset afterwards. Never under a running
 * Amiga otherwise. The adapter and this board are powered from the Amiga's 5 V, so "off" as in switched off leaves
 * nothing to talk to (the port's VSENSE is low: "unpowered"). What can be seen with the adapter powered is whether the
 * 68000 reads the ROM: HELLO's reads counter (the adapter's /OE pulses). A running Amiga reads its Kickstart all the
 * time (exec, the interrupt code); one held in reset, halted, or running from a MapROM copy does not. So the board
 * counts as off ("quiet") when every powered adapter answers, shows phase 0 (no banner, menu or check), and two fresh
 * HELLOs of each at least AU_QUIET_MS apart carry the same reads count (the later no older than AU_FRESH_MS). Then the
 * due adapters are updated at once; else they are "waiting", and go the moment the board turns quiet. The quiet is
 * checked once more by a fresh HELLO right before FW_BOOT (the upload takes seconds): reads moved, and the adapter is
 * left as it is (the checked image waits in its idle slot; nothing restarted), "waiting" again.
 *
 * The update of one adapter: FW_BEGIN (size, sha256), FW_DATA in 1 KB pieces, FW_END (the adapter checks the
 * SHA-256 over its flash), then FW_BOOT; the link is held from FW_BEGIN to FW_BOOT (the console's own upload would
 * otherwise drop it). The upload itself never disturbs the Amiga: the adapter serves from SRAM and writes only its idle
 * slot. FW_BOOT restarts the adapter into the new image on trial; then HELLO every AU_HELLO_MS (the lock taken only
 * for each one) until it answers with the new version and no longer on trial (its first HELLO answered is what makes
 * it keep the image: the adapter buys at once), at most AU_BOOT_WAIT_MS. A 32-bit pair: B, then A, each whole before
 * the next.
 *
 * Failures. Some say the image itself won't do on this adapter (it went back to the old firmware, never came back,
 * never kept itself, the image refused): "failed: <why>", saved (au_rec_t, in flash: net_main.c) and not tried again
 * until this board carries another version, the adapter shows another version, or a job asks. Others are the moment's
 * (no answer, the menu up, an upload of the console's open on the adapter): tried again after AU_RETRY_MS, doubling up
 * to AU_RETRY_MAX_MS, with no limit (they never get as far as a restart); those that might be the image or the link
 * (a SHA-256 mismatch, a flash write failing, a garbled answer) count, and AU_TRIES of them in a row fail it for good.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "adapter_link.h"
#include "fw_version.h"
#include "rom_report.h"

#define AU_QUIET_MS     10000u    // ROM reads unchanged over this long: the Amiga is off (not running from the ROM)
#define AU_FRESH_MS     15000u    // ... the later HELLO of the two no older than this (the watch asks every 5 s)
#define AU_BOOT_WAIT_MS 90000u    // after FW_BOOT: the new firmware's HELLO, not on trial, within this
#define AU_HELLO_MS     500u      // ... asked this often
#define AU_RETRY_MS     60000u    // a failure of the moment: tried again after this, doubling ...
#define AU_RETRY_MAX_MS 1800000u  // ... up to 30 minutes
#define AU_TRIES        3         // failures that count, in a row, before the version fails for good
#define AU_WHY_MAX      40

typedef enum {
    AU_NONE,       // nothing to say: unpowered, never answered
    AU_CURRENT,    // the board's version
    AU_WAITING,    // due, the Amiga running: waits for it to be off (or the job)
    AU_DUE,        // due, the Amiga off: goes at the next pass (or after a retry's wait)
    AU_UPDATING,   // under way: pct of the upload (100 while it restarts)
    AU_FAILED,     // this version failed on this adapter: why
    AU_NEEDS_SWD,  // no FW_* commands: one SWD install (swd.sh install)
} au_kind_t;

typedef struct {
    au_kind_t kind;
    uint8_t pct;
    char ver[FW_VERSION_MAX];   // as last seen ("" not known)
    char why[AU_WHY_MAX];       // AU_FAILED
    // the quiet: reads as last seen fresh, since when, and when last seen so
    bool have_reads;
    uint32_t reads, reads_since, seen_at;
    bool no_fw;         // FW_* answered "unknown command" at this version (its HELLO couldn't tell): needs SWD install
    uint8_t tries;      // counted failures in a row
    uint8_t backoffs;   // failures of the moment in a row (the retry's doubling)
    bool retry;         // no automatic try before retry_at
    uint32_t retry_at;
} au_port_t;

// The failures that stand (au_t.rec), kept over reboots: the board's version they apply to, and per port the
// adapter's version that failed ("" none) and why.
typedef struct {
    char target[FW_VERSION_MAX];
    char from[LINK_PORTS][FW_VERSION_MAX];
    char why[LINK_PORTS][AU_WHY_MAX];
} au_rec_t;
#define AU_REC_BYTES 256   // one flash page: magic 'AUF1', the strings, CRC-32
void au_rec_encode(const au_rec_t *r, uint8_t out[AU_REC_BYTES]);
bool au_rec_decode(const uint8_t in[AU_REC_BYTES], au_rec_t *r);   // false (r zeroed) unless a whole record

typedef struct {
    const char *target;   // the version this board carries (adapter_fw_version)
    au_port_t port[LINK_PORTS];
    au_rec_t rec;
    bool rec_dirty;       // rec changed: save it (net_main.c), then clear this
    bool quiet;           // the last look: the Amiga off (see above)
} au_t;

// saved: the record read back at boot (NULL: none); one for another target is dropped.
void au_init(au_t *u, const char *target, const au_rec_t *saved);

// The watch's look (b: every port's last answers, fresh or standing in): each port's state, and the quiet.
void au_observe(au_t *u, const rom_board_t *b, uint32_t now);

// The ports to update now by themselves (the quiet, due, not waiting out a retry), B first; marked updating (0%), so
// a status can go out before the run. 0: none.
int au_begin(au_t *u, uint32_t now, int ports[LINK_PORTS]);

// The state for the status (rom_board_t.fw_state): "current", "waiting", "due", "updating NN%", "failed: <why>",
// "needs SWD install"; "" when there is nothing to say.
void au_state_text(const au_t *u, int port, char *out, size_t cap);

typedef struct {
    link_status_t (*hello)(void *ctx, int port, link_hello_t *h);   // one HELLO (a quick one: LINK_WAIT_QUICK)
    // one FW_* frame, BUSY and READY waits as link_fw_call
    link_status_t (*call)(void *ctx, int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got);
    void (*lock)(void *ctx);     // the link, from FW_BEGIN to FW_BOOT
    void (*unlock)(void *ctx);
    void (*sleep)(void *ctx, uint32_t ms);
    uint32_t (*now)(void *ctx);
    void (*progress)(void *ctx, int port, uint8_t pct);   // may be NULL: every 10% of an upload
    void (*note)(void *ctx, const char *msg);             // may be NULL: the log
    void *ctx;
    const uint8_t *img;     // adapter_fw
    uint32_t len;
    const uint8_t *sha256;  // adapter_fw_sha256
} au_env_t;

// au_run's answer when it stopped because the Amiga is running again (not a failure: the ports are waiting).
extern const char AU_AMIGA_ON[];
// The job's (and the log's) error words.
#define AU_ERR_SWD       "needs SWD install"
#define AU_ERR_DAMAGED   "the firmware arrived damaged"
#define AU_ERR_REFUSED   "the adapter refused the firmware"
#define AU_ERR_REVERTED  "the new firmware did not start"   // the adapter is back on its old firmware
#define AU_ERR_NO_ANSWER "no answer after the restart"
#define AU_ERR_NOT_KEPT  "the new firmware did not keep itself"
#define AU_ERR_NO_GO     "the adapter did not restart"

// Updates ports[0..n) in that order (stops at the first that fails). forced: the job (no quiet needed, no retry wait).
// NULL when all are current, AU_AMIGA_ON (auto only), or the error word of the one that failed.
const char *au_run(au_t *u, const au_env_t *env, const int *ports, int n, bool forced);

// The fwadapter job ("Update now"): port 0 (A), 1 (B), or -1 for every powered adapter (B then A). Its failure record
// cleared first. Each is asked HELLO now: one current already is left alone, and none due is done. NULL when done,
// else the error word ("amiga off" when none is powered, the link's word for a named port that doesn't answer).
const char *au_job(au_t *u, const au_env_t *env, int port);
