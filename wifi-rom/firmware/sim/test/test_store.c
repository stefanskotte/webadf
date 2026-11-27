// Host tests for the adapter's image store (rom_store.c). Run: make -C wifi-rom/firmware/sim/test
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "crc32.h"
#include "flash_host.h"
#include "hardware/flash.h"
#include "pico/platform.h"
#include "rom_bus.h"
#include "rom_store.h"

static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

void host_reset_flash(void) { flash_host_reset(); }

static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

// Writes a WROM container the way link.c's WRITE_BEGIN/DATA/END does: stream the payload a page at a time,
// erasing each sector as the stream reaches it, erase the sector after the image, check the CRC over flash,
// and program the header last. Returns the image's flash offset, or ~0 if the CRC check failed.
uint32_t host_add_image(const uint8_t *payload, uint32_t size) {
    uint32_t crc = crc32_update(0, payload, size);
    uint32_t off = rom_store_end(), erased_to = off, end = off + 16 + size;
    uint8_t page[FLASH_PAGE_SIZE];
    for (uint32_t pa = (off + 16) & ~(FLASH_PAGE_SIZE - 1); pa < end; pa += FLASH_PAGE_SIZE) {
        memset(page, 0xff, sizeof page);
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
    if (next < ROM_STORE_END && next >= erased_to) flash_range_erase(next, FLASH_SECTOR_SIZE);
    uint32_t c = 0xffffffffu;
    const uint32_t *w = (const uint32_t *)(XIP_BASE + off + 16);
    for (uint32_t i = 0; i < size / 4; i++) c = crc32_step_word(c, w[i]);
    if (~c != crc) return ~0u;
    memset(page, 0xff, sizeof page);
    wr32(page, WROM_MAGIC); wr32(page + 4, WROM_VERSION); wr32(page + 8, size); wr32(page + 12, crc);
    flash_range_program(off, page, FLASH_PAGE_SIZE);
    return off;
}

// A Kickstart-looking payload (0x1114 4ef9 ..., version in bytes 12-15), the rest from a seed.
static void make_payload(uint8_t *p, uint32_t size, uint16_t ver, uint16_t rev, unsigned seed) {
    srand(seed);
    for (uint32_t i = 0; i < size; i++) p[i] = (uint8_t)rand();
    p[0] = 0x11; p[1] = 0x14; p[2] = 0x4e; p[3] = 0xf9;
    p[12] = ver >> 8; p[13] = (uint8_t)ver; p[14] = rev >> 8; p[15] = (uint8_t)rev;
}

#define K256 (256u * 1024u)
static uint8_t img[3][K256];

static void add3(uint32_t offs[3]) {
    make_payload(img[0], K256, 34, 5, 1);
    make_payload(img[1], K256, 40, 68, 2);
    make_payload(img[2], K256, 47, 111, 3);
    for (int i = 0; i < 3; i++) offs[i] = host_add_image(img[i], K256);
}

static void test_scan_three(void) {
    host_reset_flash();
    rom_entry_t e[ROM_STORE_MAX];
    CHECK(rom_store_scan(e, ROM_STORE_MAX) == 0);
    uint32_t offs[3];
    add3(offs);
    int n = rom_store_scan(e, ROM_STORE_MAX);
    CHECK(n == 3);
    for (int i = 0; i < n && i < 3; i++) {
        CHECK(e[i].offset == offs[i]);
        CHECK(e[i].size == K256);
        CHECK(e[i].crc32 == crc32_update(0, img[i], K256));
        CHECK(e[i].kick);
        CHECK(rom_entry_crc_ok(&e[i]));
        CHECK(memcmp(rom_entry_data(&e[i]), img[i], K256) == 0);
    }
    CHECK(e[0].ver == 34 && e[0].rev == 5);
    CHECK(e[2].ver == 47 && e[2].rev == 111);
    CHECK(offs[0] == ROM_STORE_START && offs[1] == ROM_STORE_START + K256 + 0x1000);
    CHECK(rom_store_end() == offs[2] + K256 + 0x1000);
}

static void test_delete_hides(void) {
    host_reset_flash();
    uint32_t offs[3];
    add3(offs);
    rom_entry_t e[ROM_STORE_MAX];
    int n = rom_store_scan(e, ROM_STORE_MAX);
    CHECK(n == 3);
    uint32_t end = rom_store_end();
    CHECK(rom_store_delete(&e[1]));
    n = rom_store_scan(e, ROM_STORE_MAX);
    CHECK(n == 2);
    CHECK(e[0].offset == offs[0] && e[1].offset == offs[2]);
    CHECK(rom_store_end() == end);   // deleted space is not reused
}

static void test_select_survives_rescan(void) {
    host_reset_flash();
    uint32_t offs[3];
    add3(offs);
    rom_entry_t e[ROM_STORE_MAX];
    int n = rom_store_scan(e, ROM_STORE_MAX);
    CHECK(rom_store_selected(e, n) == 0);   // nothing chosen: the first servable
    CHECK(rom_store_select(&e[2]));
    n = rom_store_scan(e, ROM_STORE_MAX);
    CHECK(rom_store_selected(e, n) == 2);
    CHECK(rom_store_select(&e[1]));         // second write goes to the other settings sector
    n = rom_store_scan(e, ROM_STORE_MAX);
    CHECK(rom_store_selected(e, n) == 1);
    CHECK(rom_store_delete(&e[0]));         // removing an earlier image moves the index, not the selection
    n = rom_store_scan(e, ROM_STORE_MAX);
    CHECK(n == 2 && rom_store_selected(e, n) == 0 && e[0].offset == offs[1]);
    CHECK(rom_store_delete(&e[0]));         // deleting the selected one falls back to the first servable
    n = rom_store_scan(e, ROM_STORE_MAX);
    CHECK(n == 1 && rom_store_selected(e, n) == 0 && e[0].offset == offs[2]);
}

// Cut the add of a 4th image at every erase/program from the first to past the last: the 3 earlier images
// are always intact, and the list is either those 3 or those 3 plus a complete, CRC-valid 4th, never a half one.
static void test_cut_during_add(void) {
    enum { SZ = 20 * 1024 };
    static uint8_t extra[SZ];
    make_payload(extra, SZ, 40, 70, 9);
    int ops_total = 0, cuts = 0, added = 0;
    for (int k = 1; k < 100; k++) {
        host_reset_flash();
        uint32_t offs[3];
        add3(offs);
        flash_host_cut_after(k);
        if (setjmp(flash_host_cut_jmp) == 0) {
            host_add_image(extra, SZ);
            ops_total = flash_host_ops();
            flash_host_cut_after(0);
            if (k > ops_total) break;   // past the end: the add completed uncut
        } else cuts++;
        rom_entry_t e[ROM_STORE_MAX];
        int n = rom_store_scan(e, ROM_STORE_MAX);
        CHECK(n == 3 || n == 4);
        for (int i = 0; i < 3 && i < n; i++) CHECK(e[i].offset == offs[i] && rom_entry_crc_ok(&e[i]));
        if (n == 4) { added++; CHECK(rom_entry_crc_ok(&e[3]) && e[3].size == SZ); }
        CHECK(rom_store_end() >= offs[2] + K256 + 0x1000);
        // after any cut the next add still works and lands as the 4th (or 5th if the cut one survived whole)
        uint32_t o = host_add_image(extra, SZ);
        CHECK(o != ~0u);
        n = rom_store_scan(e, ROM_STORE_MAX);
        CHECK(n == 4 || n == 5);
        CHECK(rom_entry_crc_ok(&e[n - 1]));
    }
    CHECK(cuts > 10);          // the sweep really cut the add at many points
    CHECK(added == 0);         // the header is the last op and a torn header is no image: no cut ever adds one
}

// Cut a select at each of its two flash operations: the previous selection or the new one, never none/garbage.
static void test_cut_during_select(void) {
    for (int k = 1; k <= 2; k++) {
        host_reset_flash();
        uint32_t offs[3];
        add3(offs);
        rom_entry_t e[ROM_STORE_MAX];
        int n = rom_store_scan(e, ROM_STORE_MAX);
        CHECK(rom_store_select(&e[1]));   // a good earlier setting in one sector
        flash_host_cut_after(k);
        if (setjmp(flash_host_cut_jmp) == 0) rom_store_select(&e[2]);
        flash_host_cut_after(0);
        n = rom_store_scan(e, ROM_STORE_MAX);
        int s = rom_store_selected(e, n);
        CHECK(n == 3 && (s == 1 || s == 2));
        CHECK(s == 1);   // the other sector was erased or torn: the old setting still wins
    }
}

int main(void) {
    struct { const char *name; void (*fn)(void); } t[] = {
        {"scan of 3 added images", test_scan_three},
        {"delete hides one", test_delete_hides},
        {"select + rescan keeps the selection", test_select_survives_rescan},
        {"cut during add keeps earlier images, no half image", test_cut_during_add},
        {"cut during select keeps a valid selection", test_cut_during_select},
    };
    for (unsigned i = 0; i < sizeof t / sizeof *t; i++) {
        int before = failures;
        t[i].fn();
        printf("%s: %s\n", failures == before ? "ok  " : "FAIL", t[i].name);
    }
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
