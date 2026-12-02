// Host tests for link_retry.c: what the main board does when the adapter answers BUSY (the boot menu is up, or the
// store is compacting). Run: make -C wifi-rom/firmware/mainboard/test
#include <stdio.h>
#include <string.h>
#include "link_frames.h"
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

// --- an add/boot upload through the shared frame loop (link_frames.c), each frame sent as adapter_link.c's
// send_waiting does: link_upload_waits' waits, link_retry_busy around one try. The fake adapter answers BUSY with the
// menu up (phase != 0) for `busy_tries` tries of the frame numbered busy_frame, the menu staying up `menu_ms` of slept
// time (UINT32_MAX: for ever).
typedef struct {
    int frame, busy_frame, busy_left;
    uint32_t menu_ms, slept;
    int tries;
    uint8_t cmd[256];       // per try
    uint32_t pos[256];
    uint32_t wait_of[64];   // per frame: its max_wait_ms
    uint32_t ready_of[64];
    int frames_ok;
} up_t;
typedef struct { up_t *u; const uint8_t *req; size_t n; uint8_t *out; size_t max; size_t *got; } up_try_t;
static link_status_t up_attempt(void *ctx) {
    up_try_t *t = ctx;
    up_t *u = t->u;
    if (u->tries < 256) { u->cmd[u->tries] = t->req[0]; u->pos[u->tries] = t->req[0] == 0x11 ? (uint32_t)(t->req[1] | t->req[2] << 8 | t->req[3] << 16) : 0; }
    u->tries++;
    if (u->frame == u->busy_frame && (u->busy_left > 0 || u->slept < u->menu_ms)) { u->busy_left--; return LINK_E_BUSY; }
    if (t->req[0] == 0x12 && t->max) { t->out[0] = 7; *t->got = 1; }
    else if (t->got) *t->got = t->req[0] == 0x10 ? 4 : 0;
    if (t->req[0] == 0x10 && t->max) memset(t->out, 0, 4);
    return LINK_OK;
}
static bool up_held(void *ctx) { up_try_t *t = ctx; return t->u->busy_left >= 0 || t->u->slept < t->u->menu_ms; }
static void up_nap(void *ctx, uint32_t ms) { ((up_try_t *)ctx)->u->slept += ms; }
static link_status_t up_send(void *ctx, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got) {
    up_t *u = ctx;
    uint32_t ready, wait;
    link_upload_waits(req[0], &ready, &wait);
    if (u->frame < 64) { u->wait_of[u->frame] = wait; u->ready_of[u->frame] = ready; }
    up_try_t t = {u, req, n, out, max, got};
    link_retry_t r = {up_attempt, up_held, up_nap, NULL, wait, &t};
    link_status_t s = link_retry_busy(&r);
    if (!s) u->frames_ok++;
    u->frame++;
    return s;
}

static void test_upload_waits_busy(void) {
    static uint8_t img[3000], req[LINK_UPLOAD_FRAME];
    for (unsigned i = 0; i < sizeof img; i++) img[i] = (uint8_t)(i * 5);
    uint32_t ready, wait;
    link_upload_waits(0x10, &ready, &wait);
    CHECK(ready == LINK_WAIT_WRITE_BEGIN && wait == LINK_BUSY_WAIT_MS);
    link_upload_waits(0x11, &ready, &wait);
    CHECK(ready == LINK_WAIT_LONG && wait == LINK_BUSY_UPLOAD_MS);
    link_upload_waits(0x12, &ready, &wait);
    CHECK(ready == LINK_WAIT_LONG && wait == LINK_BUSY_UPLOAD_MS);
    // the adapter's own firmware (link_fw_call): FW_BEGIN starts something but never compacts; the rest as WRITE_DATA
    link_upload_waits(0x13, &ready, &wait);
    CHECK(ready == LINK_WAIT_LONG && wait == LINK_BUSY_WAIT_MS);
    link_upload_waits(0x17, &ready, &wait);   // FW_INFO: as FW_BEGIN (link_fw_call's busy_ms caps it)
    CHECK(ready == LINK_WAIT_LONG && wait == LINK_BUSY_WAIT_MS);
    for (uint8_t c = 0x14; c <= 0x16; c++) {
        link_upload_waits(c, &ready, &wait);
        CHECK(ready == LINK_WAIT_LONG && wait == LINK_BUSY_UPLOAD_MS);
    }

    // the menu up for 4 s at WRITE_BEGIN: waited out, the upload goes on
    static up_t u;
    memset(&u, 0, sizeof u);
    u.busy_frame = 0; u.busy_left = 0; u.menu_ms = 4000;
    int index = -1;
    CHECK(link_upload_frames(up_send, &u, req, img, sizeof img, 0, &index, NULL) == LINK_OK && index == 7);
    CHECK(u.frames_ok == 1 + 3 + 1 && u.cmd[0] == 0x10 && u.slept == 4000);
    CHECK(u.wait_of[0] == LINK_BUSY_WAIT_MS && u.wait_of[1] == LINK_BUSY_UPLOAD_MS && u.wait_of[4] == LINK_BUSY_UPLOAD_MS);
    // ... at the second WRITE_DATA (the menu opened mid-upload) for 2 minutes: that same frame tried again, nothing lost
    memset(&u, 0, sizeof u);
    u.busy_frame = 2; u.busy_left = 0; u.menu_ms = 120000;
    CHECK(link_upload_frames(up_send, &u, req, img, sizeof img, 1, &index, NULL) == LINK_OK);
    CHECK(u.frames_ok == 5 && u.slept == 120000);
    CHECK(u.tries == 1 + 1 + 121 + 1 + 1);   // BEGIN, DATA 0, DATA 1024 x (120 BUSY + the one taken), DATA 2048, END
    CHECK(u.cmd[1] == 0x11 && u.pos[1] == 0);
    for (int i = 2; i < 2 + 121; i++) CHECK(u.cmd[i] == 0x11 && u.pos[i] == 1024);
    CHECK(u.cmd[123] == 0x11 && u.pos[123] == 2048 && u.cmd[124] == 0x12);
    // ... past LINK_BUSY_UPLOAD_MS: given up (LINK_E_BUSY_MENU), nothing after that frame
    memset(&u, 0, sizeof u);
    u.busy_frame = 1; u.busy_left = 0; u.menu_ms = UINT32_MAX;
    CHECK(link_upload_frames(up_send, &u, req, img, sizeof img, 0, &index, NULL) == LINK_E_BUSY_MENU);
    CHECK(u.frames_ok == 1 && u.frame == 2 && u.slept == LINK_BUSY_UPLOAD_MS);
    // ... and at WRITE_BEGIN the shorter wait
    memset(&u, 0, sizeof u);
    u.busy_frame = 0; u.busy_left = 0; u.menu_ms = UINT32_MAX;
    CHECK(link_upload_frames(up_send, &u, req, img, sizeof img, 0, &index, NULL) == LINK_E_BUSY_MENU);
    CHECK(u.frames_ok == 0 && u.slept == LINK_BUSY_WAIT_MS);
}

// Bench 6af5bcd8: an adapter from before c71534f7's fix holds an UP for a POLL and answers everything else BUSY; the
// router is off and the Amiga's driver sends a new UP every ~100 ms. One drain (a NET POLL that takes it and lets it
// go) gets the next command through, so the watch, the update and the console aren't starved.
typedef struct { bool up_held; int tries, drains; } old_adapter_t;
static link_status_t old_attempt(void *ctx) { old_adapter_t *a = ctx; a->tries++; return a->up_held ? LINK_E_BUSY : LINK_OK; }
static void old_drain(void *ctx) { old_adapter_t *a = ctx; a->drains++; a->up_held = false; }
static void test_drained(void) {
    old_adapter_t a = {true, 0, 0};
    CHECK(link_call_drained(old_attempt, old_drain, &a, false) == LINK_OK && a.drains == 1 && a.tries == 2);
    // within one link_retry_busy too: the menu's HELLO says no (it is BUSY as well), the drained try answers
    for (int k = 0; k < 10; k++) {   // ten commands, a new UP held before each (the driver keeps sending)
        a.up_held = true;
        CHECK(link_call_drained(old_attempt, old_drain, &a, false) == LINK_OK);
    }
    CHECK(a.drains == 11);
    // NET's own commands are never drained (the POLL is the drain)
    old_adapter_t n = {true, 0, 0};
    CHECK(link_call_drained(old_attempt, old_drain, &n, true) == LINK_E_BUSY && n.drains == 0);
}

// The same policy one answer at a time (link_busy_next: the step machines' timers): the menu a second a try up to its
// wait; a romnet session (HELLO itself BUSY) LINK_BUSY_SESSION_MS a try, uncounted, up to LINK_BUSY_SESSION_MAX_MS; a
// plain BUSY at once, LINK_BUSY_TRIES in all.
static void test_busy_next(void) {
    link_busy_t b = {0, 0, 0};
    uint32_t w = 99;
    for (int i = 0; i < 15; i++) CHECK(link_busy_next(&b, LINK_HELD_MENU, LINK_BUSY_WAIT_MS, &w) == LINK_OK && w == LINK_BUSY_POLL_MS);
    CHECK(link_busy_next(&b, LINK_HELD_MENU, LINK_BUSY_WAIT_MS, &w) == LINK_E_BUSY_MENU);
    memset(&b, 0, sizeof b);
    CHECK(link_busy_next(&b, LINK_HELD_MENU, 0, &w) == LINK_E_BUSY_MENU);   // no wait at all (the staging's)
    memset(&b, 0, sizeof b);
    int n = 0;
    while (link_busy_next(&b, LINK_HELD_SESSION, 0, &w) == LINK_OK && w == LINK_BUSY_SESSION_MS) n++;
    CHECK(n == (int)(LINK_BUSY_SESSION_MAX_MS / LINK_BUSY_SESSION_MS) && b.plain == 1);   // then counted as plain
    memset(&b, 0, sizeof b);
    for (int i = 0; i < LINK_BUSY_TRIES - 1; i++) CHECK(link_busy_next(&b, LINK_HELD_NO, 0, &w) == LINK_OK && w == 0);
    CHECK(link_busy_next(&b, LINK_HELD_NO, 0, &w) == LINK_E_BUSY);
    // a session's waits don't eat the menu's
    memset(&b, 0, sizeof b);
    CHECK(link_busy_next(&b, LINK_HELD_SESSION, LINK_BUSY_WAIT_MS, &w) == LINK_OK && b.waited == 0 && b.plain == 0);
}

int main(void) {
    test_busy_next();
    test_drained();
    test_upload_waits_busy();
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
