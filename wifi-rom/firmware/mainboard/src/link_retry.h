#pragma once
/*
 * What to do when the adapter answers BUSY (status 7), apart from the SPI side (adapter_link.c) so the host tests can
 * run it against a fake adapter (test/test_link_retry.c). Pure.
 *
 * The adapter is BUSY for two reasons (adapter link.c): it is compacting its store to make room for an upload (ask
 * again at once; a step can take seconds, the answer's own wait covers it), or the banner, the start-up check or the
 * boot menu is in the table (HELLO's phase is not 0) and nothing may change the store or the table under it. The
 * menu can stay open for as long as the person likes (its countdown can be off): wait for it, one second at a time,
 * up to LINK_BUSY_MENU_MS, then give up with BUSY.
 */
#include <stdbool.h>
#include <stdint.h>
#include "adapter_link.h"

#define LINK_BUSY_TRIES   30        // BUSY answers in a row with the adapter at phase 0 (compacting), as WRITE_BEGIN always had
#define LINK_BUSY_POLL_MS 1000      // between tries while the menu or banner holds the adapter
#define LINK_BUSY_MENU_MS 300000u   // the longest wait for it (5 min)

typedef struct {
    link_status_t (*attempt)(void *ctx);          // one try of the command
    bool (*held_by_menu)(void *ctx);              // HELLO says phase != 0 now (false if HELLO fails)
    void (*sleep_ms)(void *ctx, uint32_t ms);
    void (*waiting)(void *ctx, uint32_t waited_ms);   // may be NULL: told before each sleep, how long so far
    void *ctx;
} link_retry_t;

// Runs attempt until it answers anything but BUSY. Returns that, or BUSY when the budget is spent.
link_status_t link_retry_busy(const link_retry_t *r);
