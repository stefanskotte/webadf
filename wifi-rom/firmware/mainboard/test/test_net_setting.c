// test_net_setting: net_setting.c's device half (the flash record, written by net_setting_service) on a flash in
// memory (include_ns). Review 2026-12-02 item 13: a web change (net_setting_web) that lands while the service reads
// the want or writes the flash is never dropped: it is written at the next service, and the ack follows it.
#include "net_setting.h"

#include <stdio.h>
#include <string.h>
#include "hardware/flash.h"

uint8_t ns_flash[PICO_FLASH_SIZE_BYTES] = {1};
int ns_writes, ns_fail_next;
void (*ns_during_write)(void);

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static bool stored(bool *on, int *port, uint32_t *seq) {
    return net_setting_decode(ns_flash + PICO_FLASH_SIZE_BYTES - 7 * FLASH_SECTOR_SIZE, on, port, seq);
}

static void web_turns_it_off(void) { CHECK(net_setting_web(8, false, 1)); }
// The window between the service's read of the want and its taking it (core1 runs on while core0 does that): the
// review's drop -- an owed flag cleared after the read lost a want that landed here.
static void (*s_window)(void);
void ns_window(void) { if (s_window) { void (*h)(void) = s_window; s_window = NULL; h(); } }
static void web_port_b_seq_11(void) { CHECK(net_setting_web(11, true, 1)); }

int main(void) {
    memset(ns_flash, 0xFF, sizeof ns_flash);
    bool on;
    int port;
    uint32_t seq;
    // the web app: on, port A, seq 7 -- written
    CHECK(net_setting_web(7, true, 0));
    CHECK(net_setting_ack() == 7 && net_setting_on(&port) && port == 0);
    CHECK(net_setting_service() && ns_writes == 1);
    CHECK(stored(&on, &port, &seq) && on && port == 0 && seq == 7);
    CHECK(!net_setting_service());   // nothing more owed

    // seq 8 (off, port B) arrives while seq 7's successor is being written: seq 7 again is asked first...
    net_setting_want_seq(true, 0, 7);   // (the console's word: same as stored, no write)
    CHECK(!net_setting_service() && ns_writes == 1);
    CHECK(net_setting_web(9, true, 1));   // a change: port B
    ns_during_write = web_turns_it_off;   // ... and seq 8 lands in the middle of seq 9's write
    // (seq 8 after 9 is the web app's latest word as it arrives; the board takes whatever comes last)
    CHECK(net_setting_service() && ns_writes == 2);
    CHECK(stored(&on, &port, &seq) && on && port == 1 && seq == 9);   // the write that was under way
    CHECK(net_setting_ack() == 8 && !net_setting_on(&port));         // the later want counts at once...
    CHECK(net_setting_service() && ns_writes == 3);                   // ... and is written next: not dropped
    CHECK(stored(&on, &port, &seq) && !on && port == 1 && seq == 8);
    CHECK(!net_setting_service());

    // a failed write: back to the stored record (the server's next body asks again), a later want still owed
    CHECK(net_setting_web(10, true, 0));
    ns_fail_next = 1;
    CHECK(net_setting_service());
    CHECK(net_setting_ack() == 8 && !net_setting_on(&port));
    CHECK(net_setting_web(10, true, 0));
    CHECK(net_setting_service() && stored(&on, &port, &seq) && on && port == 0 && seq == 10);

    // a want landing right after the service read the last one: written next, not dropped
    (void)net_setting_web(12, false, 0);
    CHECK(net_setting_service());
    CHECK(net_setting_web(13, true, 0));
    s_window = web_port_b_seq_11;   // (seq 11 after 13: the latest word the board hears)
    CHECK(net_setting_service());
    CHECK(net_setting_ack() == 11 && net_setting_on(&port) && port == 1);
    CHECK(net_setting_service() && stored(&on, &port, &seq) && on && port == 1 && seq == 11);
    CHECK(!net_setting_service());

    if (fails) { printf("test_net_setting: %d FAILED\n", fails); return 1; }
    printf("test_net_setting: all passed\n");
    return 0;
}
