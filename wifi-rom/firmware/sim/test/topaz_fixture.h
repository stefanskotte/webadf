// A Topaz 8 for host tests and menu_png, built in memory: a 256 KB "Kickstart" whose only content is a TextFont
// (what topaz_scan looks for) with the built-in fallback glyphs as its strike. Never a real Kickstart.
#pragma once
#include <string.h>
#include "menu_font8.h"
#include "topaz.h"

#define FX_SIZE (256u * 1024u)
#define FX_BASE 0x00f80000u
#define FX_FONT 0x1000u    // the TextFont fields start here (the scan finds tf_LoChar at +12)
#define FX_DATA 0x2000u
#define FX_LOC  0x3000u
#define FX_MOD  224u       // 224 characters of one byte each

static uint8_t fx_rom[FX_SIZE];

static void fx_put32(uint32_t o, uint32_t v) { fx_rom[o] = v >> 24; fx_rom[o + 1] = v >> 16; fx_rom[o + 2] = v >> 8; fx_rom[o + 3] = (uint8_t)v; }
static void fx_put16(uint32_t o, uint32_t v) { fx_rom[o] = v >> 8; fx_rom[o + 1] = (uint8_t)v; }

static bool fx_topaz(topaz_t *t) {
    memset(fx_rom, 0, sizeof fx_rom);
    fx_put32(4, FX_BASE + 2);
    fx_put16(FX_FONT, 8);                 // tf_YSize
    fx_put16(FX_FONT + 4, 8);             // tf_XSize
    uint32_t k = FX_FONT + 12;
    fx_rom[k] = 0x20; fx_rom[k + 1] = 0xff;
    fx_put32(k + 2, FX_BASE + FX_DATA);   // tf_CharData
    fx_put16(k + 6, FX_MOD);              // tf_Modulo
    fx_put32(k + 8, FX_BASE + FX_LOC);    // tf_CharLoc
    for (uint32_t i = 0; i < 224; i++) {
        uint8_t c = (uint8_t)(0x20 + i);
        fx_put16(FX_LOC + 4 * i, i * 8);
        fx_put16(FX_LOC + 4 * i + 2, 8);
        for (int y = 0; y < 8; y++) fx_rom[FX_DATA + y * FX_MOD + i] = menu_font8_row(c, y);
    }
    return topaz_scan(fx_rom, FX_SIZE, t);
}
