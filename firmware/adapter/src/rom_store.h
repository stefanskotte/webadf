#pragma once
#include <stdbool.h>
#include <stdint.h>

/*
 * The adapter's image store: Kickstart images stacked in flash from 1 MB up, each a 'WROM' container
 * (INTEGRATION.md) starting on a 4 KB sector, any size, until the first erased sector or the end of
 * flash. No fixed slots: a 256 KB image takes 260 KB, a 1 MB one 1 MB + 4 KB.
 *
 * The chosen image is kept in its own sector just below the store, as its flash offset and CRC, so
 * adding or removing other images never changes which one boots.
 */
#define ROM_STORE_START   0x00100000u
#define ROM_STORE_END     (16u * 1024u * 1024u)
#define ROM_STORE_ALIGN   0x1000u
#define ROM_SELECT_OFFSET 0x000FF000u
#define ROM_STORE_MAX     32  // a 16 MB flash holds about 29 x 512 KB

typedef struct rom_entry {
    uint32_t offset;   // of the WROM header, from the start of flash
    uint32_t size;     // payload bytes
    uint32_t crc32;    // from the header
    uint16_t ver, rev; // Kickstart version.revision (bytes 12-15), if it looks like a Kickstart
    bool kick;         // starts like a Kickstart: $111x then JMP
} rom_entry_t;

// Fills e[] with the images in flash, in order. Returns how many.
int rom_store_scan(rom_entry_t *e, int max);

// Images this adapter can serve on its own (256 or 512 KB). 1 MB images are for 32-bit pairs.
static inline bool rom_entry_servable(const rom_entry_t *e) {
    return e->size == 256u * 1024u || e->size == 512u * 1024u;
}

// The payload as the 68000 sees it (big-endian), memory-mapped through XIP.
const uint8_t *rom_entry_data(const rom_entry_t *e);
static inline uint16_t rom_entry_word(const rom_entry_t *e, uint32_t idx) {
    const uint8_t *p = rom_entry_data(e) + 2 * (idx % (e->size / 2));
    return (uint16_t)(p[0] << 8 | p[1]);
}

// Which image boots. Returns the index into e[] of the selected one, or of the first servable image
// if nothing valid is selected, or -1 if none can be served.
int rom_store_selected(const rom_entry_t *e, int n);
// Remembers e as the image to boot (erases and writes one sector; safe while serving).
bool rom_store_select(const rom_entry_t *e);

// CRC check of the payload against the header.
bool rom_entry_crc_ok(const rom_entry_t *e);

// "Kickstart 3.1" etc. from the version, or NULL if unknown.
const char *rom_kickstart_name(uint16_t ver, uint16_t rev);
