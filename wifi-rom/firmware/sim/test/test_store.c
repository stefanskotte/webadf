// Host tests for the adapter's image store (rom_store.c). Run: make -C wifi-rom/firmware/sim/test
#include <setjmp.h>
#include <string.h>
#include "crc32.h"
#include "harness.h"
#include "pico/platform.h"

static uint8_t img[3][K256];

static void add3(uint32_t offs[3]) {
    make_payload(img[0], K256, 34, 5, 1);
    make_payload(img[1], K256, 40, 68, 2);
    make_payload(img[2], K256, 47, 111, 3);
    for (int i = 0; i < 3; i++) offs[i] = host_add_image(img[i], K256);
}

// Tear lengths swept by the cut tests: inside a header (4, 8), exactly it (16), into the settings words
// (20, 24 = all but the check of a v2 record with no order, 28 = the whole of it), and well into a page
// (128, 255).
static const size_t tears[] = {4, 8, 16, 20, 24, 28, 128, 255};
#define NTEARS (sizeof tears / sizeof *tears)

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

static void test_add_refusals(void) {
    host_reset_flash();
    static uint8_t p[64];
    make_payload(p, sizeof p, 40, 1, 7);
    CHECK(host_add_image(p, 0) == HOST_ADD_FAIL);
    CHECK(host_add_image(p, 6) == HOST_ADD_FAIL);                       // not a multiple of 4
    CHECK(host_add_image(p, ROM_STORE_END) == HOST_ADD_FAIL);           // no room
    rom_entry_t e[ROM_STORE_MAX];
    CHECK(rom_store_scan(e, ROM_STORE_MAX) == 0);
    CHECK(host_add_image(p, sizeof p) == ROM_STORE_START);
    CHECK(rom_store_scan(e, ROM_STORE_MAX) == 1);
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

// For each tear length, cut the add of a 4th image at every erase/program in turn until an add completes
// uncut (so the sweep provably covers every op). After each cut: the 3 earlier images are intact, the list
// is those 3 or those 3 plus a whole CRC-valid 4th (only when the tear left the entire 16-byte header), and
// a following add still works.
static void test_cut_during_add(void) {
    enum { SZ = 20 * 1024 };
    static uint8_t extra[SZ];
    make_payload(extra, SZ, 40, 70, 9);
    for (unsigned t = 0; t < NTEARS; t++) {
        int reached_end = 0, cuts = 0;
        for (int k = 1; k < 10000 && !reached_end; k++) {
            host_reset_flash();
            uint32_t offs[3];
            add3(offs);
            flash_host_cut_after(k, tears[t]);
            int cut = setjmp(flash_host_cut_jmp);
            if (!cut) {
                uint32_t o = host_add_image(extra, SZ);
                flash_host_cut_after(0, 0);
                reached_end = 1;   // ran past every flash op without a cut
                CHECK(o != HOST_ADD_FAIL);
            } else cuts++;
            rom_entry_t e[ROM_STORE_MAX];
            int n = rom_store_scan(e, ROM_STORE_MAX);
            if (reached_end) CHECK(n == 4);
            else CHECK(n == 3 || n == 4);
            if (n == 4 && !reached_end) CHECK(tears[t] >= 16);   // a torn header is no image
            for (int i = 0; i < 3 && i < n; i++) CHECK(e[i].offset == offs[i] && rom_entry_crc_ok(&e[i]));
            if (n == 4) CHECK(rom_entry_crc_ok(&e[3]) && e[3].size == SZ && e[3].crc32 == crc32_update(0, extra, SZ));
            CHECK(rom_store_end() >= offs[2] + K256 + 0x1000);
            if (!reached_end) {
                uint32_t o = host_add_image(extra, SZ);   // after any cut the store still takes an image
                CHECK(o != HOST_ADD_FAIL);
                int m = rom_store_scan(e, ROM_STORE_MAX);
                CHECK(m == n + 1);   // a cut image, whole or not, never takes the new one's place
                CHECK(m >= 4 && rom_entry_crc_ok(&e[m - 1]));
            }
        }
        CHECK(reached_end);
        CHECK(cuts > 10);
    }
}

// Select A, select B (the other sector), then select C, which writes the OLDER sector (still holding the valid
// A record): cut that write at each of its ops with each tear. The newer record B must keep winning, unless
// the program was torn only after the whole 28-byte record (v2, no order) landed, when C is just complete. An uncut select C wins.
static void test_cut_during_select(void) {
    for (int uncut = 0; uncut < 1 + (int)(2 * NTEARS); uncut++) {
        int k = uncut == 0 ? 0 : 1 + (uncut - 1) % 2;
        size_t tear = uncut == 0 ? 0 : tears[(uncut - 1) / 2];
        host_reset_flash();
        uint32_t offs[3];
        add3(offs);
        rom_entry_t e[ROM_STORE_MAX];
        int n = rom_store_scan(e, ROM_STORE_MAX);
        CHECK(n == 3);
        CHECK(rom_store_select(&e[0]));   // A: sector A (sequence 1)
        CHECK(rom_store_select(&e[1]));   // B: sector B (sequence 2)
        if (k) flash_host_cut_after(k, tear);
        int cut = setjmp(flash_host_cut_jmp);
        if (!cut) rom_store_select(&e[2]);   // C: erase + program of sector A
        flash_host_cut_after(0, 0);
        n = rom_store_scan(e, ROM_STORE_MAX);
        int s = rom_store_selected(e, n);
        CHECK(n == 3);
        if (!k) CHECK(s == 2);                          // uncut: C wins
        else if (k == 2 && tear >= 28) CHECK(s == 2);   // the whole record landed before the "cut"
        else CHECK(s == 1);                             // B keeps winning over the torn older sector
    }
}

// READ's core: payload bytes [pos, pos+len) of a live image, never the header; refused outside it.
static void test_read_bounds(void) {
    host_reset_flash();
    uint32_t offs[3];
    add3(offs);
    rom_entry_t e[ROM_STORE_MAX];
    int n = rom_store_scan(e, ROM_STORE_MAX);
    CHECK(n == 3);
    static uint8_t out[2048];
    CHECK(rom_store_read(&e[1], 0, 512, out) && memcmp(out, img[1], 512) == 0);          // the first byte is payload, not header
    CHECK(rom_store_read(&e[1], 12345, 500, out) && memcmp(out, img[1] + 12345, 500) == 0);
    CHECK(rom_store_read(&e[2], K256 - 512, 512, out) && memcmp(out, img[2] + K256 - 512, 512) == 0);   // exactly the end
    CHECK(rom_store_read(&e[0], K256, 0, out));                                            // empty, at the end
    CHECK(!rom_store_read(&e[0], K256 - 511, 512, out));                                  // one byte past
    CHECK(!rom_store_read(&e[0], K256 + 1, 0, out));
    CHECK(!rom_store_read(&e[0], 0xfffffff0u, 0x20, out));                                  // pos + len wraps
    CHECK(!rom_store_read(&e[0], 0, 513, out));                                            // over the link's cap
    CHECK(!rom_store_read(NULL, 0, 4, out));
}

// An image that was deleted is no longer live: a rescan doesn't list it, so READ (which looks it up) can't find it.
static void test_read_deleted(void) {
    host_reset_flash();
    uint32_t offs[3];
    add3(offs);
    rom_entry_t e[ROM_STORE_MAX];
    rom_store_scan(e, ROM_STORE_MAX);
    rom_entry_t gone = e[1];
    CHECK(rom_store_delete(&gone));
    int n = rom_store_scan(e, ROM_STORE_MAX);
    CHECK(n == 2);
    for (int i = 0; i < n; i++) CHECK(e[i].crc32 != gone.crc32);
}

int main(void) {
    harness_test_t t[] = {
        {"scan of 3 added images", test_scan_three},
        {"add refusals mirror the link", test_add_refusals},
        {"delete hides one", test_delete_hides},
        {"select + rescan keeps the selection", test_select_survives_rescan},
        {"cut during add (all ops x tear lengths)", test_cut_during_add},
        {"read bounds", test_read_bounds},
        {"read: a deleted image is gone", test_read_deleted},
        {"cut during the third select (older sector rewritten)", test_cut_during_select},
    };
    return run_tests(t, sizeof t / sizeof *t);
}
