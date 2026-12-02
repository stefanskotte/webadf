#pragma once
/*
 * The adapters' own firmware, brought to the version this main board carries (adapter_fw.h: one version for both).
 * Pure (the link and the clock come in through au_env_t), so it runs on the host against a fake adapter
 * (test/test_adapter_update.c); rom_host.c steps it from the poll loop, an exchange at a time (au_run_step).
 *
 * Due: an adapter that answers HELLO with a version other than the board's (fw_version.h reads it from the fw
 * string). Not every adapter can take one: before link proto 6, or booted unpartitioned (HELLO's fw slot 3: never given
 * `swd.sh install`), it has no FW_* commands: "needs SWD install", never tried (an FW_BEGIN or FW_BOOT answered
 * "unknown command" says the same, remembered for that adapter's version).
 *
 * When (the user's rule: an adapter restarts into new firmware only while the Amiga is off, or on the web's "Update now"
 * job, fwadapter, which the user confirms knowing the Amiga needs a reset afterwards). The adapter and this board both
 * run from the Amiga's 5 V, so "off" is the adapter's next power-on (link proto 7):
 *
 *   STAGE, at any time: FW_BEGIN (size, sha256), FW_DATA in 1 KB pieces, FW_END, and no FW_BOOT. The adapter keeps
 *   serving from SRAM throughout and writes only its idle slot, as a ROM add does; FW_END checks the SHA-256 over its
 *   flash and marks the slot staged. State "staged <version>". Not while the adapter's HELLO shows the start-up check,
 *   the banner or the boot menu (phase not 0), and no BUSY wait at any frame: met mid-way, the upload is given up (the
 *   menu's fetch and ROM: pages need the link) and started over AU_MENU_RETRY_MS later.
 *   SWITCH at the adapter's next power-on, by the adapter itself, before it serves anything (adapter fw_slot.h
 *   fw_slot_at_boot: the 68000 is still in the Amiga's power-on reset). Its trial buys at its first HELLO answered (from
 *   the main loop, or the banner's and menu's loops): this board asks every adapter HELLO as soon as it boots
 *   (net_main.c), and the watch does every few seconds. A trial cut by a power-off is tried again at the next power-on,
 *   at most 3 times; one that crashes (the watchdog) is a real revert. A reverted image (HELLO bit 5, FW_INFO naming
 *   this board's image) fails for good: not staged again.
 *
 * So nothing here needs the Amiga's state. A proto-6 adapter (no staging) is "due" and only the job updates it.
 *
 * THE JOB ("Update now"): staged already with this image (FW_INFO's sha256), else staged now; then FW_BOOT, which
 * restarts the adapter into it on trial at once; then HELLO every AU_HELLO_MS (the lock taken for each one only) until
 * it answers with the new version, no longer on trial (its first HELLO answered is what makes it keep the image), at
 * most AU_BOOT_WAIT_MS. A 32-bit pair: B, then A, each whole before the next. The link is held from FW_BEGIN (or
 * FW_INFO) to FW_END / FW_BOOT: the console's own upload would otherwise drop it.
 *
 * Failures. Some say the image itself won't do on this adapter (it reverted, never came back, never kept itself, was
 * refused): "failed: <why>", saved (au_rec_t, in flash: net_main.c) and not tried again until this board carries
 * another version, the adapter shows another version, or a job asks. Others are the moment's (no answer, the menu up):
 * tried again after AU_RETRY_MS, doubling up to AU_RETRY_MAX_MS, with no limit; those that might be the image or the
 * link (a SHA-256 mismatch, a flash write failing, a garbled answer) count, and AU_TRIES of them in a row fail it for
 * good.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "adapter_link.h"
#include "fw_version.h"
#include "link_retry.h"
#include "rom_report.h"

#define AU_BOOT_WAIT_MS 90000u    // the job, after FW_BOOT: the new firmware's HELLO, not on trial, within this
#define AU_HELLO_MS     500u      // ... asked this often
#define AU_RETRY_MS     60000u    // a failure of the moment: tried again after this, doubling ...
#define AU_RETRY_MAX_MS 1800000u  // ... up to 30 minutes
#define AU_TRIES        3         // failures that count, in a row, before the version fails for good
#define AU_WHY_MAX      40
#define AU_PROGRESS_STEP 25       // a status report every this many percent of an upload (net_main.c)
#define AU_MENU_RETRY_MS 10000u   // staging met the banner or the menu: given up there, tried again after this (once
                                  // the adapter's HELLO shows phase 0 again; not a failure, no backoff)
#define AU_JOB_BUSY_MS  15000u    // the job waits at most this for the banner or menu at a frame (LINK_BUSY_WAIT_MS),
                                  // then fails "busy: ..." (the menu's fetch and pages wait for the link meanwhile)

typedef enum {
    AU_NONE,       // nothing to say: unpowered, never answered
    AU_CURRENT,    // the board's version
    AU_DUE,        // behind: to be staged (proto 7) at the next pass, or after a retry's wait; proto 6: the job only
    AU_UPDATING,   // an upload under way: pct
    AU_STAGED,     // this board's image staged in the idle slot: taken at the adapter's next power-on (or the job)
    AU_FAILED,     // this version failed on this adapter: why
    AU_NEEDS_SWD,  // no FW_* commands: one SWD install (swd.sh install)
} au_kind_t;

typedef struct {
    au_kind_t kind;
    uint8_t pct;
    char ver[FW_VERSION_MAX];   // as last seen ("" not known)
    char why[AU_WHY_MAX];       // AU_FAILED
    uint8_t proto;      // the adapter's link protocol, as last seen (staging needs LINK_PROTO_STAGE)
    uint8_t phase;      // HELLO's phase, as last seen: not 0 (the check, the banner, the menu): no staging now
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
} au_t;

// saved: the record read back at boot (NULL: none); one for another target is dropped.
void au_init(au_t *u, const char *target, const au_rec_t *saved);

// The watch's look (b: every port's last answers): each port's state.
void au_observe(au_t *u, const rom_board_t *b, uint32_t now);

// The ports to stage now (due, proto 7, the last HELLO's phase 0, not waiting out a retry), B first; marked updating (0%), so a status can go
// out before the run. 0: none.
int au_begin(au_t *u, uint32_t now, int ports[LINK_PORTS]);

// The state for the status (rom_board_t.fw_state): "current", "due", "updating NN%", "staged <version>",
// "failed: <why>", "needs SWD install"; "" when there is nothing to say.
void au_state_text(const au_t *u, int port, char *out, size_t cap);

typedef struct {
    // Both may answer LINK_E_PENDING (the link without waiting, adapter_link.h link_x_*): the exchange's answer not in
    // yet: the run's step ends there, and the next step makes the same call again (the same request: it goes out once).
    link_status_t (*hello)(void *ctx, int port, link_hello_t *h);   // one HELLO (a quick one: LINK_WAIT_QUICK)
    // One FW_* frame, ONE try (READY waits as link_fw_call's), never waiting for the banner or the menu: LINK_E_BUSY_MENU at
    // once while it is up (the run waits, a timer: au_run_step), LINK_E_BUSY_LOCAL while a romnet session holds the
    // adapter (a few ms: tried again in a moment), LINK_E_BUSY once a compaction's tries ran out (link_retry.h).
    link_status_t (*call)(void *ctx, int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got);
    // the link, from FW_INFO / FW_BEGIN to FW_END / FW_BOOT (a sequence: link_seq_begin), never waited for: false while
    // the other core holds it (the run tries again at its next step, nothing sent meanwhile)
    bool (*lock)(void *ctx);
    void (*unlock)(void *ctx);
    void (*sleep)(void *ctx, uint32_t ms);   // the blocking wrappers' waits only (au_run, au_job)
    uint32_t (*now)(void *ctx);
    // may be NULL: every 10% of an upload (u's state already says it: a status may be owed from here)
    void (*progress)(void *ctx, int port, uint8_t pct);
    void (*note)(void *ctx, const char *msg);             // may be NULL: the log
    void *ctx;
    const uint8_t *img;     // adapter_fw
    uint32_t len;
    const uint8_t *sha256;  // adapter_fw_sha256
} au_env_t;

// The automatic staging's answer when it met the banner or the menu (not a failure: waits for it to close; the same
// words as the link's busy word, a pointer of its own).
extern const char AU_MENU_WAIT[];
// The job's (and the log's) error words.
#define AU_ERR_SWD       "needs SWD install"
#define AU_ERR_DAMAGED   "the firmware arrived damaged"
#define AU_ERR_REFUSED   "the adapter refused the firmware"
#define AU_ERR_REVERTED  "the new firmware did not start"   // the adapter is back on its old firmware
#define AU_ERR_NO_ANSWER "no answer after the restart"
#define AU_ERR_NOT_KEPT  "the new firmware did not keep itself"
#define AU_ERR_NO_GO     "the adapter did not restart"

// A run: stages (forced false) or updates now (forced: the job: staged if need be, then FW_BOOT and the wait) ports[0..n)
// in that order; stops at the first that fails. A step machine (the caller's loop runs between its steps): each
// au_run_step is one exchange (a HELLO, a frame of the upload); its waits are timers (au_run_wait): the banner or the
// menu (the job: one try a second, AU_JOB_BUSY_MS a frame; the automatic staging: none, AU_MENU_WAIT), a romnet
// session's few ms, the new firmware's HELLO every AU_HELLO_MS after FW_BOOT. The link is held (env->lock) from FW_INFO /
// FW_BEGIN to FW_END / FW_BOOT, across steps.
typedef struct {
    int ports[LINK_PORTS], n, k;
    bool forced;
    uint8_t phase;
    bool locked, waiting;
    uint32_t at;           // waiting: the next step not before
    uint32_t pos;          // FW_DATA's
    uint32_t t0;           // after FW_BOOT: the wait's start
    bool seen_new, stayed;
    link_busy_t busy;
    bool want_lock;        // the lock wanted: taken at the start of a step (env->lock), nothing sent until it is
    bool begun;            // the upload's 0% said (an FW_BEGIN tried again is not a new start)
    // the job's look first (au_job_begin): each asked port HELLO'd a step at a time (B first), the ones behind kept
    bool asking;
    int ask[LINK_PORTS], nask, ai;
    const char *ask_last;  // "amiga off" until one answers
} au_run_t;
void au_run_begin(au_run_t *r, const int *ports, int n, bool forced);
// One step. True when the run is over: *why NULL when done, else the error word of the port that failed (AU_MENU_WAIT:
// staging met the menu). False: more to do (au_run_wait says when).
bool au_run_step(au_t *u, const au_env_t *env, au_run_t *r, const char **why);
// True with *at when the next step waits for that time.
bool au_run_wait(const au_run_t *r, uint32_t *at);
// Given up (a re-pairing): the link let go; a port being updated is due again (nothing counted).
void au_run_cancel(au_t *u, const au_env_t *env, au_run_t *r);
// The run stepped to its end (env->sleep for its waits). NULL when done, else the error word of the one that failed.
const char *au_run(au_t *u, const au_env_t *env, const int *ports, int n, bool forced);

// The fwadapter job ("Update now"): port 0 (A), 1 (B), or -1 for every powered adapter (B then A). Its failure record
// cleared first. Each is asked HELLO now: one current already is left alone, and none due is done. NULL when done,
// else the error word ("amiga off" when none is powered, the link's word for a port that doesn't answer).
const char *au_job(au_t *u, const au_env_t *env, int port);
// The same as a run, its HELLOs too (one a step, before the run proper): true, unless port is not one (*why). Its end
// (au_run_step's *why) as au_job's.
bool au_job_begin(au_t *u, const au_env_t *env, au_run_t *r, int port, const char **why);
