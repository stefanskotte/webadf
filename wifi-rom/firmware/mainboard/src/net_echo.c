// romnet's echo endpoint on the main board: see net_echo.h.
#include "net_echo.h"

#include <string.h>
#include "crc32.h"

void net_echo_reset(net_echo_t *e, int port) {
    memset(e, 0, sizeof *e);
    e->port = port;
}

size_t net_echo_request(net_echo_t *e, uint8_t *req) {
    size_t n = 0;
    req[n++] = RN_LINK_CMD;
    req[n++] = RN_LINK_POLL;
    req[n++] = e->uack;
    e->sent = e->have_down && e->open;
    uint16_t dl = e->sent ? e->dlen : 0;
    req[n++] = (uint8_t)dl;
    req[n++] = (uint8_t)(dl >> 8);
    if (e->sent) {
        req[n++] = e->dseq;
        memcpy(req + n, e->d, dl);
        n += dl;
        uint32_t c = crc32_update(0, req + 5, 1u + dl);
        for (int i = 0; i < 4; i++) req[n++] = (uint8_t)(c >> 8 * i);
    }
    e->polls++;
    return n;
}

void net_echo_answer(net_echo_t *e, link_status_t s, const uint8_t *ans, size_t got) {
    if (s || got < 4) { e->errors++; return; }
    uint8_t f = ans[0];
    e->open = f & RN_NF_OPEN;
    if (e->sent && (f & RN_NF_DELIVERED)) { e->have_down = false; e->downs++; }
    else if (e->sent && (f & RN_NF_REFUSED)) e->refused++;
    if (e->have_down && !e->open) { e->have_down = false; e->dropped++; }   // its session ended without it
    if (!(f & RN_NF_UP)) return;
    uint8_t useq = ans[1];
    uint32_t ulen = ans[2] | ans[3] << 8;
    if (ulen > RN_MTU || got != 4 + ulen + 4) { e->upbad++; return; }
    uint32_t c = crc32_update(crc32_update(0, &useq, 1), ans + 4, ulen);
    uint32_t want = ans[4 + ulen] | ans[5 + ulen] << 8 | ans[6 + ulen] << 16 | (uint32_t)ans[7 + ulen] << 24;
    if (c != want) { e->upbad++; return; }   // not acked: the adapter offers it again
    e->uack = (uint8_t)(useq + 1);            // acked, whatever else waits
    if (e->have_last && useq == e->last_useq && c == e->last_crc) { e->dups++; return; }   // a repeat
    if (e->have_down) e->dropped++;           // (an older echo still waiting: this one's session wants this one)
    e->have_last = true;
    e->last_useq = useq;
    e->last_crc = c;
    e->ups++;
    memcpy(e->d, ans + 4, ulen);
    e->dlen = (uint16_t)ulen;
    e->dseq = e->next_dseq++;
    e->have_down = true;
}

link_status_t net_echo_step(net_echo_t *e, ls_xfer_t x, void *ctx) {
    static uint8_t req[NET_ECHO_REQ_MAX], ans[NET_ECHO_ANS_MAX];
    size_t n = net_echo_request(e, req), got = 0;
    link_status_t s = x(ctx, req, n, ans, sizeof ans, &got);
    net_echo_answer(e, s, ans, got);
    return s;
}
