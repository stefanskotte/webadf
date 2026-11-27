// Host tests for the boot menu's config (menu_config.c): the blob and its flash record. Run: make -C wifi-rom/firmware/sim/test
#include <setjmp.h>
#include <string.h>
#include "crc32.h"
#include "harness.h"
#include "menu_config.h"
#include "pico/platform.h"

static void fill(char *s, int n, char c) { memset(s, c, (size_t)n); s[n] = 0; }

// A config at every limit: a 32-byte title, 32 items with 32-byte names and 24-byte notes, countdown 60.
static void make_max(menu_config_t *c) {
    memset(c, 0, sizeof *c);
    c->countdown = 60;
    fill(c->title, MENU_TITLE_MAX, 'T');
    c->n = MENU_ITEMS_MAX;
    for (int i = 0; i < c->n; i++) {
        c->item[i].crc = 0x9a3b0000u + (uint32_t)i;
        c->item[i].size = (i & 1 ? 512u : 256u) * 1024u;
        c->item[i].flags = (uint8_t)(i % 3 == 0 ? MENU_FLAG_HIDDEN : 0);
        fill(c->item[i].name, MENU_NAME_MAX, (char)('A' + i % 26));
        fill(c->item[i].note, MENU_NOTE_MAX, (char)('a' + i % 26));
    }
}

static void make_small(menu_config_t *c, const char *title, uint8_t countdown) {
    memset(c, 0, sizeof *c);
    c->countdown = countdown;
    strcpy(c->title, title);
    c->n = 2;
    c->item[0] = (menu_item_t){.crc = 0x11111111u, .size = 262144u, .flags = 0, .name = "Workbench 1.3", .note = "A500"};
    c->item[1] = (menu_item_t){.crc = 0x22222222u, .size = 524288u, .flags = MENU_FLAG_HIDDEN, .name = "3.2.3", .note = ""};
}

static bool same(const menu_config_t *a, const menu_config_t *b) {
    if (a->countdown != b->countdown || strcmp(a->title, b->title) || a->n != b->n) return false;
    for (int i = 0; i < a->n; i++) {
        const menu_item_t *x = &a->item[i], *y = &b->item[i];
        if (x->crc != y->crc || x->size != y->size || x->flags != y->flags || strcmp(x->name, y->name) ||
            strcmp(x->note, y->note))
            return false;
    }
    return true;
}

static uint8_t blob[MENU_BUF_SIZE], blob2[MENU_BUF_SIZE];
static menu_config_t cfg, got;

static void test_roundtrip(void) {
    make_max(&cfg);
    uint32_t n = menu_config_build(&cfg, blob, sizeof blob);
    CHECK(n == MENU_BLOB_MAX);
    CHECK(blob[0] == 'W' && blob[1] == 'M' && blob[2] == 'N' && blob[3] == '1');
    CHECK((uint32_t)(blob[4] | blob[5] << 8) == n);
    CHECK(crc32_update(0, blob, n - 4) == (uint32_t)(blob[n - 4] | blob[n - 3] << 8 | blob[n - 2] << 16 | (uint32_t)blob[n - 1] << 24));
    memset(&got, 0x5a, sizeof got);
    CHECK(menu_config_parse(blob, n, &got));
    CHECK(same(&cfg, &got));
    CHECK(menu_config_parse(blob, n, NULL));   // check only
    CHECK(menu_config_build(&cfg, blob2, n - 1) == 0);   // doesn't fit
    CHECK(menu_config_build(&cfg, blob2, n) == n && memcmp(blob, blob2, n) == 0);

    make_small(&cfg, "", 0);   // empty title and note, countdown off
    n = menu_config_build(&cfg, blob, sizeof blob);
    CHECK(n > 0 && menu_config_parse(blob, n, &got) && same(&cfg, &got));
    cfg.n = 0;
    n = menu_config_build(&cfg, blob, sizeof blob);
    CHECK(n == 4 + 2 + 1 + 1 + 0 + 1 + 4 && menu_config_parse(blob, n, &got) && same(&cfg, &got));
    for (int cd = 3; cd <= 60; cd += 57) {
        make_small(&cfg, "x", (uint8_t)cd);
        n = menu_config_build(&cfg, blob, sizeof blob);
        CHECK(n > 0 && menu_config_parse(blob, n, &got) && got.countdown == cd);
    }
}

// Rewrites the CRC after a change, so the test sees the field check, not the CRC check.
static void recrc(uint8_t *b, uint32_t n) {
    uint32_t c = crc32_update(0, b, n - 4);
    b[n - 4] = (uint8_t)c; b[n - 3] = (uint8_t)(c >> 8); b[n - 2] = (uint8_t)(c >> 16); b[n - 1] = (uint8_t)(c >> 24);
}

static void test_rejects(void) {
    make_small(&cfg, "wifirom", 10);
    uint32_t n = menu_config_build(&cfg, blob, sizeof blob);
    CHECK(n > 0 && menu_config_parse(blob, n, NULL));
    // Offsets in this blob: 6 countdown, 7 title_len, 8..14 title, 15 n, 16 item 0 (crc 16, size 20, flags 24,
    // name_len 25).
    CHECK(blob[7] == 7 && blob[15] == 2 && blob[25] == 13);

    memcpy(blob2, blob, n); blob2[0] = 'X'; recrc(blob2, n);
    CHECK(!menu_config_parse(blob2, n, &got));                         // bad magic
    memcpy(blob2, blob, n); blob2[n - 1] ^= 1;
    CHECK(!menu_config_parse(blob2, n, &got));                         // bad CRC
    memcpy(blob2, blob, n); blob2[10] ^= 0x20;
    CHECK(!menu_config_parse(blob2, n, &got));                         // a text byte changed: bad CRC
    CHECK(!menu_config_parse(blob, n - 1, &got));                      // length mismatch (shorter)
    CHECK(!menu_config_parse(blob, n + 1, &got));                      // (longer)
    memcpy(blob2, blob, n); blob2[4]++; recrc(blob2, n);
    CHECK(!menu_config_parse(blob2, n, &got));                         // the length field disagrees
    memcpy(blob2, blob, n); blob2[15] = 33; recrc(blob2, n);
    CHECK(!menu_config_parse(blob2, n, &got));                         // n > 32
    memcpy(blob2, blob, n); blob2[15] = 3; recrc(blob2, n);
    CHECK(!menu_config_parse(blob2, n, &got));                         // n says more items than there are
    memcpy(blob2, blob, n); blob2[15] = 1; recrc(blob2, n);
    CHECK(!menu_config_parse(blob2, n, &got));                         // ... or fewer (bytes left over)
    memcpy(blob2, blob, n); blob2[25] = 33; recrc(blob2, n);
    CHECK(!menu_config_parse(blob2, n, &got));                         // name_len 33
    memcpy(blob2, blob, n); blob2[7] = 33; recrc(blob2, n);
    CHECK(!menu_config_parse(blob2, n, &got));                         // title_len 33
    memcpy(blob2, blob, n); blob2[9] = 0; recrc(blob2, n);
    CHECK(!menu_config_parse(blob2, n, &got));                         // a NUL in the title
    static const uint8_t bad_cd[] = {1, 2, 61, 255};
    for (unsigned i = 0; i < sizeof bad_cd; i++) {
        memcpy(blob2, blob, n); blob2[6] = bad_cd[i]; recrc(blob2, n);
        CHECK(!menu_config_parse(blob2, n, &got));                     // countdown 1, 2, 61, 255
    }
    for (uint32_t k = 0; k < n; k++) CHECK(!menu_config_parse(blob, k, NULL));   // every truncation
    CHECK(!menu_config_parse(NULL, 0, NULL));

    // A note of 25 bytes (the last item's note_len, then one more byte and the CRC).
    make_small(&cfg, "t", 10);
    strcpy(cfg.item[1].note, "123456789012345678901234");   // 24: fine
    n = menu_config_build(&cfg, blob, sizeof blob);
    CHECK(n > 0 && menu_config_parse(blob, n, NULL));
    memcpy(blob2, blob, n - 4); blob2[n - 4 - 25] = 25; blob2[n - 4] = 'x'; recrc(blob2, n + 1);
    CHECK(!menu_config_parse(blob2, n + 1, NULL));   // note_len 25
    blob2[4] = (uint8_t)(n + 1); recrc(blob2, n + 1);
    CHECK(!menu_config_parse(blob2, n + 1, NULL));

    // build refuses what parse would refuse.
    make_small(&cfg, "t", 2);
    CHECK(menu_config_build(&cfg, blob, sizeof blob) == 0);
    make_small(&cfg, "t", 61);
    CHECK(menu_config_build(&cfg, blob, sizeof blob) == 0);
    make_small(&cfg, "t", 10); cfg.n = 33;
    CHECK(menu_config_build(&cfg, blob, sizeof blob) == 0);
    make_small(&cfg, "t", 10); cfg.n = -1;
    CHECK(menu_config_build(&cfg, blob, sizeof blob) == 0);
    make_small(&cfg, "t", 10); memset(cfg.item[0].note, 'n', sizeof cfg.item[0].note);   // 25 chars, no NUL
    CHECK(menu_config_build(&cfg, blob, sizeof blob) == 0);
    make_small(&cfg, "t", 10); memset(cfg.title, 'T', sizeof cfg.title);                 // 33
    CHECK(menu_config_build(&cfg, blob, sizeof blob) == 0);
}

// A blob from tools/link.py's menu_build (what webadf and the main board must also produce): the C side parses it and
// builds the same bytes back.
static void test_python_vector(void) {
    static const uint8_t v[] = {
        0x57, 0x4d, 0x4e, 0x31, 0x40, 0x00, 0x05, 0x08, 0x4d, 0x79, 0x20, 0x41, 0x6d, 0x69, 0x67, 0x61, 0x02, 0x2d,
        0x1c, 0x3b, 0x9a, 0x00, 0x00, 0x08, 0x00, 0x01, 0x05, 0x33, 0x2e, 0x32, 0x2e, 0x33, 0x08, 0x41, 0x31, 0x32,
        0x30, 0x30, 0x20, 0x48, 0x49, 0x44, 0x33, 0x22, 0x11, 0x00, 0x00, 0x04, 0x00, 0x00, 0x08, 0x4b, 0x69, 0x63,
        0x6b, 0x20, 0x31, 0x2e, 0x33, 0x00, 0x9d, 0x71, 0x18, 0xd5};
    CHECK(menu_config_parse(v, sizeof v, &got));
    CHECK(got.countdown == 5 && strcmp(got.title, "My Amiga") == 0 && got.n == 2);
    CHECK(got.item[0].crc == 0x9a3b1c2du && got.item[0].size == 524288u && got.item[0].flags == MENU_FLAG_HIDDEN);
    CHECK(strcmp(got.item[0].name, "3.2.3") == 0 && strcmp(got.item[0].note, "A1200 HI") == 0);
    CHECK(got.item[1].crc == 0x11223344u && got.item[1].size == 262144u && got.item[1].flags == 0);
    CHECK(strcmp(got.item[1].name, "Kick 1.3") == 0 && got.item[1].note[0] == 0);
    CHECK(menu_config_build(&got, blob, sizeof blob) == sizeof v && memcmp(blob, v, sizeof v) == 0);
}

// Text bytes: 0x20-0x7E and 0xA0-0xFF only, in parse and in build, in every text field.
static void test_charset(void) {
    static const uint8_t bad[] = {0x01, 0x1f, 0x7f, 0x80, 0x9f}, good[] = {0x20, 0x7e, 0xa0, 0xff};
    for (int field = 0; field < 3; field++)
        for (unsigned k = 0; k < sizeof bad + sizeof good; k++) {
            bool ok = k >= sizeof bad;
            uint8_t ch = ok ? good[k - sizeof bad] : bad[k];
            make_small(&cfg, "ab", 10);
            char *t = field == 0 ? cfg.title : field == 1 ? cfg.item[0].name : cfg.item[1].note;
            t[0] = 'x'; t[1] = (char)ch; t[2] = 0;
            uint32_t n = menu_config_build(&cfg, blob, sizeof blob);
            CHECK((n != 0) == ok);
            // The same blob built with a harmless byte, then that byte patched in (CRC redone): parse must agree.
            t[1] = 'y';
            n = menu_config_build(&cfg, blob, sizeof blob);
            CHECK(n > 0);
            uint8_t *at = memchr(blob, 'y', n);
            CHECK(at != NULL);
            if (!at) continue;
            *at = ch;
            recrc(blob, n);
            CHECK(menu_config_parse(blob, n, &got) == ok);
            if (ok) {
                const char *g = field == 0 ? got.title : field == 1 ? got.item[0].name : got.item[1].note;
                CHECK((uint8_t)g[1] == ch);
            }
        }
}

static void test_find(void) {
    make_small(&cfg, "t", 10);
    cfg.item[2] = cfg.item[0];
    strcpy(cfg.item[2].name, "copy");
    cfg.n = 3;
    CHECK(menu_config_find(&cfg, 0x11111111u, 262144u) == &cfg.item[0]);   // the first
    CHECK(menu_config_find(&cfg, 0x22222222u, 524288u) == &cfg.item[1]);
    CHECK(menu_config_find(&cfg, 0x22222222u, 262144u) == NULL);           // same crc, other size
    CHECK(menu_config_find(&cfg, 0x33333333u, 262144u) == NULL);
}

static void test_defaults_when_empty(void) {
    host_reset_flash();
    memset(&got, 0x5a, sizeof got);
    uint32_t len = 99;
    CHECK(!menu_config_load(&got));
    CHECK(got.countdown == 10 && strcmp(got.title, "wifirom") == 0 && got.n == 0);
    CHECK(menu_config_blob(&len) == NULL && len == 0);
    // Garbage in both sectors is no config either.
    memset(wifirom_sim_flash + ROM_MENU_A, 0x00, 0x1000);
    memset(wifirom_sim_flash + ROM_MENU_B, 0x42, 0x1000);
    CHECK(!menu_config_load(&got) && got.n == 0 && got.countdown == 10);
    // An invalid blob is refused, nothing written.
    host_reset_flash();
    make_small(&cfg, "t", 10);
    uint32_t n = menu_config_build(&cfg, blob, sizeof blob);
    blob[n - 1] ^= 1;
    CHECK(!menu_config_save(blob, n));
    CHECK(!menu_config_load(&got));
    CHECK(flash_host_ops() == 0);
}

static void test_save_load(void) {
    host_reset_flash();
    for (int i = 0; i < 5; i++) {   // A, B, A, ...: the newest always wins
        make_small(&cfg, i & 1 ? "odd" : "even", (uint8_t)(10 + i));
        uint32_t n = menu_config_build(&cfg, blob, sizeof blob);
        CHECK(menu_config_save(blob, n));
        CHECK(menu_config_load(&got) && same(&cfg, &got));
        uint32_t len;
        const uint8_t *b = menu_config_blob(&len);
        CHECK(b && len == n && memcmp(b, blob, n) == 0);
    }
    make_max(&cfg);
    uint32_t n = menu_config_build(&cfg, blob, sizeof blob);
    CHECK(menu_config_save(blob, n) && menu_config_load(&got) && same(&cfg, &got));
    // Neither neighbour is touched: the settings above and the firmware below.
    for (uint32_t a = ROM_MENU_A - 0x1000; a < ROM_MENU_A; a++) CHECK(wifirom_sim_flash[a] == 0xff);
    for (uint32_t a = ROM_SETTINGS_A; a < ROM_STORE_START; a++) CHECK(wifirom_sim_flash[a] == 0xff);
}

// Tear lengths: inside the record header (4, 8, 12), all but its check (12), the whole of it (16), into the blob
// and to a page's end.
static const size_t tears[] = {0, 4, 8, 12, 16, 100, 255};
#define NTEARS (sizeof tears / sizeof *tears)

// For each tear length, cut a save at every flash op in turn until one runs uncut. After a cut, the config is the old
// one or the new one (never garbage, never the defaults once one was stored), and the next save works. Done from
// both sectors (the 2nd save writes B, the 3rd A).
static void test_save_power_cut(void) {
    static menu_config_t older, newer;
    static uint8_t ob[MENU_BUF_SIZE], nb[MENU_BUF_SIZE];
    make_small(&older, "old", 5);
    make_max(&newer);
    uint32_t on = menu_config_build(&older, ob, sizeof ob), nn = menu_config_build(&newer, nb, sizeof nb);
    for (int before = 1; before <= 2; before++)
        for (unsigned t = 0; t < NTEARS; t++) {
            bool reached_end = false;
            int saw_old = 0;
            for (int k = 1; k < 100 && !reached_end; k++) {
                host_reset_flash();
                for (int i = 0; i < before; i++) CHECK(menu_config_save(ob, on));
                flash_host_cut_after(k, tears[t]);
                if (!setjmp(flash_host_cut_jmp)) {
                    CHECK(menu_config_save(nb, nn));
                    flash_host_cut_after(0, 0);
                    reached_end = true;
                }
                CHECK(menu_config_load(&got));
                bool is_old = same(&got, &older), is_new = same(&got, &newer);
                CHECK(is_old || is_new);
                if (reached_end) CHECK(is_new);
                saw_old += is_old;
                if (!reached_end) {   // the next save still works, and wins
                    CHECK(menu_config_save(nb, nn));
                    CHECK(menu_config_load(&got) && same(&got, &newer));
                    CHECK(menu_config_save(ob, on));
                    CHECK(menu_config_load(&got) && same(&got, &older));
                }
            }
            CHECK(reached_end && saw_old > 0);
        }
}

// MENU_SET's way (link.c 0x0A): pieces staged straight into flash, then a commit over what was staged.
static void test_stage_pieces(void) {
    static menu_config_t older;
    static uint8_t ob[MENU_BUF_SIZE];
    host_reset_flash();
    make_small(&older, "old", 5);
    uint32_t on = menu_config_build(&older, ob, sizeof ob);
    CHECK(menu_config_save(ob, on));
    make_max(&cfg);
    uint32_t n = menu_config_build(&cfg, blob, sizeof blob);
    // In 512-byte pieces, then in odd 100-byte ones (pages shared by two pieces), then out of order.
    static const uint32_t piece[] = {512, 100, 333};
    for (unsigned k = 0; k < 3; k++) {
        for (uint32_t pos = 0; pos < n; pos += piece[k]) {
            uint32_t len = n - pos < piece[k] ? n - pos : piece[k];
            CHECK(menu_config_stage(pos, blob + pos, len));
            if (pos + len < n) CHECK(menu_config_load(&got) && same(&got, &older));   // not yet: the old one
        }
        CHECK(menu_config_commit(n));
        CHECK(menu_config_load(&got) && same(&got, &cfg));
        CHECK(menu_config_save(ob, on));   // back to the old one for the next round
    }
    // Out of order: the last piece first (after the erase at 0), then the rest; still one blob.
    CHECK(menu_config_stage(0, blob, 512));
    CHECK(menu_config_stage(1536, blob + 1536, n - 1536));
    CHECK(menu_config_stage(512, blob + 512, 1024));
    CHECK(menu_config_commit(n) && menu_config_load(&got) && same(&got, &cfg));
    // A missing piece: commit refuses, the config in force stays.
    CHECK(menu_config_save(ob, on));
    CHECK(menu_config_stage(0, blob, 512));
    CHECK(menu_config_stage(1024, blob + 1024, n - 1024));
    CHECK(!menu_config_commit(n));
    CHECK(menu_config_load(&got) && same(&got, &older));
    // A commit with nothing staged since the last one (the spare sector holds the older record): refused.
    CHECK(menu_config_save(blob, n));
    CHECK(!menu_config_commit(n) && !menu_config_commit(on));
    CHECK(menu_config_load(&got) && same(&got, &cfg));
    // A commit of a wrong length fails the blob; a piece repeated with the same bytes is fine, with others it
    // doesn't read back.
    CHECK(menu_config_stage(0, ob, on));
    CHECK(!menu_config_commit(on - 1) && !menu_config_commit(on + 1));
    CHECK(menu_config_stage(10, ob + 10, 20));      // the same bytes again
    CHECK(menu_config_commit(on) && menu_config_load(&got) && same(&got, &older));
    CHECK(menu_config_stage(0, blob, 64));
    blob2[0] = (uint8_t)~blob[10];
    CHECK(!menu_config_stage(10, blob2, 1));        // another value over a programmed byte: no
    CHECK(menu_config_load(&got) && same(&got, &older));
    // Bounds.
    CHECK(!menu_config_stage(MENU_BUF_SIZE, blob, 1) && !menu_config_stage(MENU_BUF_SIZE - 1, blob, 2));
    CHECK(menu_config_stage(MENU_BUF_SIZE - 1, blob, 1));
    CHECK(!menu_config_commit(MENU_BUF_SIZE + 1));
}

int main(void) {
    harness_test_t t[] = {
        {"parse_roundtrip: build then parse, at the limits", test_roundtrip},
        {"parse_rejects: magic, CRC, length, n, text lengths, countdown", test_rejects},
        {"a blob from tools/link.py parses and rebuilds byte for byte", test_python_vector},
        {"text bytes: 0x20-0x7E and 0xA0-0xFF only (parse and build)", test_charset},
        {"find by {crc, size}", test_find},
        {"defaults_when_empty", test_defaults_when_empty},
        {"save + load alternate sectors, newest wins", test_save_load},
        {"save_power_cut (all ops x tear lengths, from A and B)", test_save_power_cut},
        {"staged in pieces (MENU_SET): any piece size and order, refusals", test_stage_pieces},
    };
    return run_tests(t, sizeof t / sizeof *t);
}
