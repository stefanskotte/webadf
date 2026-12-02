// See link_retry.h.
#include "link_retry.h"

void link_upload_waits(uint8_t cmd, uint32_t *ready_ms, uint32_t *max_wait_ms) {
    // FW_BEGIN (0x13) starts something, as WRITE_BEGIN does, but never compacts: two sector erases (~100 ms)
    if (cmd == 0x13) { *ready_ms = LINK_WAIT_LONG; *max_wait_ms = LINK_BUSY_WAIT_MS; return; }
    // FW_INFO (0x17) only asks: under the banner or the menu it answers BUSY; waited for as FW_BEGIN at most (the
    // caller's cap decides: link_fw_call's busy_ms, 0 for the automatic staging, the job's AU_JOB_BUSY_MS)
    if (cmd == 0x17) { *ready_ms = LINK_WAIT_LONG; *max_wait_ms = LINK_BUSY_WAIT_MS; return; }
    bool begin = cmd == 0x10;
    *ready_ms = begin ? LINK_WAIT_WRITE_BEGIN : LINK_WAIT_LONG;
    *max_wait_ms = begin ? LINK_BUSY_WAIT_MS : LINK_BUSY_UPLOAD_MS;
}

link_status_t link_busy_next(link_busy_t *b, link_held_t held, uint32_t max_wait_ms, uint32_t *wait_ms) {
    *wait_ms = 0;
    if (held == LINK_HELD_SESSION && b->session < LINK_BUSY_SESSION_MAX_MS) {
        b->session += LINK_BUSY_SESSION_MS;
        *wait_ms = LINK_BUSY_SESSION_MS;
        return LINK_OK;
    }
    if (held == LINK_HELD_MENU) {
        if (b->waited >= max_wait_ms) return LINK_E_BUSY_MENU;
        b->waited += LINK_BUSY_POLL_MS;
        *wait_ms = LINK_BUSY_POLL_MS;
        return LINK_OK;
    }
    return ++b->plain >= LINK_BUSY_TRIES ? LINK_E_BUSY : LINK_OK;
}

link_status_t link_retry_busy(const link_retry_t *r) {
    link_busy_t b = {0, 0, 0};
    for (;;) {
        link_status_t s = r->attempt(r->ctx);
        if (s != LINK_E_BUSY) return s;
        bool menu = r->held_by_menu(r->ctx);
        uint32_t waited = b.waited, wait;
        if ((s = link_busy_next(&b, menu ? LINK_HELD_MENU : LINK_HELD_NO, r->max_wait_ms, &wait))) return s;
        if (!wait) continue;
        if (r->waiting) r->waiting(r->ctx, waited);
        r->sleep_ms(r->ctx, wait);
    }
}

link_status_t link_call_drained(link_status_t (*attempt)(void *ctx), void (*drain)(void *ctx), void *ctx, bool is_net) {
    link_status_t s = attempt(ctx);
    if (s != LINK_E_BUSY || is_net) return s;
    drain(ctx);
    return attempt(ctx);
}
