#include "topaz.h"

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }

// Finds the 8x8 ROM font by its TextFont fields: tf_YSize 8, tf_XSize 8, tf_LoChar 32, tf_HiChar 255.
bool topaz_scan(const uint8_t *r, uint32_t size, topaz_t *t) {
    uint32_t base = be32(r + 4) & ~(size - 1);   // from the reset PC: $F80000 or $FC0000
    for (uint32_t k = 12; k + 12 < size; k++) {
        if (r[k] != 0x20 || r[k + 1] != 0xff) continue;
        if (be16(r + k - 12) != 8 || be16(r + k - 8) != 8) continue;
        uint32_t cd = be32(r + k + 2) - base, cl = be32(r + k + 8) - base;
        uint16_t mod = be16(r + k + 6);
        if (cd >= size || cl >= size || mod < 100 || mod > 256) continue;
        *t = (topaz_t){r, cd, cl, mod, 0x20, 0xff};
        return true;
    }
    return false;
}

uint8_t topaz_row(const topaz_t *t, uint8_t c, int y) {
    if (c < t->lo || c > t->hi) c = '?';
    const uint8_t *loc = t->rom + t->loc + 4 * (c - t->lo);
    uint32_t off = be16(loc), w = be16(loc + 2), bits = 0;
    for (uint32_t x = 0; x < w && x < 8; x++) {
        uint32_t b = off + x;
        if (t->rom[t->data + y * t->modulo + b / 8] & (0x80 >> (b % 8))) bits |= 0x80u >> x;
    }
    return (uint8_t)bits;
}
