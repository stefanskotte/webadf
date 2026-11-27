// Host tests for the adapter's settings: the menu order (v2 record), ARRANGE, and the older formats still
// reading. Run: make -C wifi-rom/firmware/sim/test
#include <setjmp.h>
#include <string.h>
#include "hardware/flash.h"
#include "harness.h"
#include "pico/platform.h"

#define NIMG 4
static uint8_t img[NIMG][K256];
static uint32_t offs[NIMG];

static void add_n(int n) {
    for (int i = 0; i < n; i++) {
        make_payload(img[i], K256, (uint16_t)(34 + i), (uint16_t)i, 10u + (unsigned)i);
        offs[i] = host_add_image(img[i], K256);
    }
}

static int scan(rom_entry_t *e) { return rom_store_order(e, rom_store_scan(e, ROM_STORE_MAX)); }

// The image numbers (index into offs[]) of e[0..n), for comparing orders.
static int which(const rom_entry_t *e) {
    for (int i = 0; i < NIMG; i++) if (offs[i] == e->offset) return i;
    return -1;
}
static int order_is(const rom_entry_t *e, int n, const int *want, int nw) {
    if (n != nw) return 0;
    for (int i = 0; i < n; i++) if (which(&e[i]) != want[i]) return 0;
    return 1;
}

static void put_words(uint32_t off, const uint32_t *w, int n) {
    uint8_t page[FLASH_PAGE_SIZE];
    memset(page, 0xff, sizeof page);
    memcpy(page, w, 4u * (unsigned)n);   // the host is little-endian, like the RP2350
    flash_range_erase(off, FLASH_SECTOR_SIZE);
    flash_range_program(off, page, FLASH_PAGE_SIZE);
}

static void test_v1_reads_with_no_order(void) {
    host_reset_flash();
    add_n(3);
    rom_entry_t e[ROM_STORE_MAX];
    int n = rom_store_scan(e, ROM_STORE_MAX);
    uint32_t w[6] = {0x54455357u /* 'WSET' */, 5, e[2].offset, e[2].crc32, ROM_ROLE_16, 0};
    w[5] = ~(w[0] ^ w[1] ^ w[2] ^ w[3] ^ w[4]);
    put_words(ROM_SELECT_OFFSET, w, 6);
    n = scan(e);
    static const int store[] = {0, 1, 2};
    CHECK(order_is(e, n, store, 3));             // no order: store order
    CHECK(rom_store_order_len() == 0);
    CHECK(rom_store_selected(e, n) == 2);
    CHECK(rom_role() == ROM_ROLE_16);
    CHECK(rom_store_select(&e[1]));             // the next write is v2, still no order, selection kept
    n = scan(e);
    CHECK(order_is(e, n, store, 3) && rom_store_selected(e, n) == 1 && rom_store_order_len() == 0);
    CHECK(*(const uint32_t *)(XIP_BASE + ROM_SETTINGS_A) == 0x32545357u);   // 'WST2' went to the other sector
}

static void test_old_single_sector_reads(void) {
    host_reset_flash();
    add_n(3);
    rom_entry_t e[ROM_STORE_MAX];
    int n = rom_store_scan(e, ROM_STORE_MAX);
    uint32_t w[7] = {0x4c455357u /* 'WSEL' */, e[1].offset, e[1].crc32, ~e[1].offset, 0x454c4f52u /* 'ROLE' */,
                     ROM_ROLE_16, ~(uint32_t)ROM_ROLE_16};
    put_words(ROM_SELECT_OFFSET, w, 7);
    n = scan(e);
    static const int store[] = {0, 1, 2};
    CHECK(order_is(e, n, store, 3) && rom_store_selected(e, n) == 1 && rom_store_order_len() == 0);
}

static void test_arrange_then_rescan(void) {
    host_reset_flash();
    add_n(3);
    rom_entry_t e[ROM_STORE_MAX];
    int n = scan(e);
    CHECK(rom_store_select(&e[0]));
    uint32_t o[3] = {offs[2], offs[0], offs[1]};
    CHECK(rom_store_arrange(o, 3, NULL));
    n = scan(e);
    static const int want[] = {2, 0, 1};
    CHECK(order_is(e, n, want, 3));
    CHECK(rom_store_order_len() == 3);
    CHECK(rom_store_selected(e, n) == 1);   // the default is still image 0, now at menu position 1
    // With a default: it changes, the order is the one given.
    uint32_t o2[2] = {offs[1], offs[2]};
    n = rom_store_scan(e, ROM_STORE_MAX);   // store order: e[2] is image 2
    CHECK(rom_store_arrange(o2, 2, &e[2]));
    n = scan(e);
    static const int want2[] = {1, 2, 0};   // named first, the rest after in store order
    CHECK(order_is(e, n, want2, 3));
    CHECK(which(&e[rom_store_selected(e, n)]) == 2);
    // Select and role writes keep the order.
    CHECK(rom_store_select(&e[2]));
    CHECK(rom_role_set(ROM_ROLE_16));
    n = scan(e);
    CHECK(order_is(e, n, want2, 3) && which(&e[rom_store_selected(e, n)]) == 0);
    // Nothing chosen any more (default deleted): the first servable in menu order.
    CHECK(rom_store_delete(&e[2]));
    n = scan(e);
    static const int want3[] = {1, 2};
    CHECK(order_is(e, n, want3, 2) && rom_store_selected(e, n) == 0);
}

static void test_arrange_refuses_unknown(void) {
    host_reset_flash();
    add_n(3);
    rom_entry_t e[ROM_STORE_MAX];
    int n = scan(e);
    CHECK(rom_store_select(&e[1]));
    static uint8_t before[2 * FLASH_SECTOR_SIZE];
    memcpy(before, (const void *)(XIP_BASE + ROM_SETTINGS_A), sizeof before);
    flash_host_cut_after(0, 0);
    uint32_t bad[2] = {offs[0], offs[2] + 0x1000};
    CHECK(!rom_store_arrange(bad, 2, NULL));
    uint32_t dup[2] = {offs[0], offs[0]};
    CHECK(!rom_store_arrange(dup, 2, NULL));
    rom_entry_t ghost = e[0];
    ghost.offset += 0x1000;
    CHECK(!rom_store_arrange(offs, 3, &ghost));   // an unknown default too
    CHECK(rom_store_delete(&e[2]));
    flash_host_cut_after(0, 0);
    uint32_t deleted[1] = {offs[2]};
    CHECK(!rom_store_arrange(deleted, 1, NULL));
    CHECK(flash_host_ops() == 0);   // nothing written
    CHECK(memcmp(before, (const void *)(XIP_BASE + ROM_SETTINGS_A), sizeof before) == 0);
    n = scan(e);
    CHECK(rom_store_order_len() == 0 && which(&e[rom_store_selected(e, n)]) == 1);
}

// Arrange A (sector A), arrange B (sector B), then arrange C, which rewrites the older sector: cut it at each
// op with each tear. B must keep winning unless the whole C record landed; an uncut arrange C wins.
static void test_cut_during_arrange(void) {
    static const size_t tears[] = {4, 8, 16, 24, 28, 36, 40, 44, 128, 255};
    enum { NT = sizeof tears / sizeof *tears };
    for (int run = 0; run < 1 + 2 * NT; run++) {
        int k = run == 0 ? 0 : 1 + (run - 1) % 2;
        size_t tear = run == 0 ? 0 : tears[(run - 1) / 2];
        host_reset_flash();
        add_n(3);
        rom_entry_t e[ROM_STORE_MAX];
        rom_store_scan(e, ROM_STORE_MAX);
        uint32_t a[3] = {offs[1], offs[2], offs[0]}, b[3] = {offs[2], offs[1], offs[0]}, c[3] = {offs[0], offs[2], offs[1]};
        CHECK(rom_store_arrange(a, 3, &e[1]));
        CHECK(rom_store_arrange(b, 3, &e[2]));
        if (k) flash_host_cut_after(k, tear);
        if (!setjmp(flash_host_cut_jmp)) rom_store_arrange(c, 3, &e[0]);
        flash_host_cut_after(0, 0);
        int n = scan(e);
        static const int wb[] = {2, 1, 0}, wc[] = {0, 2, 1};
        int c_won = !k || (k == 2 && tear >= 4 * (6 + 3 + 1));   // v2 record with 3 offsets: 10 words
        if (c_won) CHECK(order_is(e, n, wc, 3) && which(&e[rom_store_selected(e, n)]) == 0);
        else CHECK(order_is(e, n, wb, 3) && which(&e[rom_store_selected(e, n)]) == 2);
    }
}

static void test_added_after_arrange_go_last(void) {
    host_reset_flash();
    add_n(3);
    uint32_t o[2] = {offs[2], offs[1]};
    CHECK(rom_store_arrange(o, 2, NULL));
    make_payload(img[3], K256, 47, 111, 99);
    offs[3] = host_add_image(img[3], K256);
    rom_entry_t e[ROM_STORE_MAX];
    int n = scan(e);
    static const int want[] = {2, 1, 0, 3};
    CHECK(order_is(e, n, want, 4));
}

static void test_order_bounds(void) {
    host_reset_flash();
    add_n(1);
    uint32_t o[ROM_STORE_MAX + 1];
    for (int i = 0; i <= ROM_STORE_MAX; i++) o[i] = offs[0];
    CHECK(!rom_store_arrange(o, ROM_STORE_MAX + 1, NULL));
    CHECK(!rom_store_arrange(o, -1, NULL));
    CHECK(rom_store_arrange(o, 0, NULL));   // an empty order is fine: store order
    rom_entry_t e[ROM_STORE_MAX];
    CHECK(scan(e) == 1 && rom_store_order_len() == 0);
}

int main(void) {
    harness_test_t t[] = {
        {"v1 settings read, order empty", test_v1_reads_with_no_order},
        {"old single-sector settings read", test_old_single_sector_reads},
        {"arrange then rescan gives the order", test_arrange_then_rescan},
        {"arrange refuses an unknown image, writes nothing", test_arrange_refuses_unknown},
        {"cut during the third arrange keeps the previous", test_cut_during_arrange},
        {"images added after an arrange come last", test_added_after_arrange_go_last},
        {"order length bounds", test_order_bounds},
    };
    return run_tests(t, sizeof t / sizeof *t);
}
