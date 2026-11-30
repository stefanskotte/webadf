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
    c->trigger = MENU_TRIGGER_EITHER;
    c->hold = MENU_HOLD_DEF;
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
    c->trigger = MENU_TRIGGER_DEF;
    c->hold = MENU_HOLD_DEF;
    strcpy(c->title, title);
    c->n = 2;
    c->item[0] = (menu_item_t){.crc = 0x11111111u, .size = 262144u, .flags = 0, .name = "Workbench 1.3", .note = "A500"};
    c->item[1] = (menu_item_t){.crc = 0x22222222u, .size = 524288u, .flags = MENU_FLAG_HIDDEN, .name = "3.2.3", .note = ""};
}

static bool same(const menu_config_t *a, const menu_config_t *b) {
    if (a->countdown != b->countdown || a->trigger != b->trigger || a->hold != b->hold || strcmp(a->title, b->title) || a->n != b->n) return false;
    if (memcmp(&a->look, &b->look, sizeof a->look)) return false;
    for (int i = 0; i < a->n; i++) {
        const menu_item_t *x = &a->item[i], *y = &b->item[i];
        if (x->crc != y->crc || x->size != y->size || x->flags != y->flags || strcmp(x->name, y->name) ||
            strcmp(x->note, y->note))
            return false;
    }
    return true;
}

static uint8_t blob[MENU_BUF_SIZE], blob2[MENU_BUF_SIZE];
// The largest 'WMN3' (MENU_BLOB_MAX is the largest 'WMN4': the look's bytes more).
#define BLOB_MAX_V3 (MENU_BLOB_MAX - MENU_LOOK_BYTES)
static menu_config_t cfg, got;

static void test_roundtrip(void) {
    make_max(&cfg);
    uint32_t n = menu_config_build(&cfg, blob, sizeof blob);
    CHECK(n == BLOB_MAX_V3 - 1);   // (WMN2: the default hold; WMN3 is a byte longer)
    CHECK(blob[0] == 'W' && blob[1] == 'M' && blob[2] == 'N' && blob[3] == '2');
    CHECK(blob[6] == 60 && blob[7] == MENU_TRIGGER_EITHER);   // countdown, then the start-up trigger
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
    CHECK(n == 4 + 2 + 1 + 1 + 1 + 0 + 1 + 4 && menu_config_parse(blob, n, &got) && same(&cfg, &got));
    for (int cd = 3; cd <= 60; cd += 57) {
        make_small(&cfg, "x", (uint8_t)cd);
        n = menu_config_build(&cfg, blob, sizeof blob);
        CHECK(n > 0 && menu_config_parse(blob, n, &got) && got.countdown == cd);
    }
    for (int tr = 0; tr <= MENU_TRIGGER_ALL; tr++) {   // a bit set: right button, Help, left button, Del
        make_small(&cfg, "x", 10);
        cfg.trigger = (uint8_t)tr;
        n = menu_config_build(&cfg, blob, sizeof blob);
        CHECK(n > 0 && blob[7] == tr && menu_config_parse(blob, n, &got) && got.trigger == tr && same(&cfg, &got));
        CHECK(menu_config_blob_trigger(blob, n) == tr);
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
    // Offsets in this blob: 6 countdown, 7 trigger, 8 title_len, 9..15 title, 16 n, 17 item 0 (crc 17, size 21,
    // flags 25, name_len 26).
    CHECK(blob[7] == MENU_TRIGGER_DEF && blob[8] == 7 && blob[16] == 2 && blob[26] == 13);

    memcpy(blob2, blob, n); blob2[0] = 'X'; recrc(blob2, n);
    CHECK(!menu_config_parse(blob2, n, &got));                         // bad magic
    memcpy(blob2, blob, n); blob2[n - 1] ^= 1;
    CHECK(!menu_config_parse(blob2, n, &got));                         // bad CRC
    memcpy(blob2, blob, n); blob2[11] ^= 0x20;
    CHECK(!menu_config_parse(blob2, n, &got));                         // a text byte changed: bad CRC
    CHECK(!menu_config_parse(blob, n - 1, &got));                      // length mismatch (shorter)
    CHECK(!menu_config_parse(blob, n + 1, &got));                      // (longer)
    memcpy(blob2, blob, n); blob2[4]++; recrc(blob2, n);
    CHECK(!menu_config_parse(blob2, n, &got));                         // the length field disagrees
    memcpy(blob2, blob, n); blob2[16] = 33; recrc(blob2, n);
    CHECK(!menu_config_parse(blob2, n, &got));                         // n > 32
    memcpy(blob2, blob, n); blob2[16] = 3; recrc(blob2, n);
    CHECK(!menu_config_parse(blob2, n, &got));                         // n says more items than there are
    memcpy(blob2, blob, n); blob2[16] = 1; recrc(blob2, n);
    CHECK(!menu_config_parse(blob2, n, &got));                         // ... or fewer (bytes left over)
    memcpy(blob2, blob, n); blob2[26] = 33; recrc(blob2, n);
    CHECK(!menu_config_parse(blob2, n, &got));                         // name_len 33
    memcpy(blob2, blob, n); blob2[8] = 33; recrc(blob2, n);
    CHECK(!menu_config_parse(blob2, n, &got));                         // title_len 33
    memcpy(blob2, blob, n); blob2[10] = 0; recrc(blob2, n);
    CHECK(!menu_config_parse(blob2, n, &got));                         // a NUL in the title
    static const uint8_t bad_cd[] = {1, 2, 61, 255};
    for (unsigned i = 0; i < sizeof bad_cd; i++) {
        memcpy(blob2, blob, n); blob2[6] = bad_cd[i]; recrc(blob2, n);
        CHECK(!menu_config_parse(blob2, n, &got));                     // countdown 1, 2, 61, 255
    }
    for (unsigned t = 16; t <= MENU_TRIGGER_ALL; t++) {                // the long reset's bit (16), alone or with others
        memcpy(blob2, blob, n); blob2[7] = (uint8_t)t; recrc(blob2, n);
        CHECK(menu_config_parse(blob2, n, &got) && got.trigger == t && menu_config_blob_trigger(blob2, n) == t);
    }
    static const uint8_t bad_tr[] = {32, 0x80, 255};
    for (unsigned i = 0; i < sizeof bad_tr; i++) {
        memcpy(blob2, blob, n); blob2[7] = bad_tr[i]; recrc(blob2, n);
        CHECK(!menu_config_parse(blob2, n, &got));                     // trigger 32, 0x80, 255
    }
    memcpy(blob2, blob, n); blob2[3] = '3'; recrc(blob2, n);
    CHECK(!menu_config_parse(blob2, n, &got));                         // 'WMN3': unknown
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
    make_small(&cfg, "t", 10); cfg.trigger = 32;
    CHECK(menu_config_build(&cfg, blob, sizeof blob) == 0);
}

static bool not_absent(void *ctx, uint32_t crc, uint32_t size) { (void)size; return crc != *(uint32_t *)ctx; }

// Start-up keys (flags bits 4-7: 0 none, 1-10 F1-F10): built and parsed with the other flags, read in place (the first
// item with a key whose image is on the board counts, never a library item); 11-15 are no key; a blob with no keys has none.
static void test_start_keys(void) {
    CHECK(menu_item_key(0) == 0 && menu_item_key(1u << 4) == 1 && menu_item_key(10u << 4 | MENU_FLAG_HIDDEN) == 10);
    CHECK(menu_item_key(11u << 4) == 0 && menu_item_key(15u << 4 | 3) == 0);
    make_small(&cfg, "keys", 10);
    cfg.n = 4;
    cfg.item[0].flags = 3u << MENU_FLAG_KEY_SHIFT;                        // F3
    cfg.item[1].flags = MENU_FLAG_HIDDEN | 10u << MENU_FLAG_KEY_SHIFT;    // F10, hidden too
    cfg.item[2] = (menu_item_t){.crc = 0x33333333u, .size = 524288u, .flags = 3u << MENU_FLAG_KEY_SHIFT, .name = "dup"};
    cfg.item[3] = (menu_item_t){.crc = 0x44444444u, .size = 262144u, .flags = 12u << MENU_FLAG_KEY_SHIFT, .name = "x"};
    uint32_t n = menu_config_build(&cfg, blob, sizeof blob);
    CHECK(n > 0 && menu_config_parse(blob, n, &got) && same(&got, &cfg));
    CHECK(got.item[1].flags == (MENU_FLAG_HIDDEN | 10u << 4) && menu_item_key(got.item[1].flags) == 10);
    CHECK(menu_config_blob_hidden(blob, n, cfg.item[1].crc, cfg.item[1].size));   // the key doesn't hide or unhide
    CHECK(!menu_config_blob_hidden(blob, n, cfg.item[0].crc, cfg.item[0].size));
    uint32_t crc = 0, size = 0;
    CHECK(menu_config_blob_key(blob, n, 3, NULL, NULL, &crc, &size) && crc == cfg.item[0].crc && size == cfg.item[0].size);   // the first
    CHECK(menu_config_blob_key(blob, n, 10, NULL, NULL, &crc, &size) && crc == cfg.item[1].crc && size == cfg.item[1].size);
    for (int k = 0; k <= 15; k++)
        if (k != 3 && k != 10) CHECK(!menu_config_blob_key(blob, n, k, NULL, NULL, &crc, &size));   // 12 is no key; 0, 11+ none
    // the first whose image is on the board: an item ahead of it naming one that isn't doesn't block it
    uint32_t absent = cfg.item[0].crc;
    CHECK(menu_config_blob_key(blob, n, 3, not_absent, &absent, &crc, &size) && crc == 0x33333333u && size == 524288u);
    absent = 0x33333333u;
    CHECK(menu_config_blob_key(blob, n, 3, not_absent, &absent, &crc, &size) && crc == cfg.item[0].crc);
    absent = cfg.item[1].crc;
    CHECK(!menu_config_blob_key(blob, n, 10, not_absent, &absent, &crc, &size));
    CHECK(!menu_config_blob_key(blob, n - 1, 3, NULL, NULL, &crc, &size) && !menu_config_blob_key(NULL, 0, 3, NULL, NULL, &crc, &size));
    blob[4]--;   // a body cut short (the length field disagrees): says nothing
    CHECK(!menu_config_blob_key(blob, n, 3, NULL, NULL, &crc, &size));
    make_small(&cfg, "none", 10);
    n = menu_config_build(&cfg, blob, sizeof blob);
    for (int k = 1; k <= MENU_KEY_MAX; k++) CHECK(!menu_config_blob_key(blob, n, k, NULL, NULL, &crc, &size));
    // a library item never counts, even first
    make_small(&cfg, "lib", 10);
    cfg.item[0].flags = MENU_FLAG_LIBRARY | 4u << MENU_FLAG_KEY_SHIFT;
    cfg.item[1].flags = 4u << MENU_FLAG_KEY_SHIFT;
    n = menu_config_build(&cfg, blob, sizeof blob);
    CHECK(menu_config_blob_key(blob, n, 4, NULL, NULL, &crc, &size) && crc == cfg.item[1].crc);
    // a WMN1 blob (no trigger byte) is read past correctly too
    make_small(&cfg, "v1", 10);
    cfg.item[1].flags = 7u << MENU_FLAG_KEY_SHIFT;
    n = menu_config_build(&cfg, blob, sizeof blob);
    blob2[0] = 'W'; blob2[1] = 'M'; blob2[2] = 'N'; blob2[3] = '1';
    memcpy(blob2 + 4, blob + 4, 3);
    memcpy(blob2 + 7, blob + 8, n - 8);
    blob2[4] = (uint8_t)(n - 1); blob2[5] = (uint8_t)((n - 1) >> 8);
    recrc(blob2, n - 1);
    CHECK(menu_config_parse(blob2, n - 1, &got) && got.trigger == MENU_TRIGGER_RMB);
    CHECK(menu_config_blob_key(blob2, n - 1, 7, NULL, NULL, &crc, &size) && crc == cfg.item[1].crc);
}

// A blob from tools/link.py's menu_build (what webadf and the main board must also produce), with "trigger": 2: the C
// side parses it and builds the same bytes back.
static void test_python_vector(void) {
    static const uint8_t v[] = {
        0x57, 0x4d, 0x4e, 0x32, 0x41, 0x00, 0x05, 0x02, 0x08, 0x4d, 0x79, 0x20, 0x41, 0x6d, 0x69, 0x67, 0x61, 0x02,
        0x2d, 0x1c, 0x3b, 0x9a, 0x00, 0x00, 0x08, 0x00, 0x01, 0x05, 0x33, 0x2e, 0x32, 0x2e, 0x33, 0x08, 0x41, 0x31,
        0x32, 0x30, 0x30, 0x20, 0x48, 0x49, 0x44, 0x33, 0x22, 0x11, 0x00, 0x00, 0x04, 0x00, 0x00, 0x08, 0x4b, 0x69,
        0x63, 0x6b, 0x20, 0x31, 0x2e, 0x33, 0x00, 0x37, 0xcb, 0x8b, 0x2d};
    CHECK(menu_config_parse(v, sizeof v, &got));
    CHECK(got.countdown == 5 && got.trigger == MENU_TRIGGER_HELP && strcmp(got.title, "My Amiga") == 0 && got.n == 2);
    CHECK(got.item[0].crc == 0x9a3b1c2du && got.item[0].size == 524288u && got.item[0].flags == MENU_FLAG_HIDDEN);
    CHECK(strcmp(got.item[0].name, "3.2.3") == 0 && strcmp(got.item[0].note, "A1200 HI") == 0);
    CHECK(got.item[1].crc == 0x11223344u && got.item[1].size == 262144u && got.item[1].flags == 0);
    CHECK(strcmp(got.item[1].name, "Kick 1.3") == 0 && got.item[1].note[0] == 0);
    CHECK(menu_config_build(&got, blob, sizeof blob) == sizeof v && memcmp(blob, v, sizeof v) == 0);
    CHECK(menu_config_blob_trigger(v, sizeof v) == MENU_TRIGGER_HELP);
    CHECK(menu_config_blob_hidden(v, sizeof v, 0x9a3b1c2du, 524288u) && !menu_config_blob_hidden(v, sizeof v, 0x11223344u, 262144u));
}

// The same config as an older main board or webadf sends it: 'WMN1', no trigger byte. It parses (trigger: the right
// button, the default), is read in place the same way, and builds back as 'WMN2'.
static void test_wmn1_still_parses(void) {
    static const uint8_t v[] = {
        0x57, 0x4d, 0x4e, 0x31, 0x40, 0x00, 0x05, 0x08, 0x4d, 0x79, 0x20, 0x41, 0x6d, 0x69, 0x67, 0x61, 0x02, 0x2d,
        0x1c, 0x3b, 0x9a, 0x00, 0x00, 0x08, 0x00, 0x01, 0x05, 0x33, 0x2e, 0x32, 0x2e, 0x33, 0x08, 0x41, 0x31, 0x32,
        0x30, 0x30, 0x20, 0x48, 0x49, 0x44, 0x33, 0x22, 0x11, 0x00, 0x00, 0x04, 0x00, 0x00, 0x08, 0x4b, 0x69, 0x63,
        0x6b, 0x20, 0x31, 0x2e, 0x33, 0x00, 0x9d, 0x71, 0x18, 0xd5};
    memset(&got, 0x5a, sizeof got);
    CHECK(menu_config_parse(v, sizeof v, &got) && menu_config_parse(v, sizeof v, NULL));
    CHECK(got.countdown == 5 && got.trigger == MENU_TRIGGER_RMB && strcmp(got.title, "My Amiga") == 0 && got.n == 2);
    CHECK(got.item[0].crc == 0x9a3b1c2du && got.item[0].flags == MENU_FLAG_HIDDEN && strcmp(got.item[0].note, "A1200 HI") == 0);
    CHECK(strcmp(got.item[1].name, "Kick 1.3") == 0 && got.item[1].size == 262144u);
    CHECK(menu_config_blob_trigger(v, sizeof v) == MENU_TRIGGER_RMB);
    CHECK(menu_config_blob_hidden(v, sizeof v, 0x9a3b1c2du, 524288u) && !menu_config_blob_hidden(v, sizeof v, 0x11223344u, 262144u));
    uint32_t n = menu_config_build(&got, blob, sizeof blob);
    CHECK(n == sizeof v + 1 && blob[3] == '2' && blob[7] == MENU_TRIGGER_RMB);
    CHECK(menu_config_parse(blob, n, &cfg) && same(&cfg, &got));
    // WMN1's own checks still apply: a bad CRC, a cut, a countdown out of range.
    memcpy(blob2, v, sizeof v); blob2[sizeof v - 1] ^= 1;
    CHECK(!menu_config_parse(blob2, sizeof v, NULL));
    for (uint32_t k = 0; k < sizeof v; k++) CHECK(!menu_config_parse(v, k, NULL));
    memcpy(blob2, v, sizeof v); blob2[6] = 2; recrc(blob2, sizeof v);
    CHECK(!menu_config_parse(blob2, sizeof v, NULL));
    // The largest WMN1 blob (one byte under WMN2's largest) parses too.
    make_max(&cfg);
    n = menu_config_build(&cfg, blob, sizeof blob);
    CHECK(n == BLOB_MAX_V3 - 1);   // (WMN2: the default hold; WMN3 is a byte longer)
    memcpy(blob2, blob, 7);
    memcpy(blob2 + 7, blob + 8, n - 8);   // the trigger byte out
    blob2[3] = '1'; blob2[4] = (uint8_t)(n - 1); blob2[5] = (uint8_t)((n - 1) >> 8);
    recrc(blob2, n - 1);
    CHECK(menu_config_parse(blob2, n - 1, &got) && got.trigger == MENU_TRIGGER_RMB && got.n == MENU_ITEMS_MAX);
    got.trigger = cfg.trigger;
    CHECK(same(&cfg, &got));
}

// The trigger read in place (romswitch.c, at every reset): no blob, or one that isn't a menu blob, is the default.
static void test_blob_trigger(void) {
    CHECK(menu_config_blob_trigger(NULL, 0) == MENU_TRIGGER_DEF && MENU_TRIGGER_DEF == MENU_TRIGGER_RMB);
    make_small(&cfg, "t", 10);
    cfg.trigger = MENU_TRIGGER_OFF;
    uint32_t n = menu_config_build(&cfg, blob, sizeof blob);
    CHECK(menu_config_blob_trigger(blob, n) == MENU_TRIGGER_OFF);
    CHECK(menu_config_blob_trigger(blob, 5) == MENU_TRIGGER_DEF);   // too short to be one
    blob[0] = 'X';
    CHECK(menu_config_blob_trigger(blob, n) == MENU_TRIGGER_DEF);
    // and the stored one, through the flash record
    host_reset_flash();
    uint32_t len;
    const uint8_t *b = menu_config_blob(&len);
    CHECK(!b && menu_config_blob_trigger(b, len) == MENU_TRIGGER_DEF);
    cfg.trigger = MENU_TRIGGER_EITHER;
    n = menu_config_build(&cfg, blob, sizeof blob);
    CHECK(menu_config_save(blob, n));
    b = menu_config_blob(&len);
    CHECK(b && menu_config_blob_trigger(b, len) == MENU_TRIGGER_EITHER);
    CHECK(menu_config_load(&got) && got.trigger == MENU_TRIGGER_EITHER);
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
    CHECK(got.countdown == 10 && got.trigger == MENU_TRIGGER_DEF && strcmp(got.title, "wifirom") == 0 && got.n == 0);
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

// Library items (flag bit 1): board items first, then the ROM: library's, flags kept byte for byte; the in-place
// readers (hidden, trigger) don't trip over them; 32 in all still fits.
static void test_library_items(void) {
    make_small(&cfg, "lib", 10);
    cfg.n = 4;
    cfg.item[2] = (menu_item_t){.crc = 0x33333333u, .size = 524288u, .flags = MENU_FLAG_LIBRARY, .name = "Kickstart 3.1", .note = ""};
    cfg.item[3] = (menu_item_t){.crc = 0x44444444u, .size = 262144u, .flags = MENU_FLAG_LIBRARY, .name = "1.3", .note = "mine"};
    uint32_t n = menu_config_build(&cfg, blob, sizeof blob);
    CHECK(n > 0);
    memset(&got, 0x5a, sizeof got);
    CHECK(menu_config_parse(blob, n, &got) && same(&got, &cfg));
    CHECK(got.item[2].flags == MENU_FLAG_LIBRARY && got.item[3].flags == MENU_FLAG_LIBRARY && got.item[0].flags == 0);
    CHECK(menu_config_find(&got, 0x44444444u, 262144u) == &got.item[3]);
    CHECK(!menu_config_blob_hidden(blob, n, 0x33333333u, 524288u));
    CHECK(menu_config_blob_hidden(blob, n, 0x22222222u, 524288u));   // the board's hidden item still read past them
    CHECK(menu_config_blob_trigger(blob, n) == MENU_TRIGGER_DEF);
    make_max(&cfg);   // 32 in all, the second half library items
    for (int i = 16; i < MENU_ITEMS_MAX; i++) cfg.item[i].flags = MENU_FLAG_LIBRARY;
    n = menu_config_build(&cfg, blob, sizeof blob);
    CHECK(n == BLOB_MAX_V3 - 1 && menu_config_parse(blob, n, &got) && same(&got, &cfg));
}

// WMN3: the long reset's hold. Written only for a hold other than the default (else WMN2, as older adapters read).
static void test_hold(void) {
    make_max(&cfg);
    cfg.trigger = MENU_TRIGGER_LONG | MENU_TRIGGER_RMB;
    uint32_t n = menu_config_build(&cfg, blob, sizeof blob);
    CHECK(n == BLOB_MAX_V3 - 1 && blob[3] == '2' && menu_config_blob_hold(blob, n) == MENU_HOLD_DEF);
    for (uint8_t h = MENU_HOLD_MIN; h <= MENU_HOLD_MAX; h++) {
        if (h == MENU_HOLD_DEF) continue;
        cfg.hold = h;
        n = menu_config_build(&cfg, blob, sizeof blob);
        CHECK(n == BLOB_MAX_V3 && blob[3] == '3' && blob[8] == h);   // the largest blob before the look
        CHECK(menu_config_parse(blob, n, &got) && same(&got, &cfg) && got.hold == h);
        CHECK(menu_config_blob_hold(blob, n) == h && menu_config_blob_trigger(blob, n) == cfg.trigger);
        CHECK(menu_config_blob_hidden(blob, n, cfg.item[0].crc, cfg.item[0].size));   // the body past the hold byte
    }
    for (int bad = 0; bad < 4; bad++) {
        static const uint8_t hb[] = {0, 9, 101, 255};
        cfg.hold = hb[bad];
        CHECK(menu_config_build(&cfg, blob, sizeof blob) == 0);
        cfg.hold = 30;
        n = menu_config_build(&cfg, blob, sizeof blob);
        blob[8] = hb[bad]; recrc(blob, n);
        CHECK(!menu_config_parse(blob, n, NULL) && menu_config_blob_hold(blob, n) == MENU_HOLD_DEF);
    }
    make_small(&cfg, "t", 10);
    cfg.hold = 30;
    n = menu_config_build(&cfg, blob, sizeof blob);
    for (uint32_t k = 0; k < n; k++) CHECK(!menu_config_parse(blob, k, NULL));   // every truncation
    CHECK(menu_config_blob_hold(NULL, 0) == MENU_HOLD_DEF);
    menu_config_defaults(&got);
    CHECK(got.hold == MENU_HOLD_DEF);
}

// WMN4: the look (layout, show bits, 4 colours) after the hold byte. Written only when the look isn't the default (the
// lowest version that holds the config: WMN2, WMN3 for a hold alone), read back whole and in place.
static void test_look(void) {
    make_max(&cfg);   // memset: the default look
    uint32_t n = menu_config_build(&cfg, blob, sizeof blob);
    CHECK(n == BLOB_MAX_V3 - 1 && blob[3] == '2');
    menu_look_t lk;
    memset(&lk, 0x5a, sizeof lk);
    menu_config_blob_look(blob, n, &lk);
    CHECK(menu_look_is_default(&lk) && lk.layout == 0 && lk.hide == 0 && !lk.colour[0] && !lk.colour[3]);
    menu_config_defaults(&got);
    CHECK(menu_look_is_default(&got.look) && menu_look_colour(&got.look, 0) == 0x0aaa && menu_look_colour(&got.look, 1) == 0 &&
          menu_look_colour(&got.look, 2) == 0x0fff && menu_look_colour(&got.look, 3) == 0x068b &&
          menu_look_shows(&got.look) == MENU_SHOW_ALL);
    // The defaults given as colours: still the default look, still WMN2 (set_colour keeps them 0; so does a SET bit with
    // the default's value, which build resolves).
    for (int i = 0; i < 4; i++) menu_look_set_colour(&cfg.look, i, menu_look_colour(&got.look, i));
    CHECK(!cfg.look.colour[0] && !cfg.look.colour[1] && !cfg.look.colour[2] && !cfg.look.colour[3]);
    cfg.look.colour[2] = MENU_COLOUR_SET | 0x0fff;
    CHECK(menu_look_is_default(&cfg.look) && menu_config_build(&cfg, blob, sizeof blob) == n && blob[3] == '2');
    cfg.look.colour[2] = 0;
    // A hold alone: WMN3.
    cfg.hold = 30;
    CHECK(menu_config_build(&cfg, blob, sizeof blob) == BLOB_MAX_V3 && blob[3] == '3');
    cfg.hold = MENU_HOLD_DEF;
    // Each part of the look on its own makes it WMN4, the hold byte there (the default's), the largest blob of all.
    for (int part = 0; part < 7; part++) {
        make_max(&cfg);
        cfg.trigger = MENU_TRIGGER_LONG | MENU_TRIGGER_HELP;
        switch (part) {
        case 0: cfg.look.layout = MENU_LAYOUT_ICONS; break;
        case 1: menu_look_set_shows(&cfg.look, MENU_SHOW_HINTS); break;      // the notes off
        case 2: menu_look_set_shows(&cfg.look, 0); break;                     // both off
        case 3: menu_look_set_colour(&cfg.look, 0, 0x005a); break;            // Workbench 1.3's background
        case 4: menu_look_set_colour(&cfg.look, 1, 0x0fff); break;
        case 5: menu_look_set_colour(&cfg.look, 3, 0x0000); break;            // the accent black
        default:   // all of it: icons, hints only, Workbench 1.3's colours
            cfg.look.layout = MENU_LAYOUT_ICONS;
            menu_look_set_shows(&cfg.look, MENU_SHOW_HINTS);
            menu_look_set_colour(&cfg.look, 0, 0x005a); menu_look_set_colour(&cfg.look, 1, 0x0fff);
            menu_look_set_colour(&cfg.look, 2, 0x0002); menu_look_set_colour(&cfg.look, 3, 0x0f80);
            cfg.hold = 100;
        }
        CHECK(!menu_look_is_default(&cfg.look));
        n = menu_config_build(&cfg, blob, sizeof blob);
        CHECK(n == MENU_BLOB_MAX && blob[3] == '4' && (uint32_t)(blob[4] | blob[5] << 8) == n);
        CHECK(blob[6] == 60 && blob[7] == cfg.trigger && blob[8] == cfg.hold);   // countdown, trigger, the hold always
        CHECK(blob[9] == cfg.look.layout && blob[10] == menu_look_shows(&cfg.look));
        for (int i = 0; i < 4; i++) CHECK((blob[11 + 2 * i] | blob[12 + 2 * i] << 8) == menu_look_colour(&cfg.look, i));
        CHECK(blob[19] == MENU_TITLE_MAX);   // the title follows the look
        CHECK(menu_config_parse(blob, n, &got) && same(&got, &cfg));
        menu_config_blob_look(blob, n, &lk);
        CHECK(!memcmp(&lk, &cfg.look, sizeof lk));
        // the readers in place see past the look
        CHECK(menu_config_blob_trigger(blob, n) == cfg.trigger && menu_config_blob_hold(blob, n) == cfg.hold);
        CHECK(menu_config_blob_hidden(blob, n, cfg.item[0].crc, cfg.item[0].size) &&
              !menu_config_blob_hidden(blob, n, cfg.item[1].crc, cfg.item[1].size));
        // and it builds back byte for byte
        CHECK(menu_config_build(&got, blob2, sizeof blob2) == n && !memcmp(blob, blob2, n));
    }
    CHECK(menu_config_build(&cfg, blob, n - 1) == 0);   // one byte short of room: refused
    // A WMN4 whose look is the default's values (another writer's): parses to the default look, builds back as WMN2.
    make_small(&cfg, "t", 10);
    cfg.look.layout = MENU_LAYOUT_ICONS;
    n = menu_config_build(&cfg, blob, sizeof blob);
    blob[9] = 0; recrc(blob, n);
    CHECK(menu_config_parse(blob, n, &got) && menu_look_is_default(&got.look) && !got.look.layout);
    CHECK(menu_config_build(&got, blob2, sizeof blob2) == n - MENU_LOOK_BYTES - 1 && blob2[3] == '2');
    // Bytes out of range: the blob is refused, and read in place the look is the default.
    static const struct { int at; uint8_t v; } bad[] = {
        {9, 2}, {9, 0xff},                 // layout 2
        {10, 4}, {10, 0x80},               // a show bit unknown
        {12, 0x10}, {18, 0xf0},            // a colour over $FFF (its high byte)
        {8, 9}, {8, 101},                  // the hold, as in WMN3
    };
    make_small(&cfg, "t", 10);
    cfg.look.layout = MENU_LAYOUT_ICONS;
    menu_look_set_colour(&cfg.look, 3, 0x0f80);
    n = menu_config_build(&cfg, blob, sizeof blob);
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) {
        memcpy(blob2, blob, n); blob2[bad[i].at] = bad[i].v; recrc(blob2, n);
        CHECK(!menu_config_parse(blob2, n, &got) && !menu_config_parse(blob2, n, NULL));
        if (bad[i].at != 8) {
            menu_config_blob_look(blob2, n, &lk);
            CHECK(menu_look_is_default(&lk));
        }
    }
    for (uint32_t k = 0; k < n; k++) CHECK(!menu_config_parse(blob, k, NULL));   // every truncation
    memcpy(blob2, blob, n); blob2[3] = '5'; recrc(blob2, n);
    CHECK(!menu_config_parse(blob2, n, NULL));                                   // 'WMN5': unknown
    menu_config_blob_look(blob2, n, &lk);
    CHECK(menu_look_is_default(&lk));
    menu_config_blob_look(NULL, 0, &lk);
    CHECK(menu_look_is_default(&lk));
    // An older version's blob, its magic changed to WMN4 without the look's bytes: not a WMN4 (the body is short).
    cfg.look = (menu_look_t){0};
    cfg.hold = 30;
    n = menu_config_build(&cfg, blob, sizeof blob);
    memcpy(blob2, blob, n); blob2[3] = '4'; recrc(blob2, n);
    CHECK(!menu_config_parse(blob2, n, NULL));
    // Build refuses a look out of range: a layout, a hide bit, a colour's stray bit.
    make_small(&cfg, "t", 10);
    cfg.look.layout = 2;
    CHECK(menu_config_build(&cfg, blob, sizeof blob) == 0);
    cfg.look.layout = 0; cfg.look.hide = 4;
    CHECK(menu_config_build(&cfg, blob, sizeof blob) == 0);
    cfg.look.hide = 0; cfg.look.colour[1] = 0x1000;
    CHECK(menu_config_build(&cfg, blob, sizeof blob) == 0);
    cfg.look.colour[1] = MENU_COLOUR_SET | 0x0123;
    CHECK(menu_config_build(&cfg, blob, sizeof blob) > 0 && blob[3] == '4');
}

int main(void) {
    harness_test_t t[] = {
        {"parse_roundtrip: build then parse, at the limits", test_roundtrip},
        {"parse_rejects: magic, CRC, length, n, text lengths, countdown", test_rejects},
        {"a blob from tools/link.py parses and rebuilds byte for byte", test_python_vector},
        {"a WMN1 blob (older main boards, webadf) still parses: trigger = the right button", test_wmn1_still_parses},
        {"the start-up trigger read in place", test_blob_trigger},
        {"WMN3: the long reset's hold (1-10 s), only when not the default", test_hold},
        {"WMN4: the look (layout, show, colours), only when not the default; lowest version; refusals", test_look},
        {"text bytes: 0x20-0x7E and 0xA0-0xFF only (parse and build)", test_charset},
        {"find by {crc, size}", test_find},
        {"start-up keys (flags bits 4-7) build, parse and read in place; the first on the board counts", test_start_keys},
        {"library items (flag bit 1) parse, build and read in place", test_library_items},
        {"defaults_when_empty", test_defaults_when_empty},
        {"save + load alternate sectors, newest wins", test_save_load},
        {"save_power_cut (all ops x tear lengths, from A and B)", test_save_power_cut},
        {"staged in pieces (MENU_SET): any piece size and order, refusals", test_stage_pieces},
    };
    return run_tests(t, sizeof t / sizeof *t);
}
