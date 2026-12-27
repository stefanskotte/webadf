// See net_join.h. The loop is the SDK's join loop (pico-sdk 2.3.0,
// cyw43_arch_wifi_connect_bssid_until) -- same async join, same re-issue
// while no network matches, same poll and wait -- plus what it saw, the
// leading drop, and the rule that "up" counts only after this attempt's own
// join was seen in progress.
#include "net_join.h"

static const uint16_t DHCP_REPEAT_MS[] = { 100, 300, 700 };
#define DHCP_REPEATS ((int)(sizeof DHCP_REPEAT_MS / sizeof DHCP_REPEAT_MS[0]))

int net_join_dhcp_repeats(uint32_t since_link_ms) {
    int n = 0;
    while (n < DHCP_REPEATS && since_link_ms >= DHCP_REPEAT_MS[n]) n++;
    return n;
}

uint32_t net_join_dhcp_next(int count) {
    return count >= 0 && count < DHCP_REPEATS ? DHCP_REPEAT_MS[count] : UINT32_MAX;
}

static void drop_if_held(const net_join_ops_t *ops) {
    if (ops->held(ops->ctx)) ops->drop(ops->ctx);
}

static net_join_t finish(const net_join_ops_t *ops, net_join_t r) {
    if (r == NET_JOIN_OK) return r;
    // The next attempt starts from nothing: what is held is dropped (drop waits for its own DISASSOC), and a
    // disassociation the driver already has on its way is let land (settle) -- never left to hit the next join.
    if (ops->held(ops->ctx)) ops->drop(ops->ctx);
    else if (ops->settle) ops->settle(ops->ctx);
    return r;
}

net_join_t net_join_run(const net_join_ops_t *ops) {
    drop_if_held(ops);
    if (ops->join(ops->ctx)) return finish(ops, NET_JOIN_ERROR);

    bool saw_nonet = false;
    bool saw_progress = false;   // JOIN or NOIP read during THIS attempt
    net_link_t last = NET_LINK_DOWN;
    bool graced = false;         // the DHCP grace (ops->grace) was given
    for (;;) {
        net_link_t s = ops->status(ops->ctx);
        if (s == NET_LINK_UP && saw_progress) return NET_JOIN_OK;
        const net_hint_t h = ops->hint && s != NET_LINK_NOIP ? ops->hint(ops->ctx) : NET_HINT_NONE;
        // DOWN with nothing held, after this join was under way: thrown out, and the DISASSOC has landed already.
        const bool out = h != NET_HINT_NONE && s == NET_LINK_DOWN && saw_progress && !ops->held(ops->ctx);
        if (h != NET_HINT_NONE && (out || h == NET_HINT_LATE || s == NET_LINK_NONET || s == NET_LINK_FAIL ||
                                   s == NET_LINK_BADAUTH)) {
            // Not on the remembered channel, or not to be had there: the full search, as if this were the start.
            // No network matched, or thrown out: nothing to undo, the next join goes out at once -- a leave now would
            // send its own DISASSOC into it. Refused: the DISASSOC on its way is let land. Held, or still under way
            // (LATE): dropped, which waits for its DISASSOC.
            ops->unhint(ops->ctx);
            if (s != NET_LINK_NONET && !out) {
                if (ops->held(ops->ctx) || s == NET_LINK_JOIN || s == NET_LINK_UP) ops->drop(ops->ctx);
                else if (ops->settle) ops->settle(ops->ctx);
            }
            saw_progress = false;
            last = NET_LINK_DOWN;
            if (ops->join(ops->ctx)) return finish(ops, NET_JOIN_ERROR);
            continue;
        }
        if (s == NET_LINK_BADAUTH) return finish(ops, NET_JOIN_BAD_AUTH);
        if (s == NET_LINK_FAIL)    return finish(ops, NET_JOIN_FAILED);
        if (s == NET_LINK_NONET) {
            // As the SDK: no network yet, keep trying (a router may still be booting).
            saw_nonet = true;
            s = NET_LINK_JOIN;
            if (ops->join(ops->ctx)) return finish(ops, NET_JOIN_ERROR);
        }
        if (s == NET_LINK_JOIN || s == NET_LINK_NOIP) saw_progress = true;
        // A stale UP (never preceded by this attempt's own progress) is not
        // remembered as a state: it says nothing about this network.
        if (s != NET_LINK_UP) last = s;
        if (ops->time_up(ops->ctx)) {
            // Associated, the address on its way: once, more time rather than a drop that restarts DHCP.
            if (s == NET_LINK_NOIP && saw_progress && !graced && ops->grace && ops->grace(ops->ctx)) {
                graced = true;
                continue;
            }
            break;
        }
        ops->wait(ops->ctx);
    }
    if (last == NET_LINK_NOIP) return finish(ops, NET_JOIN_NO_ADDRESS);
    if (saw_nonet) return finish(ops, NET_JOIN_NOT_FOUND);
    return finish(ops, NET_JOIN_TIMEOUT);
}
