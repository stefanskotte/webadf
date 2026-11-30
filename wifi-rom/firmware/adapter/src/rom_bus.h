#pragma once
#include <stdbool.h>
#include <stdint.h>

/*
 * The ROM image the bus sees, as 16-bit words, byte-swapped so a halfword read gives D15..D0.
 * It fills main SRAM (0x20000000-0x2007ffff): the address PIO builds pointers by OR-ing the socket
 * address into a 2^19-aligned base. The program's own RAM lives in the 8 KB scratch banks above it
 * (see CMakeLists.txt). A 256 KB image is stored twice, so A17 doesn't matter.
 */
#ifdef WIFIROM_SIM   // the WinUAE model (firmware/sim): the table is a buffer the emulated ROM reads from
extern uint16_t *wifirom_sim_table;
#define ROM_TABLE_BASE  ((uintptr_t)wifirom_sim_table)
#define ROM_TABLE       wifirom_sim_table
#else
#define ROM_TABLE_BASE  0x20000000u
#define ROM_TABLE       ((volatile uint16_t *)ROM_TABLE_BASE)
#endif
#define ROM_TABLE_BYTES (512u * 1024u)

/*
 * Images live in the flash store (rom_store.h), each a 'WROM' container as in INTEGRATION.md:
 *   u32 magic 0x4D4F5257 ('WROM'), u32 version 1, u32 size, u32 crc32 of payload (little-endian),
 *   then the payload exactly as the 68k sees it (big-endian, not byte-swapped, not split).
 * Written over SWD with `firmware/tools/swd.sh rom <file>` (see tools/romslot.py).
 */
#define WROM_MAGIC      0x4D4F5257u
#define WROM_VERSION    1u
/*
 * In the adapter's store, header word 1 also marks a once image (Boot once: deleted at the next reset or power-on):
 * 0xFFFF0001. Keeping it (rom_store_keep) programs the word to 1, bits 1 -> 0 only, no erase. The walk accepts any
 * word whose low half is 1 and calls an image once only if the word is exactly this, so a keep cut short anywhere
 * leaves a kept image.
 */
#define WROM_VERSION_ONCE 0xFFFF0001u

typedef enum {
    ROM_OK = 0,
    ROM_NO_IMAGE,     // slot is erased or has no WROM header
    ROM_BAD_VERSION,
    ROM_BAD_SIZE,
    ROM_BAD_CRC,
} rom_status_t;

typedef struct {
    rom_status_t status;
    uint32_t size;      // bytes, from the header
    uint32_t crc32;     // from the header
    uint32_t load_us;   // flash -> SRAM copy, including the CRC check
    uint16_t first[4];  // first words as the CPU will read them (for the log)
} rom_image_t;

const char *rom_status_str(rom_status_t s);

struct rom_entry;
// Copies a store entry into the table and checks its CRC (NULL: no image).
void rom_image_load(rom_image_t *img, const struct rom_entry *e);

// One table word as the 68000 reads it (idx = A0-A17).
static inline void rom_table_put(uint32_t idx, uint16_t w) { ROM_TABLE[idx] = w; }
static inline uint16_t rom_table_get(uint32_t idx) { return ROM_TABLE[idx]; }
#define ROM_TABLE_WORDS (ROM_TABLE_BYTES / 2)

// Fills the table with a known pattern (word n = n ^ 0xa5c3), for bench tests without an image.
void rom_table_fill_pattern(void);
static inline uint16_t rom_pattern_word(uint32_t n) { return (uint16_t)(n ^ 0xa5c3u); }

// 1: skip the 2-cycle input synchronisers on /OE and A0-A17 (lower latency). The address is stable
// long before /OE falls, so only /OE's edge is asynchronous, and a late sample just costs one cycle.
#ifndef ROM_BUS_SYNC_BYPASS
#define ROM_BUS_SYNC_BYPASS 1
#endif

// Sets clk_sys, raising the core voltage first for clocks above 200 MHz. Returns false if the PLL can't make it.
bool rom_bus_set_clock_khz(uint32_t khz);

// Sets up the pins, both PIOs and the DMA pair, and starts serving. Call once.
void rom_bus_start(void);

// Status counters (approximate: read by injecting instructions into running state machines).
uint32_t rom_bus_reads(void);  // /OE pulses seen
uint32_t rom_bus_late(void);   // words that arrived after /OE had already gone high
uint32_t rom_bus_last_word_index(void);  // the last word the DMA fetched (A0-A17 of the last read)

/*
 * The read log, for romnet's transport spike (netspike.h; rom_bus.pio: rom_log): while it runs, every ROM read with
 * A17 = 0 pushes one word into PIO1 SM2's RX FIFO (8 deep), ROM_BUS_LOG_IDX(w) its A0-A17 and ROM_BUS_LOG_COUNT(w) a
 * count of those reads that goes down by one each (mod 2^12), so a gap says how many the FIFO had no room for. The CPU must drain it
 * (romswitch.c's net_follow). Reads pins only: the bus is served as ever. Off unless a run is on.
 */
#define ROM_BUS_LOG_SM 2
#define ROM_BUS_LOG_IDX(w)   ((w) >> 2 & 0x3ffffu)
#define ROM_BUS_LOG_COUNT(w) ((w) >> 20)
#define ROM_BUS_LOG_GAP(prev, w) ((ROM_BUS_LOG_COUNT(prev) - ROM_BUS_LOG_COUNT(w) - 1) & 0xfffu)   // reads lost between
#define ROM_BUS_LOG_HALF     0x20000u   // word index: the log takes reads below this (A17 = 0) only
void rom_bus_log_start(void);
void rom_bus_log_stop(void);
// (Drained straight from PIO1's registers, in romswitch.c: its FSTAT RX-empty bit for SM2, then RXF2.)
