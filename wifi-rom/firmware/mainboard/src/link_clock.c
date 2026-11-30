// The link's SCK per port: see link_clock.h.
#include "link_clock.h"

#include <string.h>

uint32_t lc_sck(const link_clock_t *c) {
    if (c->override) return c->override;
    return c->proto >= 8 && !c->fell_back ? LINK_SCK_FAST : LINK_SCK_SLOW;
}

void lc_hello(link_clock_t *c, uint8_t proto) { c->proto = proto; }

bool lc_result(link_clock_t *c, link_status_t s) {
    if (c->override || lc_sck(c) != LINK_SCK_FAST) return false;
    if (s != LINK_E_PROTOCOL && s != LINK_E_CRC && s != LINK_E_TIMEOUT) { c->errs = 0; return false; }
    if (++c->errs < LC_FALLBACK_AFTER) return false;
    c->fell_back = true;
    c->errs = 0;
    return true;
}

void lc_unpowered(link_clock_t *c) { memset(c, 0, sizeof *c); }

void lc_override(link_clock_t *c, uint32_t hz) { c->override = hz; c->errs = 0; }
