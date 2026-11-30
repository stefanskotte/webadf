#pragma once
/*
 * romnet phase 3's far end, for now (the router is phase 4): the main board returns every UP frame the Amiga sends as a
 * DOWN frame, through the adapter's NET POLL (adapter romnet_proto.h), so the transport can be benched end to end.
 * `rom netecho on|off|stats` (rom_console.c) runs it; net_echo_step is one exchange, over any exchange function (the
 * link's, or a host test's). Pure.
 *   - An UP frame is taken once: its sequence number must be the one wanted (uack); one seen again (the driver sent it
 *     again, its answer lost) is acked, not echoed twice; one whose CRC fails isn't acked (the adapter offers it again).
 *   - The echo goes in the next POLL while a session is open, and again until the adapter says it was delivered (a
 *     refusal: no session, the Amiga's check failed). A new UP frame isn't taken (acked) while an echo waits.
 */
#include <stdbool.h>
#include <stdint.h>
#include "link_status.h"
#include "link_stream.h"
#include "romnet_proto.h"

typedef struct {
    bool on;
    int port;
    uint8_t uack;                 // the next UP sequence number wanted
    bool open;                    // the last answer said a session is open
    bool have_down;               // an echo waiting to be delivered
    uint8_t dseq, next_dseq;
    uint16_t dlen;
    uint8_t d[RN_MTU];
    uint32_t polls, ups, dups, upbad, downs, refused, errors;
} net_echo_t;

void net_echo_reset(net_echo_t *e, int port);
// One NET POLL: the ack, the echo if one waits and a session is open; then what came back. The status of the exchange.
link_status_t net_echo_step(net_echo_t *e, ls_xfer_t x, void *ctx);
