// Host tests for link_retry.c: what the main board does when the adapter answers BUSY (the boot menu is up, or the
// store is compacting). Run: make -C wifi-rom/firmware/mainboard/test
#include <stdio.h>
#include <string.h>
#include "link_retry.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

// A fake adapter: BUSY for the first `busy` tries, then `then`; its phase is non-zero for the first `menu_for` ms
// of slept time (the person closes the menu), or for ever (menu_for = UINT32_MAX).
typedef struct {
    int busy;                 // tries answered BUSY
    link_status_t then;
    uint32_t menu_for_ms;
    bool hello_fails;
    int tries, hellos, notes;
    uint32_t slept, last_note;
} fake_t;

static link_status_t attempt(void *ctx) {
    fake_t *f = ctx;
    f->tries++;
    if (f->menu_for_ms == UINT32_MAX || f->slept < f->menu_for_ms) return LINK_E_BUSY;   // the menu is still up
    return f->busy-- > 0 ? LINK_E_BUSY : f->then;
}
static bool held(void *ctx) {
    fake_t *f = ctx;
    f->hellos++;
    return !f->hello_fails && f->slept < f->menu_for_ms;
}
static void nap(void *ctx, uint32_t ms) { ((fake_t *)ctx)->slept += ms; }
static void waiting(void *ctx, uint32_t waited_ms) { fake_t *f = ctx; f->notes++; f->last_note = waited_ms; }

static uint32_t s_max = LINK_BUSY_WAIT_MS;
static link_status_t run(fake_t *f) {
    link_retry_t r = {attempt, held, nap, waiting, s_max, f};
    return link_retry_busy(&r);
}

int main(void) {
    fake_t f;

    // not busy: one try, no HELLO, no sleep
    memset(&f, 0, sizeof f);
    f.then = LINK_OK;
    CHECK(run(&f) == LINK_OK && f.tries == 1 && f.hellos == 0 && f.slept == 0);
    // another status (a bad blob) passes through untouched
    memset(&f, 0, sizeof f);
    f.then = LINK_E_FLASH;
    CHECK(run(&f) == LINK_E_FLASH && f.tries == 1);
    f.then = LINK_E_UNKNOWN;
    f.tries = 0;
    CHECK(run(&f) == LINK_E_UNKNOWN && f.tries == 1);

    // the menu open for 12 s: waits it out a second at a time, then succeeds
    memset(&f, 0, sizeof f);
    f.menu_for_ms = 12000;
    f.then = LINK_OK;
    CHECK(run(&f) == LINK_OK);
    CHECK(f.slept == 12000 && f.tries == 13 && f.notes == 12 && f.last_note == 11000);

    // compacting (phase 0): asked again at once, no sleeping, LINK_BUSY_TRIES times at most
    memset(&f, 0, sizeof f);
    f.busy = 5;
    f.then = LINK_OK;
    CHECK(run(&f) == LINK_OK && f.tries == 6 && f.slept == 0 && f.notes == 0);
    memset(&f, 0, sizeof f);
    f.busy = 1000;
    f.then = LINK_OK;
    CHECK(run(&f) == LINK_E_BUSY && f.tries == LINK_BUSY_TRIES && f.slept == 0);

    // a menu that never closes: a command gives up after LINK_BUSY_WAIT_MS (15 s) with BUSY
    memset(&f, 0, sizeof f);
    f.menu_for_ms = UINT32_MAX;
    f.then = LINK_OK;
    CHECK(run(&f) == LINK_E_BUSY_MENU);
    CHECK(f.slept == LINK_BUSY_WAIT_MS && LINK_BUSY_WAIT_MS == 15000 && f.tries == (int)(LINK_BUSY_WAIT_MS / LINK_BUSY_POLL_MS) + 1);
    // a menu open 12 s is waited out by a command, one open 20 s is not
    memset(&f, 0, sizeof f);
    f.menu_for_ms = 12000;
    CHECK(run(&f) == LINK_OK);
    memset(&f, 0, sizeof f);
    f.menu_for_ms = 20000;
    CHECK(run(&f) == LINK_E_BUSY_MENU && f.slept == 15000);
    // the piece of an upload under way waits LINK_BUSY_UPLOAD_MS (5 min)
    s_max = LINK_BUSY_UPLOAD_MS;
    memset(&f, 0, sizeof f);
    f.menu_for_ms = 20000;
    CHECK(run(&f) == LINK_OK && f.slept == 20000);
    memset(&f, 0, sizeof f);
    f.menu_for_ms = UINT32_MAX;
    CHECK(run(&f) == LINK_E_BUSY_MENU);
    CHECK(f.slept == LINK_BUSY_UPLOAD_MS && LINK_BUSY_UPLOAD_MS == 300000 && f.tries == (int)(LINK_BUSY_UPLOAD_MS / LINK_BUSY_POLL_MS) + 1);
    s_max = LINK_BUSY_WAIT_MS;

    // HELLO unanswered while BUSY: treated as not the menu (bounded by the plain tries)
    memset(&f, 0, sizeof f);
    f.busy = 1000;
    f.menu_for_ms = UINT32_MAX;
    f.hello_fails = true;
    CHECK(run(&f) == LINK_E_BUSY && f.tries == LINK_BUSY_TRIES && f.slept == 0);

    // no waiting hook: fine
    memset(&f, 0, sizeof f);
    f.menu_for_ms = 2000;
    f.then = LINK_OK;
    link_retry_t r = {attempt, held, nap, NULL, s_max, &f};
    CHECK(link_retry_busy(&r) == LINK_OK && f.slept == 2000);

    // a menu that closes and then the adapter keeps answering BUSY at phase 0: the plain tries bound it
    memset(&f, 0, sizeof f);
    f.busy = 1000;
    f.menu_for_ms = 3000;
    f.then = LINK_OK;
    CHECK(run(&f) == LINK_E_BUSY && f.slept == 3000 && f.tries == 3 + LINK_BUSY_TRIES);

    printf("%s (%d failures)\n", failures ? "FAIL" : "ok", failures);
    return failures != 0;
}
