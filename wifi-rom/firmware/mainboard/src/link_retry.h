#pragma once
/*
 * What to do when the adapter answers BUSY (status 7), apart from the SPI side (adapter_link.c) so the host tests can
 * run it against a fake adapter (test/test_link_retry.c). Pure.
 *
 * The adapter is BUSY for two reasons (adapter link.c): it is compacting its store to make room for an upload (ask
 * again at once; a step can take seconds, the answer's own wait covers it), or the banner, the start-up check or the
 * boot menu is in the table (HELLO's phase is not 0) and nothing may change the store or the table under it. The
 * menu can stay open for as long as the person likes (its countdown can be off), and the job runs on core0 (no poll,
 * no status, no reboot service meanwhile): a command waits for it, one second at a time, only LINK_BUSY_WAIT_MS, then
 * gives up with LINK_E_BUSY_MENU. A piece in the middle of an upload (WRITE_DATA, WRITE_END) waits LINK_BUSY_UPLOAD_MS: giving
 * up there throws away the upload's work.
 */
#include <stdbool.h>
#include <stdint.h>
#include "adapter_link.h"

#define LINK_BUSY_TRIES   30        // BUSY answers in a row at phase 0 (compacting), as WRITE_BEGIN always had
#define LINK_BUSY_POLL_MS 1000      // between tries while the menu or banner holds the adapter
#define LINK_BUSY_WAIT_MS   15000u   // the longest wait for the banner or menu, a command that starts something
#define LINK_BUSY_UPLOAD_MS 300000u  // ... for the piece of an upload already under way (5 min)

typedef struct {
    link_status_t (*attempt)(void *ctx);          // one try of the command
    bool (*held_by_menu)(void *ctx);              // HELLO says phase != 0 now (false if HELLO fails)
    void (*sleep_ms)(void *ctx, uint32_t ms);
    void (*waiting)(void *ctx, uint32_t waited_ms);   // may be NULL: told before each sleep, how long so far
    uint32_t max_wait_ms;                         // LINK_BUSY_WAIT_MS or LINK_BUSY_UPLOAD_MS
    void *ctx;
} link_retry_t;

// The same policy one answer at a time, for a caller that must not sleep (the step machines: rom_jobs.c, adapter_update.c,
// whose waits are timers its loop comes back to). b starts zeroed for each command; after a BUSY answer the caller asks
// HELLO (LINK_HELD_MENU: its phase is not 0; LINK_HELD_SESSION: HELLO itself answered BUSY, a romnet session open, which
// answers every other command BUSY for its few ms: adapter link.c) and link_busy_next says what next: LINK_OK with
// *wait_ms to try the command again after (0: at once), or the final status (LINK_E_BUSY_MENU, LINK_E_BUSY).
// A session is waited out LINK_BUSY_SESSION_MS at a time, uncounted, LINK_BUSY_SESSION_MAX_MS in all (the adapter
// ends one within RN_SESSION_MAX_US); past that it counts as a plain BUSY.
#define LINK_BUSY_SESSION_MS     2u
#define LINK_BUSY_SESSION_MAX_MS 2000u
typedef enum { LINK_HELD_NO, LINK_HELD_MENU, LINK_HELD_SESSION } link_held_t;
typedef struct {
    uint32_t waited;    // ms waited for the banner or the menu so far
    uint32_t session;   // ms waited for romnet sessions so far
    int plain;          // BUSY answers at phase 0 so far
} link_busy_t;
link_status_t link_busy_next(link_busy_t *b, link_held_t held, uint32_t max_wait_ms, uint32_t *wait_ms);

// Runs attempt until it answers anything but BUSY. Returns that; LINK_E_BUSY_MENU if the banner or menu (HELLO
// phase != 0) was still up when the wait ran out; LINK_E_BUSY if it kept answering BUSY with phase 0 (compacting that
// doesn't end) or HELLO didn't answer.
link_status_t link_retry_busy(const link_retry_t *r);

// The waits for one frame of an add or boot upload (adapter_link.c send_waiting, around link_frames.h's
// link_upload_frames): WRITE_BEGIN (0x10) may compact first, LINK_WAIT_WRITE_BEGIN per try, and waits for the menu
// LINK_BUSY_WAIT_MS (nothing is lost yet); WRITE_DATA and WRITE_END wait LINK_WAIT_LONG per try and LINK_BUSY_UPLOAD_MS
// for the menu (the upload is under way). (The boot menu's fetch never waits: link_upload_fetch.) The adapter's own
// firmware (link_fw_call) the same way: FW_BEGIN (0x13) LINK_WAIT_LONG per try (no compaction) and LINK_BUSY_WAIT_MS for
// the menu; FW_DATA, FW_END and FW_BOOT as WRITE_DATA; FW_INFO (0x17) as FW_BEGIN (the caller caps both).
void link_upload_waits(uint8_t cmd, uint32_t *ready_ms, uint32_t *max_wait_ms);

// One exchange with an adapter that may hold an UP for a NET POLL (bench 6af5bcd8: an adapter from before c71534f7's fix
// answers every other command BUSY while it holds one, and with the router off nothing POLLs, while the Amiga's driver
// sends a new one every ~100 ms: the watch, the adapter's firmware upload and the console all starved). A BUSY to anything
// but NET: drain (a NET POLL takes the UP and lets it go, dropped), then the command once more. The rest of the BUSY
// handling (the menu, compacting) is link_retry_busy's, around this.
link_status_t link_call_drained(link_status_t (*attempt)(void *ctx), void (*drain)(void *ctx), void *ctx, bool is_net);
