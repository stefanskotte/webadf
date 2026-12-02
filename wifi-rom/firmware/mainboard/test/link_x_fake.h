#pragma once
// The non-blocking link (adapter_link.h link_x_*) over a test's own blocking fakes (link_call_ms, link_hello_ms,
// link_list_ms, link_powered), for the step machines' host tests. Include once, after those are declared.
//
// By default an exchange answers at its first call, as the real link does for an adapter that answers within
// LINK_X_SPIN_US. s_x_pend > 0: the next exchanges each answer LINK_E_PENDING first, s_x_pend_each times, before the
// exchange itself happens (at the call that answers: the request must still be as it was, the answer goes to that call's
// out), so a step machine's "not in yet" path runs. s_x_pendings counts the LINK_E_PENDING answers given;
// s_x_busy_calls the calls made while an exchange was in flight (each one a step that found its answer not in).
#include "adapter_link.h"

static int s_x_pend;            // exchanges still to answer LINK_E_PENDING first
static int s_x_pend_each = 1;   // ... this many times each
static int s_x_pendings, s_x_busy_calls;
static int s_x_left[64];        // per x (hashed by address): pending answers left for the exchange under way

static int *x_left(link_x_t *x) { return &s_x_left[((uintptr_t)x >> 3) % 64]; }

// True when this call answers LINK_E_PENDING (x in flight).
static bool x_pending(link_x_t *x) {
    int *left = x_left(x);
    if (x->state == 0) {
        if (s_x_pend <= 0) return false;
        s_x_pend--;
        *left = s_x_pend_each;
    } else {
        s_x_busy_calls++;
    }
    if (*left > 0) {
        (*left)--;
        x->state = 2;
        s_x_pendings++;
        return true;
    }
    x->state = 0;
    return false;
}

link_status_t link_x_call(link_x_t *x, int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got,
                          uint32_t ready_ms) {
    if (x_pending(x)) { if (got) *got = 0; return LINK_E_PENDING; }
    return link_call_ms(port, req, n, out, max, got, ready_ms);
}
link_status_t link_x_hello(link_x_t *x, int port, link_hello_t *h, uint32_t ready_ms) {
    if (x_pending(x)) return LINK_E_PENDING;
    return link_hello_ms(port, h, ready_ms);
}
link_status_t link_x_list(link_x_t *x, int port, link_list_t *l, uint32_t ready_ms) {
    if (x_pending(x)) return LINK_E_PENDING;
    return link_list_ms(port, l, ready_ms);
}
void link_x_cancel(link_x_t *x) { x->state = 0; *x_left(x) = 0; }
int link_power_state(int port) { return link_powered(port) ? 1 : 0; }
