#pragma once
/*
 * The ROM host: everything a board that drives ROM adapters does between and during its polls, apart from the poll
 * itself and the status report (the board's own: net_main.c on the wifirom main board, the floppy's core1 loop on the
 * combined board, spec 2026-12-02-combined-board-design.md):
 *
 *   - the adapter watch: HELLO + LIST on every port every ROM_HOST_WATCH_MS (ROM_HOST_WATCH_MENU_MS while a boot menu
 *     pages its folder), also while a poll is held (rom_host_hold_hook); a change ends the hold and is reported. A step
 *     machine like the runs: one exchange a step without waiting for its answer (adapter_link.h link_x_*);
 *   - every link exchange of the runs, the watch and the pages is that non-blocking form: sent, then its answer looked
 *     for at later steps, its deadline checked per step; no step waits on the adapter more than LINK_X_SPIN_US;
 *   - the `rom` object of the status report (rom_report.c), rebuilt from each look;
 *   - jobs (romJob, rom_jobs.c), one at a time, their result in every status from then on, acked by the next poll;
 *   - the boot menu's fetch (a ROM: library row chosen on the Amiga) and its ROM: folder's pages;
 *   - the adapters' own firmware (adapter_update.h): staged by itself, or the fwadapter job;
 *   - a job, a fetch and a staging are runs (one at a time): step machines stepped from the points below, every step
 *     bounded (one link exchange, one request, a slice of hashing), their waits timers, so the loop around them never
 *     stops for one: its polls (without romAck meanwhile), status reports and the board's own work go on;
 *   - Transfer over romnet (rom_xfer.h): its tick, its work instead of a poll, its poll parameters and body cursors;
 *   - HELLO at boot (an adapter on trial keeps its new firmware).
 *
 * One core calls all of it (the network core), never two at once. The link's own lock keeps a console on the other
 * core apart (adapter_link.h). The network requests, the image buffer, the waits and the adapter-update record go
 * through rom_host_env_t, so the board decides how (rom_host_rc_env fills the requests from a rom_client).
 *
 * The poll loop's shape (net_main.c poll_loop is the reference):
 *
 *   for (;;) {
 *       owe |= rom_host_between_polls();            // a run's steps; menu fetch, adapter firmware staging, folder pages
 *       if (rom_host_take_result()) result_owed = true;   // a job ended: its result before the next poll
 *       if (owe || result_owed || 60 s) report status, its "rom" member rom_host_status_json(), then
 *           rom_host_status_sent(); while result_owed fails: rom_host_sleep(backoff) and round again, no poll;
 *       ... the board's own work (its firmware update) ...
 *       if (rom_host_instead_of_poll(&owe)) continue;   // a run's network step, or Transfer moves a file: no poll
 *       rom_host_hold_begin();
 *       poll (path with rom_host_poll_params), its hold hook calling rom_host_hold_hook() every ms (unless the answer
 *            has started to arrive); every 200 body through rom_host_take_job() and rom_host_take_body();
 *       owe |= rom_host_hold_end(interrupted);
 *       a job (seq > 0, not rom_host_ack()): rom_host_run_job() starts it (stepped from the points above);
 *       a job without a usable seq: rom_host_sleep(ROM_HOST_JOB_PACE_MS) before polling again.
 *   }
 * A re-pairing (another token, maybe another account): rom_host_cancel() first.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "adapter_link.h"
#include "adapter_update.h"
#include "rom_client.h"
#include "rom_report.h"

#define ROM_HOST_WATCH_MS      5000    // the adapter watch's period
#define ROM_HOST_WATCH_MENU_MS 1000    // ... while an adapter of proto 5 shows its boot menu (its folder pages)
#define ROM_HOST_JOB_PACE_MS   5000    // after a job that can't be run or acked (no readable seq): wait before polling
#define ROM_HOST_IMAGE_WAIT_MS 120000  // a job's wait for a busy image buffer (env->image_busy): then "no memory" -- well
                                       // inside the web's 5-minute job expiry; the holder (an update) is never held up

typedef struct {
    // --- the network (rom_host_rc_env: a rom_client's requests); req_ctx is theirs ---
    // A slice of a WROM container: as rom_jobs.h rom_job_env_t.part (rc_get_rom_part).
    bool (*part)(void *req_ctx, const char *sha256, link_ref_t ref, uint32_t off, uint32_t len, uint8_t *buf,
                 uint32_t cap, uint32_t *got, char sha_out[65]);
    // GET a page of the ROM: library (JSON, NUL-terminated, valid until the next request): NULL unless a whole 200.
    const char *(*library)(void *req_ctx, uint32_t offset, uint8_t limit);
    // POST a WROM container to rom-upload: true on a 2xx answer.
    bool (*upload)(void *req_ctx, const uint8_t *wrom, uint32_t len);
    // ... in parts (rom_jobs.h rom_job_env_t.upload_part; NULL: the whole body through upload).
    bool (*upload_part)(void *req_ctx, const uint8_t *part, uint32_t off, uint32_t len, uint32_t total,
                        const char *sha_hex);
    void *req_ctx;

    // --- the board; ctx is theirs ---
    // Called wherever the host waits (rom_host_sleep, every 50 ms at most; the main board serves an asked-for reboot
    // from it: it may never return). May be NULL.
    void (*service)(void *ctx);
    uint32_t (*now_ms)(void *ctx);
    // The image buffer of an add, a Boot once or a fetch (ROM_WROM_MAX at least, PSRAM): *cap its size; NULL when there
    // is none now (add and fetch then answer "no memory"). Lent from the run's start to its end, across the loop's
    // passes; image_done (may be NULL) when it is over, whichever way (rom_host_cancel too).
    uint8_t *(*image)(void *ctx, uint32_t *cap);
    void (*image_done)(void *ctx);
    // image gave NULL for now only (may be NULL: never): the buffer is held by something that lets it go (the
    // combined board's trial: a firmware update or a quick boot store holds the stage it borrows). A job that needs it
    // then waits for it (ROM_HOST_IMAGE_WAIT_MS at most, asked again every second; "jobWait" in the `rom` object
    // meanwhile) instead of failing "no memory" at once (spec section 3).
    bool (*image_busy)(void *ctx);
    // The adapter update's record (adapter_update.h au_rec_t, AU_REC_BYTES): rec_read the page as stored (NULL: none),
    // rec_write a new one (rarely: a failure for good, or one cleared; page is the host's own static buffer, so it can
    // go straight to flash_safe_execute). Both may be NULL: nothing kept over a reboot.
    const uint8_t *(*rec_read)(void *ctx);
    bool (*rec_write)(void *ctx, const uint8_t page[AU_REC_BYTES]);
    // The adapter rescue over SWD (adapter_rescue.h), the board's step machine; all NULL on a board without SWD to its
    // adapters (the rescue job then answers so). A rescue is a run as a job is (the one slot): the job's (rom_jobs.h
    // `rescue`), or the automatic blank check's. rescue_begin for port (automatic: the blank check first, installed only
    // if blank): true when it runs (rescue_step from then on), false when it ended at once (*err). rescue_step: one
    // bounded step (adapter_rescue.h: a few KB of SWD at most, or one look at a ROM call under way); true when over (*err
    // NULL done, else why), else *wait_ms: when to step again (0: at once). rescue_cancel: given up (the core let go, the
    // pins released, the adapter reset). rescue_due: asked only while no run is under way -- true with *port when the
    // automatic blank check is due (adapter_rescue.h rescue_gate_step, on the watch's last look, rom_host_port_look).
    // While a rescue holds a port, the watch leaves it alone (its last look stands) and no folder page goes to it; the
    // board keeps its own users off it (romnet's pump).
    bool (*rescue_begin)(void *ctx, int port, bool automatic, const char **err);
    bool (*rescue_step)(void *ctx, const char **err, uint32_t *wait_ms);
    void (*rescue_cancel)(void *ctx);
    bool (*rescue_due)(void *ctx, int *port);
    // The first whole look at the adapters (after rom_host_boot_hello, which only says HELLO): false (the main board, as
    // on master) -- the first status takes it at once, waiting for it; true (the combined board, whose core1 carries the
    // floppy's network side) -- taken in steps like every later look, and no status carries the `rom` object until it
    // is whole (the web keeps the last one meanwhile; the look's end owes a status).
    bool first_look_in_steps;
    void *ctx;
    // romnet's pump as the board runs it (the main board's console, the combined board's rom_combo.c): its link
    // counters, the router's NAT, whether a session is open, for the status's diag object (rom_report.h rom_diag_net_t:
    // known false or NULL: no "rn"). Added last: a board that leaves it NULL reports no romnet figures.
    void (*net_diag)(void *ctx, rom_diag_net_t *out);
} rom_host_env_t;

// The requests through a rom_client (rom_client.h): the client and the token as they are at each request (*token).
typedef struct {
    rom_client_t *c;
    const char *const *token;
} rom_host_rc_t;
// Fills env's part, library, upload and req_ctx (= rc, which must outlive the host).
void rom_host_rc_env(rom_host_env_t *env, rom_host_rc_t *rc);

// Once, before anything else here (the env is copied): the adapter update's state, with the record read back (its
// failures that stand logged). Before rom_host_boot_hello.
void rom_host_init(const rom_host_env_t *env);

// Right at boot, before the radio: HELLO every powered adapter until each has answered and is no longer on trial (at
// most 5 s). An adapter that took a staged update at this power-on keeps it on its first HELLO answered (adapter
// fw_slot.h). A port with no 5 V sense (link_power_unsensed) is asked for the whole 5 s unless it answers: it can't
// tell "off" from "still booting". Also draws this boot's id (romBoot). Only HELLOs: the first whole look (HELLO and
// LIST of every port) comes after the radio (env->first_look_in_steps), so a slow adapter never holds the Wi-Fi up.
void rom_host_boot_hello(void);

// Between polls, before the status: a run's steps on the link (for ~10 ms: at least one; a page between a job's tries
// while it waits for the menu); with none running, the boot menu's fetch or the adapters' own firmware started, or the
// ROM: folder's pages. True when a status is owed (a run's end or progress, a change).
bool rom_host_between_polls(void);

// After the status and the board's own work: a run's step on the network (a download's slice, a copy back's POST): one,
// true (the caller skips the poll and goes round again); else Transfer over romnet's tick; true when it has work, after
// one step of it (and the watch, at most every 30 s meanwhile; a run's link steps instead while one runs). *owe_status
// |= a change, a run's end.
bool rom_host_instead_of_poll(bool *owe_status);

// The poll's parameters: romAck (the last job finished, 0 none; ROM_ACK_NONE while a run is under way or a result is
// unreported: no romAck, no romBoot on the poll), romBoot (this boot's id), Transfer's (NULL while off).
void rom_host_poll_params(uint32_t *rom_ack, uint32_t *rom_boot, const rom_poll_xfer_t **xfer);
uint32_t rom_host_ack(void);
// A job that can't be run or acked (no readable seq, or the one acked already), skipped without stopping the loop (the
// combined board, whose core1 carries the floppy's network side): the polls go on at their normal pace, without
// romAck for ROM_HOST_JOB_PACE_MS -- no job comes meanwhile, so a server that keeps sending it can't make the polls
// spin -- then with it again. (The main board's loop sleeps ROM_HOST_JOB_PACE_MS instead, as it always has.)
void rom_host_job_skip(void);

// A held poll: rom_host_hold_begin before it; rom_host_hold_hook from the transport's interrupted() hook, every ms
// while it waits, but never once any byte of the answer has arrived (the server may have marked a job in it sent):
// the watch when due, and true to end the hold (the adapters changed, the menu waits for a ROM or a page, Transfer
// should connect). A change found ends the hold at the NEXT call, so an answer that came in meanwhile is read first.
// rom_host_hold_end after the poll (interrupted: it ended by the hook): true when a status is owed.
void rom_host_hold_begin(void);
bool rom_host_hold_hook(void);
bool rom_host_hold_end(bool interrupted);

// A 200 poll body: the romJob lifted out (blanked, so flat lookups can't see its args) into job (rom_client.h
// rc_take_job); the main board's rc_poll does this itself. Then Transfer's cursors (xfer.v, req.v).
void rom_host_take_job(char *body, rc_job_t *job);
void rom_host_take_body(char *body);

// Starts a delivered job (job->seq > 0 and not rom_host_ack()), stepped from between_polls, instead_of_poll, the hold
// hook and rom_host_sleep; false (not started: it comes again) if a run is under way, which the poll's missing romAck
// makes impossible. At its end (rom_host_take_result true, once): its result kept for every status from then on, romAck
// set, the adapters as they are now; the caller reports a status until it is in, before polling again.
bool rom_host_run_job(const rc_job_t *job);
bool rom_host_take_result(void);
bool rom_host_job_busy(void);
// A job waiting for the image buffer (env->image_busy): a run, but one that holds nothing yet -- the firmware updater,
// which holds the stage it waits for, must not wait for it in turn (rom_combo.c combo_run_busy).
bool rom_host_job_waiting_memory(void);   // a run (job, fetch, staging) under way
// A re-pairing: the run under way given up (the link let go, the image buffer back, no result: its job isn't acked).
void rom_host_cancel(void);

// Sleeps ms, keeping the watch going (env->service every 50 ms), and a run's steps on the link and its timers. True if
// the adapters changed meanwhile, or a status is owed.
bool rom_host_sleep(uint32_t ms);

// The status report's "rom" object as the last look built it ("" none; the first call looks first): a status about to
// go. rom_host_status_sent once it is built into the report (counted as sent even if it fails: the retry comes after
// the next poll, not from the watch ending each hold). Its "diag" (rom_report.h rom_diag_t) is added here, as it is
// now: never part of what the watch compares. ROM_HOST_STATUS_JSON_MAX bytes at most, NUL included.
#define ROM_HOST_ROM_JSON_MAX    2816   // the object without diag (rom_report_json's worst case: test_report.c)
#define ROM_HOST_STATUS_JSON_MAX (ROM_HOST_ROM_JSON_MAX + ROM_DIAG_JSON_MAX)
const char *rom_host_status_json(void);
void rom_host_status_sent(void);
// The report built last was accepted by the server (2xx): a Boot once that waited for the image buffer starts only once
// a report without its "jobWait" has been (rom_host.c s_mem_go; round 2 item 4a). Only the combined board waits.
void rom_host_status_heard(void);
// The status report's upKey: the board key's first four hex digits (Transfer over romnet); NULL while off.
const char *rom_host_up_key(void);

// The watch's last look at a port (powered, HELLO's status and answer; the same core as the host's calls), or NULL
// for a port this board does not have. The combined board's automatic rescue reads it (adapter_rescue.h).
const rom_port_t *rom_host_port_look(int port);

// A console's (another core's) lines: the last look per port (powered, HELLO and LIST status, misses in a row), read
// under the link lock; and an adapter's update state ("" nothing to say).
void rom_host_ports_line(char *out, int cap);
void rom_host_adapter_fw_state(int port, char *out, size_t cap);

// The web app's romnet switch (net_setting.h, 2026-12-02): the poll's &romNetAck= (net_setting_ack), and a 200 body's
// "romNet":{"seq":N,"on":B,"port":"A"|"B"} lifted out and blanked by rom_host_take_body, applied when its seq is not the ack (the
// router follows at once: the main board's console pump, the combined board's combo_pump). The `rom` object's "net"
// reports the switch, the ack and whether the router runs.
uint32_t rom_host_net_ack(void);
// A 200 body's romNet alone (rom_host_take_body calls it): true when it changed the switch (a status is owed).
bool rom_host_take_net(char *body);
// A rescue's progress (the board's step machine says it as it goes, adapter_rescue.h progress): the `rom` object's
// adapterFwState for the port it holds reads "rescuing NN%" while it runs (the card shows it where an adapter update's
// "updating NN%" shows), a status owed every ROM_HOST_RESCUE_STEP percent. Ignored with no rescue under way.
#define ROM_HOST_RESCUE_STEP 25
void rom_host_rescue_progress(int pct);
// The last look (the combined board's OLED ROM page, built on the same core as the watch: no lock).
const rom_board_t *rom_host_board(void);
