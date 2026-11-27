// See join_patience.h.
#include "join_patience.h"

static const uint32_t JP_BACKOFF_MS[] = {10000u, 30000u, 60000u};
#define JP_STEPS (sizeof JP_BACKOFF_MS / sizeof JP_BACKOFF_MS[0])

void jp_joined(join_patience_t *jp) {
    jp->active = false;
    jp->since = 0;
    jp->step = 0;
}

jp_verdict_t jp_round_failed(join_patience_t *jp, bool no_address, uint32_t now) {
    jp_verdict_t v = {false, 0};
    if (!no_address) return v;   // not this policy's: the provisioning count decides, as before
    if (!jp->active) {
        jp->active = true;
        jp->since = now;
        jp->step = 0;
    }
    const uint32_t spent = now - jp->since;   // wraps cleanly (ms since boot, 49 days)
    if (spent >= JP_WINDOW_MS) return v;      // ten minutes of it: the setup page may open
    uint32_t w = JP_BACKOFF_MS[jp->step < JP_STEPS ? jp->step : JP_STEPS - 1];
    if (jp->step < 255) jp->step++;
    if (w > JP_WINDOW_MS - spent) w = JP_WINDOW_MS - spent;   // never waits past the window
    v.keep = true;
    v.wait_ms = w;
    return v;
}
