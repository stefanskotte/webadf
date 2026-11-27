#pragma once
#include <stdbool.h>
#include <stdint.h>

/*
 * Topaz 8 (the Amiga's 8x8 ROM font), read straight out of a Kickstart image: nothing of it ships with the firmware.
 * Used by the banner (romswitch.c) and the boot menu (menu_render.c).
 */
typedef struct {
    const uint8_t *rom;
    uint32_t data, loc;   // offsets of tf_CharData and tf_CharLoc in the image
    uint16_t modulo;
    uint8_t lo, hi;
} topaz_t;

// Finds the 8x8 ROM font in a Kickstart image of `size` bytes by its TextFont fields.
bool topaz_scan(const uint8_t *rom, uint32_t size, topaz_t *t);
// Row y (0..7) of character c as 8 bits, leftmost pixel in bit 7. A character the font lacks shows as '?'.
uint8_t topaz_row(const topaz_t *t, uint8_t c, int y);
