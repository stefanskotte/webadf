#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "rom_store.h"

/*
 * ROM switching. Rule: the table the Amiga reads never changes while it runs. A new image is only
 * put in place while the machine is held in reset (no ROM reads at all).
 *
 *   - Two Ctrl+Amiga+Amiga within ROMSWITCH_DOUBLE_MS, or one held for ROMSWITCH_HOLD_MS: serve the
 *     banner (banner_layout.h) for one boot, showing the next image. Each further reset while it shows
 *     steps to the next image (round to the current one, which cancels). Left alone for 8 s, the
 *     banner hands over to the image shown, which becomes the default. Holding past ROMSWITCH_CANCEL_MS
 *     also cancels. Works from a real keyboard and from a PiKVM, which can only tap the keys.
 *   - At every ordinary reset (ROMSWITCH_RESET_MS of quiet) the store is read again, so an image
 *     written or selected meanwhile (over SWD now, from the main board later) is put in place then,
 *     never under a running machine. romswitch_request does the same for a choice made here.
 */
#define ROMSWITCH_RESET_MS  300    // a keyboard reset is 500 ms with no ROM reads
#define ROMSWITCH_ARM_MS    100    // the banner goes in this far into the second reset of a pair
#define ROMSWITCH_DOUBLE_MS 3000   // second reset must start within this of the first one ending
#define ROMSWITCH_HOLD_MS   2000
#define ROMSWITCH_CANCEL_MS 10000

// Worked out in the background while the Amiga runs, so a banner can go in within the ~400 ms of a reset.
typedef struct {
    uint32_t offset, crc32;  // which image (0 = unused slot)
    uint32_t font_data, font_loc;
    uint16_t font_modulo;
    bool crc_ok, has_font;
} rom_info_t;

typedef struct {
    rom_entry_t entries[ROM_STORE_MAX];
    rom_info_t info[ROM_STORE_MAX];
    int count;
    int current;   // being served (-1 if it has gone from the store since)
    int pending;   // to put in place at the next reset, or -1
    uint32_t serving_offset, serving_crc;  // what the table holds, independent of the list
    uint32_t switches, cancels, aborts, steps;
    uint32_t shown_ms;   // last banner: from the reset ending to its hand-over
} romswitch_t;

// Scans the store and picks the selected image (not loaded yet). Returns false if there is nothing to serve.
bool romswitch_init(romswitch_t *s);

// Loads entry i into the table now. Only while the Amiga isn't reading (power-on, or held in reset).
bool romswitch_load(romswitch_t *s, int i);

// Call often (every ms or so) once the bus is serving. May block for a few seconds while the banner
// runs (the bus keeps serving: it doesn't need the CPU).
void romswitch_poll(romswitch_t *s);

// Makes entry i the image for the next reset.
void romswitch_request(romswitch_t *s, int i);

// Number of images this adapter can serve, and the 1-based position of entry i among them.
int romswitch_servable_count(const romswitch_t *s);
int romswitch_position(const romswitch_t *s, int i);
