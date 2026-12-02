#pragma once
/*
 * The `rom` object of a status report (webadf src/lib/rom/state.ts), built from what the adapters on both ports
 * answered to HELLO and LIST. Pure: no link calls here (net_main.c gathers rom_board_t), so it runs on the host
 * (test/test_report.c).
 *
 * Per port: "unpowered" (no 5 V: the Amiga is off), "absent" (the Amiga is on, the other port is powered, this
 * one isn't: no adapter fitted where a pair needs one), "error" (powered but no usable answer, an old link
 * protocol, a wrong role, or a pair whose lists differ), "ok". A 16-bit board reports its one adapter (or one
 * "unpowered" when the Amiga is off); a 32-bit board (an adapter with a hi/lo role answered, or did last time)
 * reports both ports. On a pair both adapters hold the same images: one list is reported, `free` is the smaller.
 *
 * adapterFw (each slot's firmware version) and adapterFwState (its update: rom_board_t.fw_state) run parallel to
 * adapters, null where there is nothing to say; each key is left out when no slot has anything.
 *
 * Images the web can't name (sizes other than 256/512 KB: state.ts would refuse the whole object) are left out,
 * and the indices follow. An image the adapter will delete at the next reset (a once image: Boot once) carries "o":1;
 * a kept one carries nothing more.
 */
#include <stdbool.h>
#include <stdint.h>
#include "adapter_link.h"

typedef struct {
    bool powered;              // the port's 5 V is there (link_powered)
    link_status_t hello_st;    // LINK_OK: hello holds the answer
    link_hello_t hello;
    link_status_t list_st;     // LINK_OK: list holds the answer
    link_list_t list;
    bool fresh;                // the watch: hello is this round's answer (false: an earlier one standing in, or none)
} rom_port_t;

// Each port's adapter firmware update state (adapter_update.h au_state_text: "current", "due", "updating NN%",
// "staged <version>", "failed: <why>", "needs SWD install"), "" when there is nothing to say.
#define ROM_FW_STATE_MAX 56

typedef struct {
    rom_port_t port[LINK_PORTS];
    int last_bus;   // 16 or 32 as last seen from the adapters' roles, 0 unknown: the bus while none answers
    char fw_state[LINK_PORTS][ROM_FW_STATE_MAX];   // reported as adapterFwState (rom_report_json), per slot
} rom_board_t;

// A finished job's result (the status's `job`). index < 0 reports null.
typedef struct {
    uint32_t seq;
    bool ok;
    char error[64];   // when !ok; "" reads as null
    int index;
} rc_job_result_t;

// The index among the reported images (sizes the web can't name left out) of adapter-list index i; -1 for none.
int rom_reported_index(const link_list_t *l, int i);

// The watch's question: does a port whose last answers were `last` need a LIST again, now that HELLO answered h?
// Yes if there is no good list yet, or h differs in anything that goes with a change of the list (count, current,
// selected, serving crc, free, protocol, role). LIST walks the adapter's store (hundreds of ms on real flash);
// HELLO is ~1 ms.
bool rom_list_needed(const rom_port_t *last, const link_hello_t *h);

// 16 or 32, by the roles of the adapters that answered (else last_bus, else 16).
int rom_board_bus(const rom_board_t *b);

// The poll's path: /api/device/poll?since=<since>&romAck=<rom_ack>&romBoot=<boot as 8 lowercase hex>. The boot id is
// random per boot (net_main.c): the server sends a restart it marked sent again only to the boot it went to, so one
// the watch cut off half-read is not lost, and a rebooted board never restarts the Amiga twice. Returns its length,
// -1 if it doesn't fit in cap.
// x (NULL: none): Transfer over romnet (romnet spec phase 5), the floppy's parameters in the floppy's order
// (device_client.c): &xferAck=<ack>&rx=<c|r|u|->, then with requests &reqAck=<ack>, and while Transfer is connected
// at protocol 2+ &rxv=<proto>&browse=<0|1>&write=<0|1>. The server's /api/device/poll is the floppy's: these make it
// send `xfer` and `req` to this board as it does to a floppy.
typedef struct {
    uint32_t xfer_ack;   // as_acked_version
    char rx;             // as_rx: 'c' connected, 'r' refused, 'u' unreachable, '-' unknown/off
    bool req_on;         // as_req_capable
    uint32_t req_ack;    // as_req_acked
    unsigned proto;      // as_rx_proto (0: not connected, or protocol 1)
    bool browse, write;  // as_browse, as_write
    bool standby;        // standing by (xfer.standby): echoed as &xferStandby=0|1, so a change is news to the server
} rom_poll_xfer_t;
#define ROM_POLL_PATH_MAX 192   // the worst: 68 + &xferAck=4294967295&rx=u (25) + &xferStandby=1 (14) + &reqAck=4294967295 (18) + &rxv=255&browse=1&write=1 (25) = 150
// rom_ack ROM_ACK_NONE: neither romAck nor romBoot (a job is under way, rom_host.h: the server sends a poll without
// romAck no job and is not woken by one; the job's own ack follows its result as ever).
#define ROM_ACK_NONE 0xFFFFFFFFu
int rom_poll_path(char *out, int cap, uint32_t since, uint32_t rom_ack, uint32_t boot, const rom_poll_xfer_t *x);

// Writes the `rom` object (JSON, NUL-terminated) to out; res NULL: "job":null. Returns its length, -1 if it
// doesn't fit in cap.
int rom_report_json(char *out, int cap, const rom_board_t *b, uint32_t job_ack, const rc_job_result_t *res);
