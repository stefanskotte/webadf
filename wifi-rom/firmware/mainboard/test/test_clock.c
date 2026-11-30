// Host tests for the link's SCK policy (link_clock.c): 1 MHz until a HELLO says proto 8, then 4 MHz; repeated wire-like
// failures at 4 MHz drop the port to 1 MHz for good (until its 5 V goes); `rom linkspeed`'s override.
// Run: make -C wifi-rom/firmware/mainboard/test
#include <stdio.h>
#include "link_clock.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static void test_fast_after_proto8(void) {
    link_clock_t c = {0};
    CHECK(lc_sck(&c) == LINK_SCK_SLOW);            // before any HELLO
    lc_hello(&c, 7);
    CHECK(lc_sck(&c) == LINK_SCK_SLOW);            // an older adapter: as ever
    for (int i = 0; i < 10; i++) CHECK(!lc_result(&c, LINK_E_PROTOCOL));   // (no fallback at the slow clock)
    lc_hello(&c, 8);
    CHECK(lc_sck(&c) == LINK_SCK_FAST && LINK_SCK_FAST == 4000000u);
}

static void test_fallback(void) {
    link_clock_t c = {0};
    lc_hello(&c, 8);
    // failures that aren't the wire's (busy, bad arguments) never count; a success starts the count again
    CHECK(!lc_result(&c, LINK_E_PROTOCOL) && !lc_result(&c, LINK_E_CRC));
    CHECK(!lc_result(&c, LINK_E_BUSY) && !lc_result(&c, LINK_E_ARGS));   // (these clear it, as a success does)
    CHECK(!lc_result(&c, LINK_E_TIMEOUT) && !lc_result(&c, LINK_E_PROTOCOL));
    CHECK(!lc_result(&c, LINK_OK));
    CHECK(!lc_result(&c, LINK_E_CRC) && !lc_result(&c, LINK_E_TIMEOUT));
    CHECK(lc_sck(&c) == LINK_SCK_FAST);
    CHECK(lc_result(&c, LINK_E_PROTOCOL));       // the third in a row: back to 1 MHz, reported once
    CHECK(lc_sck(&c) == LINK_SCK_SLOW && c.fell_back);
    CHECK(!lc_result(&c, LINK_E_PROTOCOL) && !lc_result(&c, LINK_E_PROTOCOL) && !lc_result(&c, LINK_E_PROTOCOL));
    lc_hello(&c, 8);                             // HELLOs again: it stays slow
    CHECK(lc_sck(&c) == LINK_SCK_SLOW);
    lc_unpowered(&c);                            // the 5 V gone: a new start, slow until a HELLO
    CHECK(lc_sck(&c) == LINK_SCK_SLOW && !c.fell_back);
    lc_hello(&c, 8);
    CHECK(lc_sck(&c) == LINK_SCK_FAST);
}

static void test_override(void) {
    link_clock_t c = {0};
    lc_hello(&c, 8);
    lc_override(&c, 15000000u);                  // `rom linkspeed 1024 15`: exactly that, failing or not
    CHECK(lc_sck(&c) == 15000000u);
    for (int i = 0; i < 10; i++) CHECK(!lc_result(&c, LINK_E_PROTOCOL));
    lc_override(&c, 0);                          // back: the fast clock, not fallen back by the test's failures
    CHECK(lc_sck(&c) == LINK_SCK_FAST && !c.fell_back);
    lc_override(&c, 1000000u);
    CHECK(lc_sck(&c) == 1000000u);
}

int main(void) {
    test_fast_after_proto8();
    test_fallback();
    test_override();
    printf("%s (%d failures)\n", failures ? "FAILED" : "ok", failures);
    return failures != 0;
}
