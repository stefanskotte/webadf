// The ROM image table: loading images into it (shared by the adapter firmware and the WinUAE model).
#include <string.h>
#include "crc32.h"
#include "pico/time.h"
#include "rom_bus.h"
#include "rom_store.h"

const char *rom_status_str(rom_status_t s) {
    switch (s) {
    case ROM_OK: return "ok";
    case ROM_NO_IMAGE: return "no image in the flash slot";
    case ROM_BAD_VERSION: return "unknown WROM version";
    case ROM_BAD_SIZE: return "size is not 256 or 512 KB";
    case ROM_BAD_CRC: return "CRC mismatch";
    }
    return "?";
}

static inline uint32_t swap_bytes_in_halfwords(uint32_t w) {
    return ((w & 0x00ff00ffu) << 8) | ((w >> 8) & 0x00ff00ffu);
}

void rom_image_load(rom_image_t *img, const rom_entry_t *e) {
    memset(img, 0, sizeof *img);
    if (!e) { img->status = ROM_NO_IMAGE; return; }
    img->size = e->size;
    img->crc32 = e->crc32;
    if (!rom_entry_servable(e)) { img->status = ROM_BAD_SIZE; return; }

    uint64_t t0 = time_us_64();
    const volatile uint32_t *src = (const volatile uint32_t *)rom_entry_data(e);
    volatile uint32_t *dst = (volatile uint32_t *)ROM_TABLE_BASE;
    uint32_t words = img->size / 4, crc = 0xffffffffu;
    rom_role_t role = rom_role();
    if (!rom_role_is_32(role)) {
        for (uint32_t i = 0; i < words; i++) {
            uint32_t w = src[i];
            crc = crc32_step_word(crc, w);
            dst[i] = swap_bytes_in_halfwords(w);  // big-endian 68k word -> halfword that reads as D15..D0
        }
    } else {
        // Half of a 32-bit pair: table word i is one 16-bit half of the image's longword i.
        for (uint32_t i = 0; i < words; i++) {
            uint32_t w = src[i];                  // bytes b0 b1 b2 b3 of longword i, read little-endian
            crc = crc32_step_word(crc, w);
            ROM_TABLE[i] = role == ROM_ROLE_32_HI ? (uint16_t)((w & 0xff) << 8 | (w >> 8 & 0xff))       // b0 b1: D31-D16
                                                  : (uint16_t)((w >> 16 & 0xff) << 8 | (w >> 24));      // b2 b3: D15-D0
        }
        words /= 2;                               // table bytes filled, in 32-bit units, for the mirror below
    }
    for (uint32_t filled = words; filled < ROM_TABLE_BYTES / 4; filled += words)   // smaller: mirror it
        for (uint32_t i = 0; i < words && filled + i < ROM_TABLE_BYTES / 4; i++) dst[filled + i] = dst[i];
    img->load_us = (uint32_t)(time_us_64() - t0);
    img->status = (~crc == img->crc32) ? ROM_OK : ROM_BAD_CRC;
    for (int i = 0; i < 4; i++) img->first[i] = ROM_TABLE[i];
}

void rom_table_fill_pattern(void) {
    for (uint32_t n = 0; n < ROM_TABLE_BYTES / 2; n++) ROM_TABLE[n] = rom_pattern_word(n);
}

