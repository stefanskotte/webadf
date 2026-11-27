#include "rom_store.h"

#include <string.h>
#include "crc32.h"
#include "hardware/flash.h"
#include "hardware/xip_cache.h"
#include "hardware/sync.h"
#include "pico/platform.h"
#include "rom_bus.h"

#define SELECT_MAGIC 0x4c455357u  // 'WSEL'

const uint8_t *rom_entry_data(const rom_entry_t *e) {
    return (const uint8_t *)(XIP_BASE + e->offset + 16);
}

int rom_store_scan(rom_entry_t *e, int max) {
    // The store may have been rewritten behind the XIP cache (over SWD, while this firmware ran).
    xip_cache_invalidate_all();
    int n = 0;
    uint32_t off = ROM_STORE_START;
    while (n < max && off + 16 <= ROM_STORE_END) {
        const volatile uint32_t *h = (const volatile uint32_t *)(XIP_BASE + off);
        // A header is written last, so an image cut off by a power loss has none and the list ends there
        // (the next write reuses the space). A deleted image has its magic cleared to 0: skipped.
        if ((h[0] != WROM_MAGIC && h[0] != 0) || h[1] != WROM_VERSION) break;
        uint32_t size = h[2];
        if (size == 0 || size > ROM_STORE_END - off - 16 || (size & 3)) break;
        if (h[0] == 0) {
            off = (off + 16 + size + ROM_STORE_ALIGN - 1) & ~(ROM_STORE_ALIGN - 1);
            continue;
        }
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

uint32_t rom_store_end(void) {
    xip_cache_invalidate_all();
    uint32_t off = ROM_STORE_START;
    while (off + 16 <= ROM_STORE_END) {
        const volatile uint32_t *h = (const volatile uint32_t *)(XIP_BASE + off);
        if ((h[0] != WROM_MAGIC && h[0] != 0) || h[1] != WROM_VERSION) break;
        uint32_t size = h[2];
        if (size == 0 || size > ROM_STORE_END - off - 16 || (size & 3)) break;
        off = (off + 16 + size + ROM_STORE_ALIGN - 1) & ~(ROM_STORE_ALIGN - 1);
    }
    return off;
}

bool rom_store_delete(const rom_entry_t *e) {
    uint8_t page[FLASH_PAGE_SIZE];
    memset(page, 0xff, sizeof page);
    memset(page, 0, 4);   // the magic word: 0 = deleted; programming only clears bits, so no erase
    uint32_t irq = save_and_disable_interrupts();
    flash_range_program(e->offset, page, FLASH_PAGE_SIZE);
    restore_interrupts(irq);
    xip_cache_invalidate_all();
    return *(const volatile uint32_t *)(XIP_BASE + e->offset) == 0;
}

bool rom_entry_crc_ok(const rom_entry_t *e) {
    const volatile uint32_t *w = (const volatile uint32_t *)rom_entry_data(e);
    uint32_t crc = 0xffffffffu;
    for (uint32_t i = 0; i < e->size / 4; i++) crc = crc32_step_word(crc, w[i]);
    return ~crc == e->crc32;
}


/*
 * Settings: two sectors, A (ROM_SETTINGS_A) and B (ROM_SELECT_OFFSET), so a power loss while one is being
 * rewritten leaves the other. Each holds, as little-endian words:
 *   [0] 'WSET'  [1] sequence  [2] selected offset (~0 = none)  [3] its CRC  [4] role  [5] check
 * with check = ~(w0 ^ w1 ^ w2 ^ w3 ^ w4). The valid one with the higher sequence wins; a write goes to the
 * other. The older single-sector format ('WSEL' + 'ROLE' in B) is still read when neither is valid.
 */
#define SET_MAGIC 0x54455357u   // 'WSET'
#define ROLE_MAGIC 0x454c4f52u  // 'ROLE' (old format)

typedef struct { uint32_t seq, sel_off, sel_crc, role; int where; } settings_t;   // where: 0 A, 1 B, -1 none

static bool read_set(uint32_t off, settings_t *o, int where) {
    const volatile uint32_t *w = (const volatile uint32_t *)(XIP_BASE + off);
    if (w[0] != SET_MAGIC || w[5] != ~(w[0] ^ w[1] ^ w[2] ^ w[3] ^ w[4]) || w[4] > ROM_ROLE_32_LO) return false;
    *o = (settings_t){w[1], w[2], w[3], w[4], where};
    return true;
}

static settings_t settings_now(void) {
    settings_t a, b, d = {0, ~0u, 0, ROM_ROLE_16, -1};
    bool va = read_set(ROM_SETTINGS_A, &a, 0), vb = read_set(ROM_SELECT_OFFSET, &b, 1);
    if (va && vb) return a.seq - b.seq < 0x80000000u ? a : b;   // newer by sequence (wrap-safe)
    if (va) return a;
    if (vb) return b;
    const volatile uint32_t *s = (const volatile uint32_t *)(XIP_BASE + ROM_SELECT_OFFSET);   // old format
    if (s[0] == SELECT_MAGIC && s[3] == ~s[1]) { d.sel_off = s[1]; d.sel_crc = s[2]; }
    if (s[4] == ROLE_MAGIC && s[6] == ~s[5] && s[5] <= ROM_ROLE_32_LO) d.role = s[5];
    return d;
}

// Writes new settings into the sector not holding the current ones. The ROM bus keeps serving from
// SRAM (PIO + DMA) while XIP is off.
static void settings_write(uint32_t sel_off, uint32_t sel_crc, rom_role_t role) {
    settings_t cur = settings_now();
    uint32_t off = cur.where == 0 ? ROM_SELECT_OFFSET : ROM_SETTINGS_A;
    uint32_t page[FLASH_PAGE_SIZE / 4];
    memset(page, 0xff, sizeof page);
    page[0] = SET_MAGIC;
    page[1] = cur.seq + 1;
    page[2] = sel_off;
    page[3] = sel_crc;
    page[4] = role;
    page[5] = ~(page[0] ^ page[1] ^ page[2] ^ page[3] ^ page[4]);
    uint32_t irq = save_and_disable_interrupts();
    flash_range_erase(off, FLASH_SECTOR_SIZE);
    flash_range_program(off, (const uint8_t *)page, FLASH_PAGE_SIZE);
    restore_interrupts(irq);
}

int rom_store_selected(const rom_entry_t *e, int n) {
    settings_t st = settings_now();
    if (st.sel_off != ~0u)
        for (int i = 0; i < n; i++)
            if (e[i].offset == st.sel_off && e[i].crc32 == st.sel_crc && rom_entry_servable(&e[i])) return i;
    for (int i = 0; i < n; i++)
        if (rom_entry_servable(&e[i])) return i;
    return -1;
}

#ifdef WIFIROM_SIM
extern int wifirom_sim_role_cache;   // per modelled adapter (a 32-bit pair is two of them)
#define role_cache wifirom_sim_role_cache
#else
static int role_cache = -1;
#endif

rom_role_t rom_role(void) {
    if (role_cache < 0) role_cache = (int)settings_now().role;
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

bool rom_store_select(const rom_entry_t *e) {
    settings_t st = settings_now();
    if (st.sel_off == e->offset && st.sel_crc == e->crc32) return true;
    settings_write(e->offset, e->crc32, rom_role());
    st = settings_now();
    return st.sel_off == e->offset && st.sel_crc == e->crc32;
}

void rom_settings_set_role(rom_role_t r) {
    settings_t st = settings_now();
    settings_write(st.sel_off, st.sel_crc, r);   // the firmware's cached role changes at the next reset
}

bool rom_role_set(rom_role_t r) {
    settings_t st = settings_now();
    settings_write(st.sel_off, st.sel_crc, r);
    role_cache = r;
    return settings_now().role == r;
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
    case 47: return rev >= 115 ? "Kickstart 3.2.3" : rev >= 111 ? "Kickstart 3.2.2" : rev >= 102 ? "Kickstart 3.2.1" : "Kickstart 3.2";
    }
    return 0;
}
