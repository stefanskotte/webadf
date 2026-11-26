#include "rom_store.h"

#include <string.h>
#include "crc32.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "pico/platform.h"
#include "rom_bus.h"

#define SELECT_MAGIC 0x4c455357u  // 'WSEL'

const uint8_t *rom_entry_data(const rom_entry_t *e) {
    return (const uint8_t *)(XIP_BASE + e->offset + 16);
}

int rom_store_scan(rom_entry_t *e, int max) {
    int n = 0;
    uint32_t off = ROM_STORE_START;
    while (n < max && off + 16 <= ROM_STORE_END) {
        const volatile uint32_t *h = (const volatile uint32_t *)(XIP_BASE + off);
        if (h[0] != WROM_MAGIC || h[1] != WROM_VERSION) break;
        uint32_t size = h[2];
        if (size == 0 || size > ROM_STORE_END - off - 16 || (size & 3)) break;
        rom_entry_t *r = &e[n++];
        memset(r, 0, sizeof *r);
        r->offset = off;
        r->size = size;
        r->crc32 = h[3];
        const uint8_t *p = rom_entry_data(r);
        if (size >= 16 && p[0] == 0x11 && (p[1] & 0xf0) == 0x10 && p[2] == 0x4e && p[3] == 0xf9) {
            r->kick = true;
            r->ver = (uint16_t)(p[12] << 8 | p[13]);
            r->rev = (uint16_t)(p[14] << 8 | p[15]);
        }
        off = (off + 16 + size + ROM_STORE_ALIGN - 1) & ~(ROM_STORE_ALIGN - 1);
    }
    return n;
}

bool rom_entry_crc_ok(const rom_entry_t *e) {
    const volatile uint32_t *w = (const volatile uint32_t *)rom_entry_data(e);
    uint32_t crc = 0xffffffffu;
    for (uint32_t i = 0; i < e->size / 4; i++) crc = crc32_step_word(crc, w[i]);
    return ~crc == e->crc32;
}

int rom_store_selected(const rom_entry_t *e, int n) {
    const volatile uint32_t *s = (const volatile uint32_t *)(XIP_BASE + ROM_SELECT_OFFSET);
    if (s[0] == SELECT_MAGIC && s[3] == ~s[1]) {
        for (int i = 0; i < n; i++)
            if (e[i].offset == s[1] && e[i].crc32 == s[2] && rom_entry_servable(&e[i])) return i;
    }
    for (int i = 0; i < n; i++)
        if (rom_entry_servable(&e[i])) return i;
    return -1;
}

/*
 * Settings sector (ROM_SELECT_OFFSET), little-endian words:
 *   [0] 'WSEL'  [1] selected offset  [2] its CRC  [3] ~offset
 *   [4] 'ROLE'  [5] role             [6] ~role
 * Either half may be missing (erased): no selection = first image, no role = 16-bit.
 */
#define ROLE_MAGIC 0x454c4f52u  // 'ROLE'
static const volatile uint32_t *settings(void) { return (const volatile uint32_t *)(XIP_BASE + ROM_SELECT_OFFSET); }

#ifdef WIFIROM_SIM
extern int wifirom_sim_role_cache;   // per modelled adapter (a 32-bit pair is two of them)
#define role_cache wifirom_sim_role_cache
#else
static int role_cache = -1;
#endif

rom_role_t rom_role(void) {
    if (role_cache < 0) {
        const volatile uint32_t *s = settings();
        role_cache = (s[4] == ROLE_MAGIC && s[6] == ~s[5] && s[5] <= ROM_ROLE_32_LO) ? (int)s[5] : ROM_ROLE_16;
    }
    return (rom_role_t)role_cache;
}

bool rom_role_reread(void) {
    int before = role_cache;
    role_cache = -1;
    return (int)rom_role() != before && before >= 0;
}

const char *rom_role_name(rom_role_t r) {
    switch (r) {
    case ROM_ROLE_32_HI: return "32-bit pair, high half (D31-D16)";
    case ROM_ROLE_32_LO: return "32-bit pair, low half (D15-D0)";
    default: return "16-bit, whole images";
    }
}

// Rewrites the settings sector with these values (the ROM bus keeps serving from SRAM meanwhile).
static bool write_settings(bool have_sel, uint32_t off, uint32_t crc, rom_role_t role) {
    uint32_t page[FLASH_PAGE_SIZE / 4];
    memset(page, 0xff, sizeof page);
    if (have_sel) {
        page[0] = SELECT_MAGIC;
        page[1] = off;
        page[2] = crc;
        page[3] = ~off;
    }
    page[4] = ROLE_MAGIC;
    page[5] = role;
    page[6] = ~(uint32_t)role;
    uint32_t irq = save_and_disable_interrupts();
    flash_range_erase(ROM_SELECT_OFFSET, FLASH_SECTOR_SIZE);
    flash_range_program(ROM_SELECT_OFFSET, (const uint8_t *)page, FLASH_PAGE_SIZE);
    restore_interrupts(irq);
    return true;
}

static bool have_selection(void) { const volatile uint32_t *s = settings(); return s[0] == SELECT_MAGIC && s[3] == ~s[1]; }

bool rom_store_select(const rom_entry_t *e) {
    const volatile uint32_t *s = settings();
    if (have_selection() && s[1] == e->offset && s[2] == e->crc32) return true;
    write_settings(true, e->offset, e->crc32, rom_role());
    return s[0] == SELECT_MAGIC && s[1] == e->offset;
}

bool rom_role_set(rom_role_t r) {
    const volatile uint32_t *s = settings();
    bool sel = have_selection();
    write_settings(sel, s[1], s[2], r);
    role_cache = r;
    return s[4] == ROLE_MAGIC && s[5] == r;
}

const char *rom_kickstart_name(uint16_t ver, uint16_t rev) {
    switch (ver) {
    case 30: return "Kickstart 1.0";
    case 31: return "Kickstart 1.1";
    case 33: return "Kickstart 1.2";
    case 34: return "Kickstart 1.3";
    case 35: return "Kickstart 1.3";
    case 36: return "Kickstart 2.0";
    case 37: return rev < 200 ? "Kickstart 2.04" : "Kickstart 2.05";
    case 39: return "Kickstart 3.0";
    case 40: return "Kickstart 3.1";
    case 45: return "Kickstart 3.9";
    case 46: return "Kickstart 3.1.4";
    case 47: return "Kickstart 3.2";
    }
    return 0;
}
