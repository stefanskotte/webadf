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

// What the floppy lends the ROM host (main.c).
typedef struct {
    bool (*status_now)(void);              // a status report now (an adapter update's progress); true when it went
    void (*tick)(void);                    // core1's heartbeat (bt_hw_tick: core1_wd.h judges it)
    // The ROM image buffer (an add, a Boot once, a menu fetch): the firmware update's stage, lent while the updater is
    // idle or failed and quick boot holds none of it (spec section 3); NULL when not now. image_done gives it back.
    uint8_t *(*image)(uint32_t *cap);
    void (*image_done)(void);
} combo_board_t;

// core0, at boot (main.c, after PSRAM and the floppy's board_check, before core1): is this the board the build's link
// table is for (CMake WF_BOARD)? A rev D build: the PSRAM must be the 16 MB its sections are laid out for (false, with
// why, when it reads smaller: the caller halts, a trial is reverted), and rev D's straps must read (RUN_A/RUN_B's 10k
// pull-ups). A trial (PIM726) build: rev D's straps must NOT read (its pins are rev D's Amiga reset). On a wrong board
// the ROM link stays off (no port, no pin driven) and why says so; the floppy runs.
bool combo_board_check(char *why, size_t n);
const char *combo_board_name(void);   // "rev D", "rev B trial (PIM726)": the build's board

// core1, first thing (before the radio): the trial's link table (port A on the PIM726's spare pins), the link, the ROM
// host (its adapter-update record read back), and HELLO to every adapter (rom_host_boot_hello: at most 5 s).
void combo_init(const combo_board_t *b);

// Each entry into the poll loop (after dc_init, before the trial or the first poll): the ROM requests' client on the
// floppy's transport and server, the hooks into c's poll and status report (dc_set_rom), and Transfer over romnet
// (once: the floppy's board key and TCP line ring, both shared with PaulaNET's engine).
void combo_attach(device_client_t *c, const char *host, int port, const char *host_header, const char *const *token,
               const char *key_hex, uint8_t *tcp_ring);

// Between polls, before the status: the boot menu's fetch, the adapters' own firmware staged, the ROM: folder's pages.
// True when a status is owed.
bool combo_between_polls(void);
// Transfer over romnet's tick; true when it has work (one step done instead of the poll). *owe |= the watch's change.
bool combo_instead_of_poll(bool *owe);

// The poll's hold: combo_hold_begin before dc_step; combo_hold_hook from its interrupt (poll_wake_pending), true to end the
// hold; combo_hold_end after it (interrupted: the poll was cut short), true when a status is owed.
void combo_hold_begin(void);
bool combo_hold_hook(void);
bool combo_hold_end(bool interrupted);

// After a 200 poll: a romJob it carried. 1: one to run (combo_run_job, then a status until it is in, before the next
// poll); -1: one that can't be run or acked (no usable seq): combo_sleep(ROM_HOST_JOB_PACE_MS) before polling again;
// 0: none.
int combo_job_due(void);
#define COMBO_JOB_PACE_MS 5000   // rom_host.h ROM_HOST_JOB_PACE_MS (rom_combo.c checks)
void combo_run_job(void);
// Sleeps ms on core1 (the watch, the heartbeat and the pump kept going). True when the adapters changed meanwhile.
bool combo_sleep(uint32_t ms);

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
