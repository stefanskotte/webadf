#pragma once
#include <stdbool.h>
#include "rom_store.h"

/*
 * Which images the banner lists (pure, the host tests build it): the ones this adapter can serve
 * (rom_entry_servable) that the boot menu's config doesn't hide, the default excepted: the default can't be hidden.
 * `hid` says whether an entry is hidden (romswitch.c: menu_config_blob_hidden on the stored blob); def is the
 * default's entry index, or -1.
 */
typedef bool (*rom_hidden_fn)(void *ctx, const rom_entry_t *e);

static inline bool rom_listed(const rom_entry_t *e, int i, int def, rom_hidden_fn hid, void *ctx) {
    return rom_entry_servable(&e[i]) && (i == def || !hid || !hid(ctx, &e[i]));
}
static inline int rom_listed_count(const rom_entry_t *e, int n, int def, rom_hidden_fn hid, void *ctx) {
    int c = 0;
    for (int i = 0; i < n; i++) c += rom_listed(e, i, def, hid, ctx);
    return c;
}
// 1-based position of entry i among the listed ones (of an unlisted entry: the listed ones before it, at least 1).
static inline int rom_listed_position(const rom_entry_t *e, int n, int i, int def, rom_hidden_fn hid, void *ctx) {
    int c = 0;
    for (int j = 0; j <= i && j < n; j++) c += rom_listed(e, j, def, hid, ctx);
    return c ? c : 1;
}
// The entry index of the k-th (1-based) listed image, or -1.
static inline int rom_listed_nth(const rom_entry_t *e, int n, int k, int def, rom_hidden_fn hid, void *ctx) {
    for (int i = 0, c = 0; i < n; i++)
        if (rom_listed(e, i, def, hid, ctx) && ++c == k) return i;
    return -1;
}
