#ifndef ROM_COMBO_H
#define ROM_COMBO_H
// The combined board: the WiFiFloppy firmware with the wifirom main board's ROM host in it (WF_ROM_HOST builds only;
// spec docs/superpowers/specs/2026-12-02-combined-board-design.md). This file is the floppy's side of the seam: it
// drives wifi-rom/firmware/mainboard/src/rom_host.h at the points of core1's poll loop that net_main.c's poll_loop
// (the main board's) drives it at, and owns what the main board's net_main.c owns there -- the board's link table,
// the ROM requests' client, the buffers the poll and the status report grow by, romnet's link pump, the flash records.
//
// Every call is core1's (the floppy's network core). core0, the floppy's timing core, runs none of it: no ROM code,
// no ROM interrupt there (spec section 4).
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "amiga_send.h"
#include "device_client.h"
#include "display.h"

// What the floppy lends the ROM host (main.c).
typedef struct {
    bool (*status_now)(void);              // (not used: a run's progress is a status owed to the loop, combo_between_polls)
    void (*tick)(void);                    // core1's heartbeat (bt_hw_tick: core1_wd.h judges it), from the ROM host's waits
    // The ROM image buffer (an add, a Boot once, a menu fetch): the firmware update's stage, lent while the updater is
    // idle or failed and quick boot holds none of it (spec section 3); NULL when not now. Kept from the run's start to
    // its end, across the loop's passes (the updater and a quick boot store wait for it meanwhile); image_done gives it
    // back, whichever way the run ends (a re-pairing too).
    uint8_t *(*image)(uint32_t *cap);
    void (*image_done)(void);
    // image gave NULL for now only: a firmware update or a quick boot store holds the stage and will let it go (a ROM
    // job then waits for it: rom_host.h env->image_busy). NULL: never.
    bool (*image_busy)(void);
} combo_board_t;

// core0, at boot (main.c, after PSRAM and the floppy's board_check, before core1): is this the board the build's link
// table is for (CMake WF_BOARD)? A rev D build: the PSRAM must be the 16 MB its sections are laid out for (false, with
// why, when it reads smaller: the caller halts, a trial is reverted), and rev D's strap must read (RUN_B GP37's 10k
// pull-up). A trial (PIM726) build: rev D's strap must NOT read (its pins are rev D's Amiga reset). On a wrong board
// the ROM link stays off (no port, no pin driven) and why says so; the floppy runs.
bool combo_board_check(char *why, size_t n);
const char *combo_board_name(void);   // "rev D", "rev B trial (PIM726)": the build's board
// The board as found (rev D's strap read, or not): "revd" or "pim726", sent as the status's "board" (the server offers
// each board its own image: firmware lines combo and combo-revd).
const char *combo_board_hw(void);

// core1, first thing (before the radio): the trial's link table (port A on the PIM726's spare pins), the link, the ROM
// host (its adapter-update record read back), and HELLO to every adapter (rom_host_boot_hello: at most 5 s).
void combo_init(const combo_board_t *b);

// Each entry into the poll loop (after dc_init, before the trial or the first poll): the ROM requests' client on the
// floppy's transport and server, the hooks into c's poll and status report (dc_set_rom), and Transfer over romnet
// (once: the floppy's board key and TCP line ring, both shared with PaulaNET's engine).
void combo_attach(device_client_t *c, const char *host, int port, const char *host_header, const char *const *token,
               const char *key_hex, uint8_t *tcp_ring);

// Between polls, before the status: a run's steps on the link (rom_host.h: a job, the boot menu's fetch, an adapter's
// firmware, each a step machine), or one started; the ROM: folder's pages. True when a status is owed.
bool combo_between_polls(void);
// A job's run ended: its result is to be reported before the next poll (true once).
bool combo_take_result(void);
// The poll's romAck held back (ROM_ACK_NONE) while a job's result taken by combo_take_result has not gone out in a
// status that succeeded: a poll between the status's retries must never ack (settle) the job without its result.
void combo_hold_ack(bool held);
// A run is under way (the firmware updater waits for its end: a reboot mid-run would lose it).
bool combo_run_busy(void);
// The loop's own waits (a server outage's backoff): the run's steps on the link and its timers, one pass. True when a
// status is owed.
bool combo_run_idle(void);
// A run's network step (a download's slice), or Transfer over romnet's tick; true when either had work (one step done
// instead of the poll). *owe |= the watch's change, a run's end.
bool combo_instead_of_poll(bool *owe);

// The poll's hold: combo_hold_begin before dc_step; combo_hold_hook from its interrupt (poll_wake_pending), true to end the
// hold; combo_hold_end after it (interrupted: the poll was cut short), true when a status is owed.
void combo_hold_begin(void);
bool combo_hold_hook(void);
bool combo_hold_end(bool interrupted);

// After a 200 poll: a romJob it carried. 1: one to run (combo_run_job starts it; stepped from the calls above, the polls
// going on without romAck; at its end combo_take_result, then a status until it is in, before the next poll); -1: one
// that can't be run or acked (no usable seq, or acked already): combo_job_skip; 0: none.
int combo_job_due(void);
void combo_run_job(void);
// A job combo_job_due answered -1 for: skipped, the loop going on at its pace, the polls without romAck for
// ROM_HOST_JOB_PACE_MS (rom_host.h rom_host_job_skip). Core1 never sleeps for it.
void combo_job_skip(void);

// Transfer: one Amiga, two engines (spec section 5, Ruling 6). romnet's serves while its link is up (the router on and
// the Amiga's driver heard within 10 s), PaulaNET's otherwise; the one leaving lets go of the socket before the other
// takes it. combo_paulanet_standby: PaulaNET's engine stands by (OR the server's xfer.standby into it); combo_poll_xfer: when
// romnet's serves, its Transfer parameters replace PaulaNET's on the poll (dc_set_send, dc_set_req).
bool combo_paulanet_standby(const amiga_send_t *paulanet);
void combo_poll_xfer(device_client_t *c);

// romnet's link pump (the main board runs it on its console core): one NET POLL. may_enable: the saved `net` setting
// may be acted on now (the router turned on; a HELLO, so only from the loop's top, not from a wait).
void combo_pump(bool may_enable);

// The ROM side's flash records: the adapter-update record (rom_host's, deferred to here) and romnet's on/off setting
// (net_setting_service). CORE0 ONLY, from its loop, under core0's own store rule (drive_store_idle, as the DF1 record
// and the board key; review 2026-12-02 LOW 5: core1 cannot know the drive stays idle between its check and the
// lockout). At most ONE flash write per call (core0's one lockout per pass): the update record first, romnet's setting
// on a later call. Returns true when it wrote (a lockout ran, so the pass's other writers wait); *ok false when that
// write failed (the caller waits before the next try).
bool combo_flash_service(bool *ok);

#endif

// The OLED's ROM page (display.h disp_rom_t, 2026-12-02): core1 builds it from the ROM host's last look at most every
// COMBO_DISP_MS (from combo_pump's calls); core0 copies the newest whole one. False: none built yet, or torn (ask again
// next pass: a display skips a frame).
#define COMBO_DISP_MS 500
bool combo_disp_rom(disp_rom_t *out);
