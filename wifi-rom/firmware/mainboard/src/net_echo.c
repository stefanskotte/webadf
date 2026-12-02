// romnet's echo endpoint on the main board: see net_echo.h.
#include "net_echo.h"
#include "rom_psram.h"

#include <string.h>
#include "crc32.h"

void net_echo_reset(net_echo_t *e, int port) {
    memset(e, 0, sizeof *e);
    e->port = port;
}

size_t net_echo_request(net_echo_t *e, uint8_t *req) {
    while (e->down_fn && e->qn < NET_ECHO_Q) {   // (router mode: what waits for the Amiga, into the queue)
        uint8_t t = (uint8_t)((e->qh + e->qn) % NET_ECHO_Q);
        size_t l = e->down_fn(e->fn_ctx, e->q[t].d);
        if (!l || l > RN_MTU) break;
        e->q[t].len = (uint16_t)l;
        e->q[t].seq = e->next_dseq++;
        e->qn++;
    }
    size_t n = 0;
    req[n++] = RN_LINK_CMD;
    req[n++] = RN_LINK_POLL;
    req[n++] = e->uack;
    e->sent = e->qn && e->open && !e->ack_now;
    e->ack_now = false;
    uint16_t dl = e->sent ? e->q[e->qh].len : 0;
    req[n++] = (uint8_t)dl;
    req[n++] = (uint8_t)(dl >> 8);
    if (e->sent) {
        req[n++] = e->q[e->qh].seq;
        memcpy(req + n, e->q[e->qh].d, dl);
        n += dl;
        uint32_t c = crc32_update(0, req + 5, 1u + dl);
        for (int i = 0; i < 4; i++) req[n++] = (uint8_t)(c >> 8 * i);
    }
    req[n++] = (uint8_t)(e->qn - (e->sent ? 1 : 0));   // waiting: the frames held besides this one (the adapter says "soon")
    e->polls++;
    return n;
}

void net_echo_answer(net_echo_t *e, link_status_t s, const uint8_t *ans, size_t got) {
    if (s || got < 4) { e->errors++; return; }
    uint8_t f = ans[0];
    e->open = f & RN_NF_OPEN;
    if (e->sent && (f & RN_NF_DELIVERED)) { e->qh = (uint8_t)((e->qh + 1) % NET_ECHO_Q); e->qn--; e->downs++; }
    else if (e->sent && (f & RN_NF_REFUSED)) e->refused++;
    if (e->qn && !e->open && !e->down_fn) { e->dropped += e->qn; e->qn = 0; }   // (echoes) their session ended without them
    if (!(f & RN_NF_UP)) return;
    uint8_t useq = ans[1];
    uint32_t ulen = ans[2] | ans[3] << 8;
    if (ulen > RN_MTU || got != 4 + ulen + 4) { e->upbad++; return; }
    uint32_t c = crc32_update(crc32_update(0, &useq, 1), ans + 4, ulen);
    uint32_t want = ans[4 + ulen] | ans[5 + ulen] << 8 | ans[6 + ulen] << 16 | (uint32_t)ans[7 + ulen] << 24;
    if (c != want) { e->upbad++; return; }   // not acked: the adapter offers it again
    if (e->have_last && useq == e->last_useq && c == e->last_crc) { e->uack = (uint8_t)(useq + 1); e->dups++; return; }
    if (e->up_fn) {   // router mode: to the router
        if (!e->up_fn(e->fn_ctx, ans + 4, ulen)) return;   // no room: not acked
        e->uack = (uint8_t)(useq + 1);
        e->ack_now = true;
        e->have_last = true;
        e->last_useq = useq;
        e->last_crc = c;
        e->ups++;
        return;
    }
    if (e->qn == NET_ECHO_Q) return;          // no room: not acked (the adapter keeps it, the Amiga hears BUSY)
    e->uack = (uint8_t)(useq + 1);            // acked
    e->ack_now = true;
    e->have_last = true;
    e->last_useq = useq;
    e->last_crc = c;
    e->ups++;
    uint8_t t = (uint8_t)((e->qh + e->qn) % NET_ECHO_Q);
    memcpy(e->q[t].d, ans + 4, ulen);
    e->q[t].len = (uint16_t)ulen;
    e->q[t].seq = e->next_dseq++;
    e->qn++;
}

link_status_t net_echo_step(net_echo_t *e, ls_xfer_t x, void *ctx) {
    static ROM_PSRAM_COMBO("nereq") uint8_t req[NET_ECHO_REQ_MAX];   // (built, and read into, before each use)
    static ROM_PSRAM_COMBO("neans") uint8_t ans[NET_ECHO_ANS_MAX];
    size_t n = net_echo_request(e, req), got = 0;
    link_status_t s = x(ctx, req, n, ans, sizeof ans, &got);
    net_echo_answer(e, s, ans, got);
    return s;
}
