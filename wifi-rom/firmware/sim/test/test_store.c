// Host tests for the adapter's image store (rom_store.c). Run: make -C wifi-rom/firmware/sim/test
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#include "crc32.h"
#include "hardware/flash.h"
#include "harness.h"
#include "pico/platform.h"
#include "rom_bus.h"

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


// ---- compaction (rom_store.c: design at the top of the file) ----

#define K4 0x1000u
static uint32_t span_of(uint32_t size) { return (16 + size + K4 - 1) & ~(K4 - 1); }
static int menu(rom_entry_t *e) { return rom_store_order(e, rom_store_scan(e, ROM_STORE_MAX)); }
// The room an add of `size` needs at the end, as WRITE_BEGIN counts it.
static uint32_t free_at(uint32_t end) { return end + 16 + K4 > ROM_STORE_END ? 0 : ROM_STORE_END - end - 16 - K4; }

static int moves;
static uint32_t moved_from[64], moved_to[64];
static void on_moved(uint32_t from, uint32_t to) {
    if (moves < 64) { moved_from[moves] = from; moved_to[moves] = to; }
    moves++;
}

// The menu is exactly these images (by crc), in this order, each once with a good CRC, and the default is def.
static int menu_is(const uint32_t *crcs, int n, uint32_t def) {
    rom_entry_t e[ROM_STORE_MAX];
    int m = menu(e), ok = m == n;
    for (int i = 0; ok && i < n; i++) ok = e[i].crc32 == crcs[i] && rom_entry_crc_ok(&e[i]);
    int s = rom_store_selected(e, m);
    return ok && s >= 0 && e[s].crc32 == def;
}

static void test_free_counts_removed(void) {
    host_reset_flash();
    CHECK(rom_store_free() == free_at(ROM_STORE_START));
    uint32_t offs[3];
    add3(offs);
    CHECK(rom_store_free() == free_at(ROM_STORE_START + 3 * span_of(K256)));
    rom_entry_t e[ROM_STORE_MAX];
    rom_store_scan(e, ROM_STORE_MAX);
    CHECK(rom_store_delete(&e[1]));
    uint32_t f = rom_store_free();
    CHECK(f == free_at(ROM_STORE_START + 2 * span_of(K256)));   // the removed image's space counts
    CHECK(!rom_store_fits(f));                                  // ... but isn't usable before a compaction
    CHECK(rom_store_compact());
    CHECK(rom_store_fits(f) && !rom_store_fits(f + 4));
    CHECK(rom_store_free() == f);
    CHECK(!rom_store_compacting());
    CHECK(rom_store_scan(e, ROM_STORE_MAX) == 2);   // C has moved
    CHECK(rom_store_delete(&e[0]) && rom_store_delete(&e[1]));
    CHECK(rom_store_free() == free_at(ROM_STORE_START));       // everything removed: all of it
    CHECK(rom_store_compact() && rom_store_end() == ROM_STORE_START && rom_store_scan(e, ROM_STORE_MAX) == 0);
}

// A full store: an add doesn't fit; remove two images and it does (the add compacts first, as WRITE_BEGIN does).
static void test_add_fits_after_removes(void) {
    enum { K512 = 512 * 1024, N = 29 };
    static uint8_t p[K512];
    static uint32_t crc[N + 1];
    host_reset_flash();
    for (int i = 0; i < N; i++) {
        make_payload(p, K512, 40, (uint16_t)i, 100u + (unsigned)i);
        crc[i] = crc32_update(0, p, K512);
        CHECK(host_add_image(p, K512) != HOST_ADD_FAIL);
    }
    rom_entry_t e[ROM_STORE_MAX];
    CHECK(rom_store_scan(e, ROM_STORE_MAX) == N);
    CHECK(rom_store_select(&e[20]));
    make_payload(p, K512, 47, 1, 999);
    crc[N] = crc32_update(0, p, K512);
    CHECK(rom_store_free() < K512);
    flash_host_cut_after(0, 0);   // zeroes the op counter
    CHECK(host_add_image(p, K512) == HOST_ADD_FAIL);            // no room, nothing to reclaim
    CHECK(flash_host_ops() == 0);                               // ... and nothing written trying
    CHECK(rom_store_delete(&e[5]) && rom_store_delete(&e[17]));
    CHECK(rom_store_free() >= K512);
    CHECK(host_add_image(p, K512) != HOST_ADD_FAIL);
    int n = menu(e);
    CHECK(n == N - 1);
    for (int i = 0; i <= N; i++) {
        int k = 0;
        for (int j = 0; j < n; j++) k += e[j].crc32 == crc[i];
        CHECK(k == (i == 5 || i == 17 ? 0 : 1));
    }
    for (int j = 0; j < n; j++) CHECK(rom_entry_crc_ok(&e[j]));
    CHECK(e[rom_store_selected(e, n)].crc32 == crc[20]);         // the default followed its move
    CHECK(e[n - 1].crc32 == crc[N]);                             // the new image comes last
}

// Compaction rewrites the menu order: moved offsets follow, dead ones go, so an image later added at a reused
// offset doesn't inherit a removed image's place.
static void test_order_and_default_survive(void) {
    host_reset_flash();
    uint32_t offs[3];
    add3(offs);   // A B C
    rom_entry_t e[ROM_STORE_MAX];
    rom_store_scan(e, ROM_STORE_MAX);
    uint32_t a = e[0].crc32, c = e[2].crc32;
    uint32_t o[3] = {offs[2], offs[1], offs[0]};   // C B A
    CHECK(rom_store_arrange(o, 3, &e[2]));        // default C
    CHECK(rom_store_delete(&e[1]));
    moves = 0;
    rom_store_on_move(on_moved);
    CHECK(rom_store_compact());
    rom_store_on_move(NULL);
    CHECK(moves == 1 && moved_from[0] == offs[2] && moved_to[0] == offs[1]);   // C slid down over B
    uint32_t want[2] = {c, a};
    CHECK(menu_is(want, 2, c));
    CHECK(rom_store_order_len() == 2);
    static uint8_t p[K256];
    make_payload(p, K256, 40, 1, 77);
    uint32_t off = host_add_image(p, K256);
    CHECK(off == offs[2]);                         // where C was: the order no longer names it
    uint32_t want2[3] = {c, a, crc32_update(0, p, K256)};
    CHECK(menu_is(want2, 3, c));
}

// The image after a gap is bigger than the gap: it goes to the end first and comes back down, so the store still
// ends up packed and the menu (unnamed images in store order) is unchanged. With no room at the end for that, the
// compaction does what it can, and rom_store_free says what that is.
static void test_detour(void) {
    static uint8_t p[5][32 * 1024];
    static const uint32_t sz[5] = {4096, 4096, 32 * 1024, 4096, 8192};   // A X B C E
    uint32_t crc[5], off[5];
    for (int room = 1; room >= 0; room--) {
        host_reset_flash();
        if (!room) {   // fill the far end so B can't go there: a big image, then most of the rest
            static uint8_t big[1024 * 1024];
            make_payload(big, sizeof big, 40, 1, 5);
            for (int i = 0; i < 14; i++) CHECK(host_add_image(big, sizeof big) != HOST_ADD_FAIL);
        }
        rom_entry_t e[ROM_STORE_MAX];
        int base = rom_store_scan(e, ROM_STORE_MAX);
        uint32_t start = rom_store_end();
        for (int i = 0; i < 5; i++) {
            make_payload(p[i], sz[i], 40, (uint16_t)i, 50u + (unsigned)i);
            crc[i] = crc32_update(0, p[i], sz[i]);
            off[i] = host_add_image(p[i], sz[i]);
        }
        if (!room) {   // the rest of the flash, as a few more images
            static uint8_t fill[1024 * 1024];
            make_payload(fill, sizeof fill, 40, 2, 6);
            uint32_t left = ROM_STORE_END - rom_store_end() - 16 - 2 * K4;
            CHECK(host_add_image(fill, left & ~3u) != HOST_ADD_FAIL);
            CHECK(rom_store_end() + span_of(sz[2]) > ROM_STORE_END);
        }
        rom_store_scan(e, ROM_STORE_MAX);
        CHECK(rom_store_delete(&e[base + 1]));   // X
        uint32_t f = rom_store_free();
        moves = 0;
        rom_store_on_move(on_moved);
        CHECK(rom_store_compact());
        rom_store_on_move(NULL);
        int n = menu(e);
        CHECK(n == base + 4 + !room);
        for (int i = 0, j = base; i < 5; i++) {
            if (i == 1) continue;
            CHECK(e[j].crc32 == crc[i] && rom_entry_crc_ok(&e[j]));
            j++;
        }
        CHECK(rom_store_free() == f && rom_store_fits(f) == (f > 0) && !rom_store_compacting());
        if (room) {
            CHECK(rom_store_end() == start + span_of(sz[0]) + span_of(sz[2]) + span_of(sz[3]) + span_of(sz[4]));
            CHECK(moves == 4);   // B to the end, C down, E down, B down
            CHECK(moved_from[0] == off[2] && moved_to[1] == off[1] && moved_from[3] == moved_to[0]);
        } else {
            CHECK(moves == 0);   // B can't move, and nothing after it can get past it
            CHECK(e[base + 1].offset == off[2]);
        }
    }
}

// A damaged image (bad CRC) can't be copied (the copy wouldn't verify): the compaction stops, leaving the
// store as it was.
static void test_damaged_stops(void) {
    host_reset_flash();
    uint32_t offs[3];
    add3(offs);
    rom_entry_t e[ROM_STORE_MAX];
    rom_store_scan(e, ROM_STORE_MAX);
    CHECK(rom_store_select(&e[0]));
    uint8_t page[FLASH_PAGE_SIZE];
    memset(page, 0xff, sizeof page);
    page[100] = 0;   // bits cleared inside image C's payload
    flash_range_program(offs[2] + 0x2000, page, FLASH_PAGE_SIZE);
    CHECK(!rom_entry_crc_ok(&e[2]));
    CHECK(rom_store_delete(&e[1]));
    CHECK(!rom_store_compact());
    int n = menu(e);
    CHECK(n == 2 && e[0].offset == offs[0] && e[1].offset == offs[2]);
    CHECK(rom_entry_crc_ok(&e[0]) && !rom_entry_crc_ok(&e[1]) && rom_store_selected(e, n) == 0);
    CHECK(!rom_store_compacting());
}

/*
 * The power-cut sweep: a compaction that slides images down, sends one to the end and back (its gap is too
 * small), moves the 256 KB default, drops removed images named in the order and trims the end. Cut it after
 * each of its flash operations in turn (1 .. the op count of an uncut run), with each tear length. After every
 * cut: the menu is exactly the live images, each once, good CRC, in the same order, and the default is the
 * same image. Then the compaction runs again from there and finishes the job: the same packed store.
 */
static void test_cut_during_compaction(void) {
    static uint8_t p[8][K256];
    // A X B C X2 D E X3; X* removed. D (256 KB) is the default; the order names X2 (removed), D, C.
    static const uint32_t sz[8] = {4096, 4096, 32 * 1024, 4096, K256, K256, 8192, 8192};
    uint32_t crc[8], off[8];
    host_reset_flash();
    for (int i = 0; i < 8; i++) {
        make_payload(p[i], sz[i], 40, (uint16_t)i, 200u + (unsigned)i);
        crc[i] = crc32_update(0, p[i], sz[i]);
        off[i] = host_add_image(p[i], sz[i]);
    }
    rom_entry_t e[ROM_STORE_MAX];
    rom_store_scan(e, ROM_STORE_MAX);
    uint32_t o[3] = {off[4], off[5], off[3]};
    CHECK(rom_store_arrange(o, 3, &e[5]));
    rom_store_scan(e, ROM_STORE_MAX);
    CHECK(rom_store_delete(&e[1]) && rom_store_delete(&e[4]) && rom_store_delete(&e[7]));
    const uint32_t want[5] = {crc[5], crc[3], crc[0], crc[2], crc[6]};   // D C, then A B E in store order
    const uint32_t def = crc[5];
    const uint32_t packed = ROM_STORE_START + span_of(sz[0]) + span_of(sz[2]) + span_of(sz[3]) + span_of(sz[5]) +
                            span_of(sz[6]);
    CHECK(menu_is(want, 5, def));
    host_snapshot(2u * 1024 * 1024);

    flash_host_cut_after(0, 0);
    CHECK(rom_store_compact());
    int ops = flash_host_ops();
    CHECK(menu_is(want, 5, def) && rom_store_end() == packed && rom_store_order_len() == 5);
    printf("    compaction: %d flash ops uncut\n", ops);
    CHECK(ops > 100);

    int cuts = 0, bad = 0;
    for (unsigned t = 0; t < NTEARS; t++) {
        for (int k = 1; k <= ops; k++) {
            host_restore();
            flash_host_cut_after(k, tears[t]);
            int cut = setjmp(flash_host_cut_jmp);
            if (!cut) rom_store_compact();
            flash_host_cut_after(0, 0);
            if (cut) cuts++;
            int ok = menu_is(want, 5, def);
            CHECK(rom_store_compact());   // and from there it finishes
            ok = ok && menu_is(want, 5, def) && rom_store_end() == packed && !rom_store_compacting();
            CHECK(ok);
            if (!ok && ++bad > 5) return;
        }
    }
    printf("    %d cuts (%d ops x %u tear lengths), all clean\n", cuts, ops, (unsigned)NTEARS);
    CHECK(cuts == ops * (int)NTEARS);
}

// A compaction cut short leaves a bridge in the settings: the next add finishes that first.
static void test_add_after_cut_compaction(void) {
    host_reset_flash();
    uint32_t offs[3];
    add3(offs);
    rom_entry_t e[ROM_STORE_MAX];
    rom_store_scan(e, ROM_STORE_MAX);
    CHECK(rom_store_delete(&e[0]));
    flash_host_cut_after(40, 16);   // inside the first copy
    if (!setjmp(flash_host_cut_jmp)) rom_store_compact();
    flash_host_cut_after(0, 0);
    CHECK(rom_store_compacting() && !rom_store_fits(4096));
    static uint8_t p[4096];
    make_payload(p, sizeof p, 40, 9, 31);
    CHECK(host_add_image(p, sizeof p) != HOST_ADD_FAIL);
    CHECK(!rom_store_compacting());
    int n = menu(e);
    CHECK(n == 3 && e[0].offset == offs[1] && e[1].offset == offs[2] && rom_entry_crc_ok(&e[2]));
}

// A compaction cut at any op of its first move (before and after the switch-over), then a fresh start: the start-up
// settle (romserve.c) alone leaves the store settled, every image once, the default kept, and moves nothing. The
// same on a full store, where an upload would be refused before ever getting to it.
static void test_settle_at_start(void) {
    int settled = 0;
    for (int full = 0; full <= 1; full++) {
        for (int k = 1; k < 1200; k += 7) {
            host_reset_flash();
            uint32_t offs[3];
            add3(offs);
            rom_entry_t e[ROM_STORE_MAX];
            rom_store_scan(e, ROM_STORE_MAX);
            uint32_t want[2] = {e[1].crc32, e[2].crc32};
            CHECK(rom_store_select(&e[2]));
            if (full) {   // the rest of the flash taken
                static uint8_t fill[1024 * 1024];
                make_payload(fill, sizeof fill, 40, 3, 8);
                while (host_add_image(fill, sizeof fill) != HOST_ADD_FAIL) {}
                uint32_t left = ROM_STORE_END - rom_store_end() - 16 - 2 * K4;
                CHECK(host_add_image(fill, left & ~3u) != HOST_ADD_FAIL);
            }
            int count = rom_store_scan(e, ROM_STORE_MAX) - 1;
            CHECK(rom_store_delete(&e[0]));
            flash_host_cut_after(k, 20);
            int cut = setjmp(flash_host_cut_jmp);
            if (!cut) rom_store_compact();
            flash_host_cut_after(0, 0);
            if (!cut) break;   // past the end of the compaction
            if (!rom_store_compacting()) continue;   // cut between steps: nothing to close
            moves = 0;
            rom_store_on_move(on_moved);
            CHECK(rom_store_settle());   // the "boot"
            rom_store_on_move(NULL);
            CHECK(!rom_store_compacting() && moves == 0);
            rom_entry_t m[ROM_STORE_MAX];
            int n = menu(m);
            CHECK(n == count && m[0].crc32 == want[0] && m[1].crc32 == want[1]);
            CHECK(rom_entry_crc_ok(&m[0]) && rom_entry_crc_ok(&m[1]) && m[rom_store_selected(m, n)].crc32 == want[1]);
            settled++;
        }
    }
    printf("    %d cut steps closed by the start-up settle\n", settled);
    CHECK(settled > 100);
}

// The table holds ROM_STORE_MAX images: with that many live, an add is refused (as WRITE_BEGIN answers "no space")
// and rom_store_free says 0, whatever room the flash has. A delete makes room for one again.
static void test_full_table_refuses_add(void) {
    static uint8_t p[4096];
    host_reset_flash();
    for (int i = 0; i < ROM_STORE_MAX; i++) {
        make_payload(p, sizeof p, 40, (uint16_t)i, 500u + (unsigned)i);
        CHECK(host_add_image(p, sizeof p) != HOST_ADD_FAIL);
    }
    CHECK(rom_store_free() == 0);
    CHECK(!rom_store_fits(sizeof p));
    make_payload(p, sizeof p, 40, 99, 999);
    flash_host_cut_after(0, 0);   // zeroes the op counter
    CHECK(host_add_image(p, sizeof p) == HOST_ADD_FAIL);
    CHECK(flash_host_ops() == 0);   // nothing written trying
    rom_entry_t e[ROM_STORE_MAX];
    CHECK(rom_store_scan(e, ROM_STORE_MAX) == ROM_STORE_MAX);
    CHECK(rom_store_delete(&e[3]));
    CHECK(rom_store_free() > 0);
    CHECK(host_add_image(p, sizeof p) != HOST_ADD_FAIL);
    CHECK(rom_store_free() == 0);
}

// A store holding more live images than the table (left by older firmware): compaction must never move or trim
// over the ones past the table it didn't load. With none removed nothing may happen at all; with gaps among the
// first ones those still close; every live image survives with its CRC.
static void test_compaction_with_overfull_table(void) {
    enum { N = ROM_STORE_MAX + 3, MAXE = ROM_STORE_MAX + 8 };
    static uint8_t p[8192];
    static uint32_t crc[N];
    for (int gaps = 0; gaps <= 1; gaps++) {
        host_reset_flash();
        for (int i = 0; i < N; i++) {
            uint32_t sz = i % 3 == 1 ? 8192 : 4096;   // mixed sizes: some gaps are too small for what follows
            make_payload(p, sz, 40, (uint16_t)i, 700u + (unsigned)i);
            crc[i] = crc32_update(0, p, sz);
            CHECK(host_write_image(p, sz) != HOST_ADD_FAIL);
        }
        rom_entry_t e[MAXE];
        CHECK(rom_store_scan(e, MAXE) == N);
        int live = N;
        if (gaps) {   // two removed early, so the first images slide
            CHECK(rom_store_delete(&e[1]) && rom_store_delete(&e[4]));
            live -= 2;
        }
        uint32_t end0 = rom_store_end();
        CHECK(rom_store_free() == 0);
        CHECK(rom_store_compact());
        CHECK(!rom_store_compacting());
        CHECK(rom_store_scan(e, MAXE) == live);
        for (int i = 0; i < N; i++) {
            int k = 0;
            for (int j = 0; j < live; j++) k += e[j].crc32 == crc[i] && rom_entry_crc_ok(&e[j]);
            CHECK(k == (gaps && (i == 1 || i == 4) ? 0 : 1));
        }
        if (!gaps) CHECK(rom_store_end() == end0);   // nothing trimmed, nothing moved
        CHECK(rom_store_end() <= end0);
    }
}

// ARRANGE names images by {crc, size}; two copies of one image are both nameable: a repeat resolves to the next
// copy not yet used in this arrange, and only a third naming of two copies finds nothing.
static void test_find_skips_used(void) {
    rom_entry_t e[4] = {
        {.offset = 0x100000, .size = K256, .crc32 = 1},
        {.offset = 0x200000, .size = K256, .crc32 = 2},
        {.offset = 0x300000, .size = K256, .crc32 = 1},
        {.offset = 0x400000, .size = 2 * K256, .crc32 = 1},
    };
    uint32_t used[4];
    CHECK(rom_entry_find(e, 4, 1, K256, used, 0) == 0);
    used[0] = 0x100000;
    CHECK(rom_entry_find(e, 4, 1, K256, used, 1) == 2);       // the second copy
    used[1] = 0x300000;
    CHECK(rom_entry_find(e, 4, 1, K256, used, 2) == -1);      // both used
    CHECK(rom_entry_find(e, 4, 1, 2 * K256, used, 2) == 3);   // same CRC, other size: another image
    CHECK(rom_entry_find(e, 4, 9, K256, used, 0) == -1);
    CHECK(rom_entry_find(e, 4, 2, K256, NULL, 0) == 1);
}

// ---- once images (boot once): header word 1 = WROM_VERSION_ONCE; kept by programming it to 1, no erase

static uint32_t hdr_word(uint32_t off, int i) { return ((const uint32_t *)(wifirom_sim_flash + off))[i]; }

// A, O (once), B: the scan sets `once` on O only; rom_entry_t is the size it was (the flag is in its padding).
static void once3(uint32_t offs[3]) {
    host_reset_flash();
    make_payload(img[0], K256, 34, 5, 11);
    make_payload(img[1], K256, 40, 68, 12);
    make_payload(img[2], K256, 47, 111, 13);
    offs[0] = host_add_image(img[0], K256);
    offs[1] = host_add_image_v(img[1], K256, WROM_VERSION_ONCE);
    offs[2] = host_add_image(img[2], K256);
}

static void test_once_scan(void) {
    CHECK(sizeof(rom_entry_t) == 20);
    uint32_t offs[3];
    once3(offs);
    CHECK(hdr_word(offs[1], 1) == WROM_VERSION_ONCE && hdr_word(offs[0], 1) == WROM_VERSION);
    rom_entry_t e[ROM_STORE_MAX];
    int n = rom_store_scan(e, ROM_STORE_MAX);
    CHECK(n == 3);
    CHECK(!e[0].once && e[1].once && !e[2].once);
    CHECK(e[1].offset == offs[1] && rom_entry_crc_ok(&e[1]) && e[1].kick && e[1].ver == 40);
    CHECK(e[2].offset == offs[2]);   // the chain walks on past a once header
    CHECK(rom_store_end() == offs[2] + span_of(K256));
}

// A once image is never named in the menu order: named in an ARRANGE, it still lists after the named ones.
static void test_once_not_named(void) {
    uint32_t offs[3];
    once3(offs);
    uint32_t o[3] = {offs[1], offs[2], offs[0]};
    CHECK(rom_store_arrange(o, 3, NULL));
    rom_entry_t e[ROM_STORE_MAX];
    int n = rom_store_order(e, rom_store_scan(e, ROM_STORE_MAX));
    CHECK(n == 3 && e[0].offset == offs[2] && e[1].offset == offs[0] && e[2].offset == offs[1] && e[2].once);
}

static void test_once_keep(void) {
    uint32_t offs[3];
    once3(offs);
    rom_entry_t e[ROM_STORE_MAX];
    rom_store_scan(e, ROM_STORE_MAX);
    flash_host_cut_after(0, 0);   // zeroes the counters
    CHECK(rom_store_keep(&e[1]));
    CHECK(flash_host_ops() == 1 && flash_host_erases() == 0);   // one program, no erase
    CHECK(hdr_word(offs[1], 0) == WROM_MAGIC && hdr_word(offs[1], 1) == WROM_VERSION);
    int n = rom_store_scan(e, ROM_STORE_MAX);
    CHECK(n == 3 && !e[0].once && !e[1].once && !e[2].once && rom_entry_crc_ok(&e[1]));
    flash_host_cut_after(0, 0);
    CHECK(rom_store_keep(&e[1]) && rom_store_keep(&e[0]));   // a kept image: nothing to do
    CHECK(flash_host_ops() == 0);
    rom_entry_t stale = e[2];
    stale.crc32 ^= 1;
    stale.once = true;
    CHECK(!rom_store_keep(&stale) && flash_host_ops() == 0);   // not the image at that offset: nothing written
    CHECK(hdr_word(offs[2], 1) == WROM_VERSION);
}

// Make default (SELECT, the boot menu's Set default, the banner's countdown) and ARRANGE's default keep a once image.
static void test_once_select_keeps(void) {
    uint32_t offs[3];
    once3(offs);
    rom_entry_t e[ROM_STORE_MAX];
    int n = rom_store_scan(e, ROM_STORE_MAX);
    CHECK(rom_store_select(&e[1]));
    n = rom_store_scan(e, ROM_STORE_MAX);
    CHECK(n == 3 && !e[1].once && rom_store_selected(e, n) == 1);
    once3(offs);
    n = rom_store_scan(e, ROM_STORE_MAX);
    uint32_t o[1] = {offs[2]};
    CHECK(rom_store_arrange(o, 1, &e[1]));
    n = rom_store_scan(e, ROM_STORE_MAX);
    CHECK(n == 3 && !e[1].once && rom_store_selected(e, n) == 1);
}

// Deleting a once image also programs its version word to 1 (the same page, no erase): a removed image older
// firmware and swd.sh walk over too.
static void test_once_delete(void) {
    uint32_t offs[3];
    once3(offs);
    rom_entry_t e[ROM_STORE_MAX];
    rom_store_scan(e, ROM_STORE_MAX);
    flash_host_cut_after(0, 0);
    CHECK(rom_store_delete(&e[1]));
    CHECK(flash_host_ops() == 1 && flash_host_erases() == 0);
    CHECK(hdr_word(offs[1], 0) == 0 && hdr_word(offs[1], 1) == WROM_VERSION && hdr_word(offs[1], 2) == K256);
    int n = rom_store_scan(e, ROM_STORE_MAX);
    CHECK(n == 2 && e[0].offset == offs[0] && e[1].offset == offs[2]);
}

// Compaction moves a once image as it is: still once (a kept upload's compaction must not keep it).
static void test_once_survives_compaction(void) {
    uint32_t offs[3];
    once3(offs);
    rom_entry_t e[ROM_STORE_MAX];
    rom_store_scan(e, ROM_STORE_MAX);
    CHECK(rom_store_delete(&e[0]));
    CHECK(rom_store_compact());
    int n = rom_store_scan(e, ROM_STORE_MAX);
    CHECK(n == 2 && e[0].offset == ROM_STORE_START && e[0].once && rom_entry_crc_ok(&e[0]));
    CHECK(!e[1].once && rom_entry_crc_ok(&e[1]));
}

// Power cut during a keep or a delete of a once image, with each tear length: the store stays whole (every image
// listed, good CRCs), the image is once or kept (keep) / there or gone (delete), and doing it again finishes it.
static void test_cut_during_once_keep_delete(void) {
    static const size_t more[] = {1, 2, 3, 5, 6, 7};   // inside the magic and inside the version word too
    for (int del = 0; del < 2; del++)
        for (unsigned t = 0; t < NTEARS + 6; t++) {
            size_t tear = t < NTEARS ? tears[t] : more[t - NTEARS];
            uint32_t offs[3];
            once3(offs);
            rom_entry_t e[ROM_STORE_MAX];
            rom_store_scan(e, ROM_STORE_MAX);
            flash_host_cut_after(1, tear);
            int cut = setjmp(flash_host_cut_jmp);
            if (!cut) { if (del) rom_store_delete(&e[1]); else rom_store_keep(&e[1]); }
            flash_host_cut_after(0, 0);
            CHECK(cut);
            int n = rom_store_scan(e, ROM_STORE_MAX);
            CHECK(n == (del ? 2 : 3) || n == 3);
            CHECK(e[0].offset == offs[0] && e[n - 1].offset == offs[2]);
            for (int i = 0; i < n; i++) CHECK(rom_entry_crc_ok(&e[i]));
            CHECK(rom_store_end() == offs[2] + span_of(K256));
            if (n == 3) {
                CHECK(e[1].offset == offs[1]);
                if (del) CHECK(rom_store_delete(&e[1]));
                else CHECK(rom_store_keep(&e[1]));
            }
            n = rom_store_scan(e, ROM_STORE_MAX);
            if (del) CHECK(n == 2 && e[1].offset == offs[2]);
            else CHECK(n == 3 && !e[1].once);
            CHECK(host_add_image(img[0], K256) != HOST_ADD_FAIL);   // and the store still takes an image
        }
}

// A delete torn inside the magic word (a bit-subset of WROM, not 0) is a removed image: the chain walks on over it by
// its size word, so the later images stay listed and the end stays past them. A header torn while being written (bits
// outside WROM: from erased towards WROM) still ends the chain.
static void test_torn_magic(void) {
    uint32_t magics[8] = {0x4D4F5200u, 0x4D4F0000u, 0x00005257u, 0x4D000057u};
    srand(42);
    for (int i = 4; i < 8; i++) magics[i] = WROM_MAGIC & (uint32_t)rand() & ~(1u << (rand() % 32));
    for (int k = 0; k < 8; k++) {
        if (magics[k] == WROM_MAGIC) magics[k] &= ~1u;
        uint32_t offs[3];
        once3(offs);
        uint8_t page[FLASH_PAGE_SIZE];
        memset(page, 0xff, sizeof page);
        memcpy(page, &magics[k], 4);   // (little-endian host, as the RP2350)
        flash_range_program(offs[1], page, FLASH_PAGE_SIZE);
        CHECK(hdr_word(offs[1], 0) == magics[k]);
        rom_entry_t e[ROM_STORE_MAX];
        int n = rom_store_scan(e, ROM_STORE_MAX);
        CHECK(n == 2 && e[0].offset == offs[0] && e[1].offset == offs[2] && rom_entry_crc_ok(&e[1]));
        CHECK(rom_store_end() == offs[2] + span_of(K256));
        uint32_t o = host_add_image(img[1], K256);   // the next upload goes past them, nothing overwritten
        CHECK(o == offs[2] + span_of(K256));
        n = rom_store_scan(e, ROM_STORE_MAX);
        CHECK(n == 3 && rom_entry_crc_ok(&e[0]) && rom_entry_crc_ok(&e[1]) && rom_entry_crc_ok(&e[2]));
        CHECK(rom_store_compact());   // and compaction reclaims it like any removed image
        n = rom_store_scan(e, ROM_STORE_MAX);
        CHECK(n == 3 && rom_store_end() == ROM_STORE_START + 3 * span_of(K256));
    }
    // A header half written: a bit-superset of WROM, version, size and CRC words all good: the chain ends there.
    static const uint32_t supers[3] = {0xFF4F5257u, 0x4D4F52FFu, 0xFFFFFFFFu & ~0x00b00000u};
    for (int k = 0; k < 3; k++) {
        uint32_t offs[3];
        once3(offs);
        uint32_t end = rom_store_end();
        flash_range_erase(end, FLASH_SECTOR_SIZE);
        uint32_t w[4] = {supers[k], WROM_VERSION, K256, crc32_update(0, img[0], K256)};
        uint8_t page[FLASH_PAGE_SIZE];
        memset(page, 0xff, sizeof page);
        memcpy(page, w, 16);
        flash_range_program(end, page, FLASH_PAGE_SIZE);
        rom_entry_t e[ROM_STORE_MAX];
        CHECK(rom_store_scan(e, ROM_STORE_MAX) == 3 && rom_store_end() == end);
    }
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
        {"free counts removed images' space", test_free_counts_removed},
        {"an add that didn't fit fits after removes", test_add_fits_after_removes},
        {"compaction keeps the order and default, drops dead offsets", test_order_and_default_survive},
        {"a big image detours via the end; none when no room", test_detour},
        {"a damaged image stops the compaction, store intact", test_damaged_stops},
        {"cut during compaction (all ops x tear lengths)", test_cut_during_compaction},
        {"an add finishes a cut compaction first", test_add_after_cut_compaction},
        {"start-up settle closes a cut step (also on a full store)", test_settle_at_start},
        {"a full table refuses an add; free is 0", test_full_table_refuses_add},
        {"find by {crc, size} skips copies already used", test_find_skips_used},
        {"compaction with more live images than the table is safe", test_compaction_with_overfull_table},
        {"once: the scan sets the flag; the chain walks on", test_once_scan},
        {"once: never named in the menu order", test_once_not_named},
        {"once: keep is one program, no erase", test_once_keep},
        {"once: select and ARRANGE's default keep it", test_once_select_keeps},
        {"once: delete clears the magic and the once mark", test_once_delete},
        {"once: compaction moves it still once", test_once_survives_compaction},
        {"once: cut during keep / delete (tear lengths)", test_cut_during_once_keep_delete},
        {"a delete torn inside the magic is a removed image; a torn header still ends the chain", test_torn_magic},
    };
    return run_tests(t, sizeof t / sizeof *t);
}
