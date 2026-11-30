#pragma once
/*
 * romnet phase 3's far end, for now (the router is phase 4): the main board returns every UP frame the Amiga sends as a
 * DOWN frame, through the adapter's NET POLL (adapter romnet_proto.h), so the transport can be benched end to end.
 * `rom netecho on|off|stats` (rom_console.c) runs it. Pure: net_echo_request builds a POLL, net_echo_answer takes what
 * came back (apart, so a host test can drive the adapter's deferred answers); net_echo_step does both over an exchange.
 *   - Every UP frame is acked at once (uack = its seq + 1), whatever else waits: the adapter never holds one for us.
 *     A frame is taken once: the same seq and CRC again (its ack lost) is a repeat. Any other seq is new, so a driver
 *     that starts over at 0 (romnettest run again), or a main board started late, is in step from its first frame.
 *   - Its echo joins a queue (NET_ECHO_Q deep: phase 3b's sessions carry many frames, UP and DOWN interleaved): the
 *     head goes in each POLL while the session is open, until the adapter says it was delivered. Echoes a session ended
 *     without (the Amiga gone, its check failed) are dropped, counted: an echo belongs to its session. With the queue
 *     full an UP isn't acked: the adapter keeps it and tells the Amiga BUSY until there is room.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "link_status.h"
#include "link_stream.h"
#include "romnet_proto.h"

#define NET_ECHO_REQ_MAX (1 + 4 + 1 + RN_MTU + 4 + 1)
#define NET_ECHO_ANS_MAX (4 + RN_MTU + 4)
#define NET_ECHO_Q 8

/*
 * ROUTER MODE (romnet phase 4): with up_fn set, an UP frame goes to up_fn instead of becoming an echo (false: no room,
 * not acked, offered again), and down_fn fills the DOWN queue (0: nothing waits). The queue then outlives sessions: a
 * datagram for the Amiga belongs to no session, so a session's end drops nothing.
 */
typedef bool (*net_up_fn)(void *ctx, const uint8_t *d, size_t n);
typedef size_t (*net_down_fn)(void *ctx, uint8_t *d);   // d: RN_MTU bytes

typedef struct {
    bool on;
    net_up_fn up_fn;
    net_down_fn down_fn;
    void *fn_ctx;
    int port;
    uint8_t uack;                 // what the next POLL acks
    bool open;                    // the last answer said a session is open
    bool sent;                    // the POLL out now carries the queue's head
    bool ack_now;                 // an UP was just taken: the next POLL acks it alone, at once (the adapter's send
                                  // buffer is free for the Amiga's next UP ~1 ms sooner than behind a 576-byte echo)
    bool have_last;               // the last UP taken: its seq and CRC (a repeat is recognised by both)
    uint8_t last_useq;
    uint32_t last_crc;
    uint8_t next_dseq;
    struct { uint8_t seq; uint16_t len; uint8_t d[RN_MTU]; } q[NET_ECHO_Q];   // echoes waiting, oldest at qh
    uint8_t qh, qn;
    uint32_t polls, ups, dups, upbad, downs, refused, dropped, errors;
} net_echo_t;

void net_echo_reset(net_echo_t *e, int port);
// The next NET POLL into req (NET_ECHO_REQ_MAX bytes): its length.
size_t net_echo_request(net_echo_t *e, uint8_t *req);
// Its answer: status s, payload ans[0..got).
void net_echo_answer(net_echo_t *e, link_status_t s, const uint8_t *ans, size_t got);
// Both, over x. The exchange's status.
link_status_t net_echo_step(net_echo_t *e, ls_xfer_t x, void *ctx);
