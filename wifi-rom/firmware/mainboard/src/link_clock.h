#pragma once
/*
 * The link's SCK per port (romnet phase 2), as a policy apart from the SPI so the host tests can drive it. Pure.
 *
 * Until a HELLO has said proto 8 or more, and for every older adapter: LINK_SCK_SLOW (1 MHz, as it always was). Then
 * LINK_SCK_FAST. If the fast clock then gives LC_FALLBACK_AFTER failures in a row that look like the wire (a garbled
 * answer, a CRC mismatch, no answer), the port drops to LINK_SCK_SLOW for good (until its 5 V goes: a new adapter,
 * or the Amiga switched off) and the caller logs it; any success in between starts the count again. `rom linkspeed`
 * sets a clock outright (lc_override) for its run: no fallback then, it is measuring exactly that.
 */
#include <stdbool.h>
#include <stdint.h>
#include "link_status.h"

// Bench 2026-11-30, A500+ and its FFC, `rom linkspeed 1024 N`, 1 MB each way: 1 MHz 116/113 KB/s, 3947 kHz 425/404
// KB/s (5 runs clean), 5 MHz 525/495 clean, 5.8 MHz one frame lost, 7.5 MHz and above nothing gets through. 4 MHz
// (150 MHz / 38 = 3947 kHz on the main board) leaves ~1.4x below the first error, and meets the 400 KB/s target.
#define LINK_SCK_SLOW 1000000u
#define LINK_SCK_FAST 4000000u
#define LC_FALLBACK_AFTER 3

typedef struct {
    uint8_t proto;        // the last HELLO's (0: none yet)
    uint8_t errs;         // wire-like failures in a row at the fast clock
    bool fell_back;       // dropped to the slow clock for good
    uint32_t override;    // lc_override's clock, 0 for none
} link_clock_t;

// The clock to use now.
uint32_t lc_sck(const link_clock_t *c);
// A HELLO was answered with this proto.
void lc_hello(link_clock_t *c, uint8_t proto);
// An exchange ended with s. True if this one made the port fall back (the caller logs it).
bool lc_result(link_clock_t *c, link_status_t s);
// The port's 5 V went: forget the adapter.
void lc_unpowered(link_clock_t *c);
// A clock outright (hz), or back to the policy (0).
void lc_override(link_clock_t *c, uint32_t hz);
