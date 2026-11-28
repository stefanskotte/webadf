#pragma once
#include <stdbool.h>
#include "rom_store.h"

/*
 * Which images the banner lists (pure, the host tests build it): the ones this adapter can serve
 * (rom_entry_servable) that the boot menu's config doesn't hide, the default and the running one excepted: those two
 * are always listed (menu_model.c's rows follow the same rule). `hid` says whether an entry is hidden (romswitch.c:
 * menu_config_blob_hidden on the stored blob); def and run are the default's and the running image's entry indices,
 * or -1.
 */
typedef bool (*rom_hidden_fn)(void *ctx, const rom_entry_t *e);

static inline bool rom_listed(const rom_entry_t *e, int i, int def, int run, rom_hidden_fn hid, void *ctx) {
    return rom_entry_servable(&e[i]) && (i == def || i == run || !hid || !hid(ctx, &e[i]));
}
static inline int rom_listed_count(const rom_entry_t *e, int n, int def, int run, rom_hidden_fn hid, void *ctx) {
    int c = 0;
    for (int i = 0; i < n; i++) c += rom_listed(e, i, def, run, hid, ctx);
    return c;
}
// 1-based position of entry i among the listed ones (of an unlisted entry: the listed ones before it, at least 1).
static inline int rom_listed_position(const rom_entry_t *e, int n, int i, int def, int run, rom_hidden_fn hid, void *ctx) {
    int c = 0;
    for (int j = 0; j <= i && j < n; j++) c += rom_listed(e, j, def, run, hid, ctx);
    return c ? c : 1;
}
// The entry index of the k-th (1-based) listed image, or -1.
static inline int rom_listed_nth(const rom_entry_t *e, int n, int k, int def, int run, rom_hidden_fn hid, void *ctx) {
    for (int i = 0, c = 0; i < n; i++)
        if (rom_listed(e, i, def, run, hid, ctx) && ++c == k) return i;
    return -1;
}
