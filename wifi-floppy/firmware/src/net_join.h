#ifndef NET_JOIN_H
#define NET_JOIN_H
// One join attempt's decisions, apart from the radio (review of
// feat/wifi-networks, I1). net_radio_cyw43.c supplies the operations below;
// test/test_net_join.c supplies a fake that models the driver's link states,
// including the case this file exists for:
//
// The driver's link status reads "up" whenever the station netif has its UP
// and LINK_UP flags and a non-zero address -- and starting a new join clears
// neither. So an attempt on network A that timed out after it had already
// associated (its DHCP lease landing after the 15 s), followed by an attempt
// on B, read "up" on B's very first status check: B was recorded as joined,
// although the board was still on A. In the portal a wrong password could
// "verify" the same way.
//
// So, every attempt:
//   1. starts by dropping whatever the station holds (`drop`: disassociate,
//      mark the link down, forget the address and restart DHCP) -- but ONLY
//      if it holds something (`held`). Bench 2026-11-15 (1.25.0 TEST, seq
//      134): dropping a station that held nothing broke the very first join
//      after power-on, three rounds running; see net_radio_cyw43.c's j_held.
//      With nothing held, an attempt is exactly the SDK's join (pico-sdk
//      cyw43_arch_wifi_connect_async + polling), as 1.24.2 did it, and
//   2. accepts "up" only after this attempt has itself seen the join in
//      progress (JOIN or NOIP) -- a stale "up" can never be the answer, even
//      if a drop did not take effect, and
//   3. drops again on every result but success (if anything is held), so
//      the next attempt -- on another network, or the same one -- starts
//      from nothing.
//
// Pure C, no SDK include (test/run.sh's radio rule: only net_radio_cyw43.c
// names the chip).
#include <stdbool.h>
#include <stdint.h>
#include "net_radio.h"   // net_join_t

// The link states, as the driver reports them (net_radio_cyw43.c maps its own).
typedef enum {
    NET_LINK_DOWN,
    NET_LINK_JOIN,     // joining, or associated at the 802.11 level
    NET_LINK_NOIP,     // associated, no address yet
    NET_LINK_UP,       // associated with an address
    NET_LINK_FAIL,
    NET_LINK_NONET,    // the join scan matched no network
    NET_LINK_BADAUTH,
} net_link_t;

typedef enum { NET_HINT_NONE, NET_HINT_ON, NET_HINT_LATE } net_hint_t;

typedef struct {
    void       *ctx;
    net_link_t (*status)(void *ctx);
    int        (*join)(void *ctx);       // start the join; 0 = started
    bool       (*held)(void *ctx);       // associated (at 802.11 or link level) or an address: see 1. above
    void       (*drop)(void *ctx);       // see 1. above; called when held(), and to give up a LATE hinted join
    bool       (*time_up)(void *ctx);    // the attempt's deadline has passed
    void       (*wait)(void *ctx);       // service the driver, wait for work (bounded by the deadline)
    // After a failed attempt that holds nothing: if the driver still has a disassociation on its way (a wrong
    // password: the AP's deauth makes the driver send SET_DISASSOC on its next poll), wait -- bounded -- for its
    // EV_DISASSOC to land. Landing during the NEXT attempt it would zero that join's state: the bench's 1.25.0
    // failure, reached this time by the online page's "check, then go back" (review of 3bf330b2, I2). NULL: none.
    void       (*settle)(void *ctx);
    // The window has ended with the link up and no address yet (NOIP): DHCP is under way, merely slow (issue #20:
    // a router whose DHCP answered ~25 s after power-on). Called at most once per attempt; true when it moved the
    // deadline on (net_radio_cyw43.c: NET_JOIN_DHCP_GRACE_MS more) and the attempt keeps waiting -- without a drop,
    // so the DHCP client's DISCOVERs so far still count. False (or NULL): NO_ADDRESS now, as before.
    bool       (*grace)(void *ctx);
    // The channel hint (operator 2026-12-27): an attempt may start by looking on one channel only, where the network
    // was last time. `hint` says whether the present join is such a one, and LATE once it has had its time without the
    // link coming up. Whatever else ends it -- no network there (~0.05 s), a refusal, LATE -- `unhint` turns the hint
    // off and the same attempt goes on with the full search, its reasons for failing unmixed with the hint's. NULL: none.
    net_hint_t (*hint)(void *ctx);
    void       (*unhint)(void *ctx);
} net_join_ops_t;

// How much longer an attempt waits for its address once the window ends with the link up (`grace`).
#define NET_JOIN_DHCP_GRACE_MS 15000u

net_join_t net_join_run(const net_join_ops_t *ops);

// Repeats of the first DHCP request (bench 2026-12-27). The driver reports the link up a moment before the router
// passes our frames, so the DISCOVER lwIP sends right then is usually lost (7 of 8 starts), and lwIP asks again only
// ~1.8 s later. So the request is repeated early, at these times after the link came up, while there is no answer:
// same transaction id, so a slow router's answer to ANY of them counts. After the last one lwIP's own retries go on.
// How many repeats are due by `since_link_ms`. The caller sends ONE when this exceeds the count it holds, then holds
// this: a caller that comes late sends one request, never a burst.
int net_join_dhcp_repeats(uint32_t since_link_ms);
// When the next one is due, in ms after link up, holding `count`; UINT32_MAX when none is left.
uint32_t net_join_dhcp_next(int count);

#endif
