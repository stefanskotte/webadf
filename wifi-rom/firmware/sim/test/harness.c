#include "harness.h"

#include <stdlib.h>
#include <string.h>
#include "crc32.h"
#include "hardware/flash.h"
#include "pico/platform.h"
#include "rom_bus.h"

int harness_checks, harness_failures;

void host_reset_flash(void) { flash_host_reset(); }

static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

static uint32_t write_image(const uint8_t *payload, uint32_t size, uint32_t version);

uint32_t host_add_image(const uint8_t *payload, uint32_t size) { return host_add_image_v(payload, size, WROM_VERSION); }

uint32_t host_add_image_v(const uint8_t *payload, uint32_t size, uint32_t version) {
    if (size == 0 || (size & 3)) return HOST_ADD_FAIL;
    if (rom_store_compacting() && !rom_store_settle()) return HOST_ADD_FAIL;   // as WRITE_BEGIN: a cut step closed first
    if (rom_store_full()) return HOST_ADD_FAIL;                                 // as WRITE_BEGIN: the table is full
    if (!rom_store_fits(size)) {   // as WRITE_BEGIN: compact first if removed images' space would make it fit
        if (rom_store_free() < size) return HOST_ADD_FAIL;
        while (!rom_store_fits(size) && rom_store_compact_step() > 0) {}
        if (!rom_store_fits(size)) return HOST_ADD_FAIL;
    }
    return write_image(payload, size, version);
}

uint32_t host_write_image(const uint8_t *payload, uint32_t size) { return write_image(payload, size, WROM_VERSION); }

static uint32_t write_image(const uint8_t *payload, uint32_t size, uint32_t version) {
    uint32_t off = rom_store_end();
    uint32_t crc = crc32_update(0, payload, size);
    uint32_t erased_to = off, end = off + 16 + size;
    uint8_t page[FLASH_PAGE_SIZE];
    for (uint32_t pa = (off + 16) & ~(FLASH_PAGE_SIZE - 1); pa < end; pa += FLASH_PAGE_SIZE) {
        memset(page, 0xff, sizeof page);   // the header's 16 bytes stay erased: it goes in last
        for (uint32_t i = 0; i < FLASH_PAGE_SIZE; i++) {
            uint32_t a = pa + i;
            if (a >= off + 16 && a < end) page[i] = payload[a - off - 16];
        }
        if (pa >= erased_to) {
            uint32_t sector = pa & ~(FLASH_SECTOR_SIZE - 1);
            flash_range_erase(sector, FLASH_SECTOR_SIZE);
            erased_to = sector + FLASH_SECTOR_SIZE;
        }
        flash_range_program(pa, page, FLASH_PAGE_SIZE);
    }
    uint32_t next = (end + FLASH_SECTOR_SIZE - 1) & ~(FLASH_SECTOR_SIZE - 1);
    if (next < ROM_STORE_END && next >= erased_to) flash_range_erase(next, FLASH_SECTOR_SIZE);   // the list ends here
    uint32_t c = 0xffffffffu;
    const volatile uint32_t *w = (const volatile uint32_t *)(XIP_BASE + off + 16);
    for (uint32_t i = 0; i < size / 4; i++) c = crc32_step_word(c, w[i]);
    if (~c != crc) return HOST_ADD_FAIL;
    memset(page, 0xff, sizeof page);
    wr32(page, WROM_MAGIC); wr32(page + 4, version); wr32(page + 8, size); wr32(page + 12, crc);
    flash_range_program(off, page, FLASH_PAGE_SIZE);
    return off;
}

static uint8_t *snap;
static uint32_t snap_len;
void host_snapshot(uint32_t len) {
    free(snap);
    snap = malloc(len);
    if (!snap) abort();
    memcpy(snap, wifirom_sim_flash, len);
    snap_len = len;
}
void host_restore(void) {
    memcpy(wifirom_sim_flash, snap, snap_len);
    flash_host_cut_after(0, 0);
}

void make_payload(uint8_t *p, uint32_t size, uint16_t ver, uint16_t rev, unsigned seed) {
    srand(seed);
    for (uint32_t i = 0; i < size; i++) p[i] = (uint8_t)rand();
    p[0] = 0x11; p[1] = 0x14; p[2] = 0x4e; p[3] = 0xf9;
    p[12] = ver >> 8; p[13] = (uint8_t)ver; p[14] = rev >> 8; p[15] = (uint8_t)rev;
}

int run_tests(const harness_test_t *t, unsigned n) {
    for (unsigned i = 0; i < n; i++) {
        int before = harness_failures;
        t[i].fn();
        printf("%s: %s\n", harness_failures == before ? "ok  " : "FAIL", t[i].name);
    }
    printf("%d checks, %d failures\n", harness_checks, harness_failures);
    return harness_failures != 0;
}
