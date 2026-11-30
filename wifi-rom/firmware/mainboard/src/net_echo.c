// romnet's echo endpoint on the main board: see net_echo.h.
#include "net_echo.h"

#include <string.h>
#include "crc32.h"

void net_echo_reset(net_echo_t *e, int port) {
    memset(e, 0, sizeof *e);
    e->port = port;
}

link_status_t net_echo_step(net_echo_t *e, ls_xfer_t x, void *ctx) {
    static uint8_t req[1 + 4 + 1 + RN_MTU + 4], ans[4 + RN_MTU + 4];
    uint32_t n = 0;
    req[n++] = RN_LINK_CMD;
    req[n++] = RN_LINK_POLL;
    req[n++] = e->uack;
    bool send = e->have_down && e->open;
    uint16_t dl = send ? e->dlen : 0;
    req[n++] = (uint8_t)dl;
    req[n++] = (uint8_t)(dl >> 8);
    if (send) {
        req[n++] = e->dseq;
        memcpy(req + n, e->d, dl);
        n += dl;
        uint32_t c = crc32_update(0, req + 5, 1u + dl);
        for (int i = 0; i < 4; i++) req[n++] = (uint8_t)(c >> 8 * i);
    }
    size_t got = 0;
    e->polls++;
    link_status_t s = x(ctx, req, n, ans, sizeof ans, &got);
    if (s) { e->errors++; return s; }
    if (got < 4) { e->errors++; return LINK_E_PROTOCOL; }
    uint8_t f = ans[0];
    e->open = f & RN_NF_OPEN;
    if (send && (f & RN_NF_DELIVERED)) { e->have_down = false; e->downs++; }
    else if (send && (f & RN_NF_REFUSED)) e->refused++;
    if (!(f & RN_NF_UP)) return LINK_OK;
    uint8_t useq = ans[1];
    uint32_t ulen = ans[2] | ans[3] << 8;
    if (ulen > RN_MTU || got != 4 + ulen + 4) { e->upbad++; return LINK_OK; }
    uint32_t c = crc32_update(crc32_update(0, &useq, 1), ans + 4, ulen);
    uint32_t want = ans[4 + ulen] | ans[5 + ulen] << 8 | ans[6 + ulen] << 16 | (uint32_t)ans[7 + ulen] << 24;
    if (c != want) { e->upbad++; return LINK_OK; }   // not acked: the adapter offers it again
    if (useq != e->uack) { e->dups++; return LINK_OK; }   // one taken before (uack acks it again)
    if (e->have_down) return LINK_OK;   // the last echo isn't out yet: take this one later (not acked)
    e->ups++;
    e->uack++;
    memcpy(e->d, ans + 4, ulen);
    e->dlen = (uint16_t)ulen;
    e->dseq = e->next_dseq++;
    e->have_down = true;
    return LINK_OK;
}
