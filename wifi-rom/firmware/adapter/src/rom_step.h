#pragma once
#include <stdbool.h>

/*
 * Stepping through the images, pure (the host tests build it): the banner's left/right/up/down and the menu's
 * keys step to the next (dir 1) or previous (dir -1) image after `from` that ok(ctx, i) accepts, wrapping round,
 * possibly back to `from` itself (nothing else is usable).
 */
static inline int rom_step(int count, int from, int dir, bool (*ok)(void *ctx, int i), void *ctx) {
    for (int k = 1; k <= count; k++) {
        int i = ((from + dir * k) % count + count) % count;
        if (ok(ctx, i)) return i;
    }
    return from;
}
