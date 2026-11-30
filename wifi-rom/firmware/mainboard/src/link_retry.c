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

link_status_t link_retry_busy(const link_retry_t *r) {
    uint32_t waited = 0;
    int plain = 0;
    for (;;) {
        link_status_t s = r->attempt(r->ctx);
        if (s != LINK_E_BUSY) return s;
        if (r->held_by_menu(r->ctx)) {
            if (waited >= r->max_wait_ms) return LINK_E_BUSY_MENU;
            if (r->waiting) r->waiting(r->ctx, waited);
            r->sleep_ms(r->ctx, LINK_BUSY_POLL_MS);
            waited += LINK_BUSY_POLL_MS;
        } else if (++plain >= LINK_BUSY_TRIES) {
            return LINK_E_BUSY;
        }
    }
}

link_status_t link_call_drained(link_status_t (*attempt)(void *ctx), void (*drain)(void *ctx), void *ctx, bool is_net) {
    link_status_t s = attempt(ctx);
    if (s != LINK_E_BUSY || is_net) return s;
    drain(ctx);
    return attempt(ctx);
}
