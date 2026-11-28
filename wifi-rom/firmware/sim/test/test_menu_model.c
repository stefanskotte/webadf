// Host tests for the boot menu's model (menu_model.c) and the stepping the banner shares (rom_step.h).
#include <string.h>
#include "harness.h"
#include "menu_config.h"
#include "menu_geometry.h"
#include "menu_model.h"
#include "rom_listed.h"
#include "rom_step.h"

#define K_UP 0x4c
#define K_DOWN 0x4d
#define K_RETURN 0x44
#define K_ESC 0x45
#define K_D 0x22
#define K_HELP 0x5f

static rom_entry_t ent[32];
static menu_config_t cfg;
static menu_t m;

// n servable images in "menu order": version 40.<i> unless noted, crc 0x1000 + i, 256 KB.
static void make_entries(int n) {
    memset(ent, 0, sizeof ent);
    for (int i = 0; i < n; i++)
        ent[i] = (rom_entry_t){.offset = 0x100000u + 0x41000u * (uint32_t)i, .size = 256u * 1024u, .crc32 = 0x1000u + (uint32_t)i,
                               .ver = 40, .rev = (uint16_t)(60 + i), .kick = true};
}
static void make_cfg(uint8_t countdown) {
    menu_config_defaults(&cfg);
    cfg.countdown = countdown;
}
static void hide(int i) { cfg.item[cfg.n++] = (menu_item_t){.crc = ent[i].crc32, .size = ent[i].size, .flags = MENU_FLAG_HIDDEN}; }
static int hl_entry(void) { return menu_chosen(&m); }
static void click_row(int row, uint32_t t, menu_action_t *a) { *a = menu_click(&m, MENU_ROW_X + 40, (uint16_t)(MENU_ROW_Y + row * MENU_ROW_H + 3), t); }

static void test_start_from_banner(void) {
    make_entries(5); make_cfg(10);
    menu_init(&m, ent, 5, &cfg, 1, 0, 3);          // default 1, running 0, the banner was showing 3
    CHECK(m.nrows == 5 && hl_entry() == 3);
}
static void test_start_from_link(void) {
    make_entries(5); make_cfg(10);
    menu_init(&m, ent, 5, &cfg, 1, 2, 2);          // a RESTART: the caller passes the running image
    CHECK(hl_entry() == 2);
    menu_init(&m, ent, 5, &cfg, 1, 2, -1);         // no start: the default
    CHECK(hl_entry() == 1);
    CHECK(menu_row_is_default(&m, 1) && !menu_row_is_default(&m, 0) && menu_row_is_running(&m, 2));
}
static void test_hidden(void) {
    make_entries(5); make_cfg(10);
    hide(1); hide(3);
    menu_init(&m, ent, 5, &cfg, 3, 0, 0);          // 3 is hidden but it is the default: shown
    CHECK(m.nrows == 4 && m.row[0] == 0 && m.row[1] == 2 && m.row[2] == 3 && m.row[3] == 4);
    menu_init(&m, ent, 5, &cfg, 0, 0, 1);          // start on a hidden image: not a row, so the default's
    CHECK(m.nrows == 3 && hl_entry() == 0);
    ent[2].size = 100;                              // not servable in this role: not shown either
    menu_init(&m, ent, 5, &cfg, 0, 0, 0);
    CHECK(m.nrows == 2 && m.row[1] == 4);
}
static void test_unknown_items(void) {
    make_entries(3); make_cfg(10);
    cfg.item[cfg.n++] = (menu_item_t){.crc = 0xdeadbeef, .size = 4, .flags = MENU_FLAG_HIDDEN, .name = "ghost"};
    cfg.item[cfg.n++] = (menu_item_t){.crc = ent[1].crc32, .size = ent[1].size + 4, .flags = MENU_FLAG_HIDDEN, .name = "wrong size"};
    menu_init(&m, ent, 3, &cfg, 0, 0, 0);
    CHECK(m.nrows == 3 && strcmp(menu_row_name(&m, 1), "Kickstart 3.1") == 0);
}
static void test_names(void) {
    make_entries(3); make_cfg(10);
    cfg.item[cfg.n++] = (menu_item_t){.crc = ent[0].crc32, .size = ent[0].size, .name = "My ROM", .note = "A500"};
    cfg.item[cfg.n++] = (menu_item_t){.crc = ent[1].crc32, .size = ent[1].size, .note = "only a note"};
    ent[2].kick = false;
    menu_init(&m, ent, 3, &cfg, 0, 0, 0);
    CHECK(!strcmp(menu_row_name(&m, 0), "My ROM") && !strcmp(menu_row_note(&m, 0), "A500"));
    CHECK(!strcmp(menu_row_name(&m, 1), "Kickstart 3.1") && !strcmp(menu_row_note(&m, 1), "only a note"));
    CHECK(!strcmp(menu_row_name(&m, 2), "ROM image") && !strcmp(menu_row_note(&m, 2), ""));
    ent[1].ver = 99;
    CHECK(!strcmp(menu_row_name(&m, 1), "Kickstart"));
    menu_init(&m, ent, 3, NULL, 0, 0, 0);          // no config at all
    CHECK(m.nrows == 3 && !strcmp(menu_row_note(&m, 0), "") && menu_countdown_secs(&m) == 10);
}
static void test_scroll(void) {
    make_entries(20); make_cfg(0);
    menu_init(&m, ent, 20, &cfg, 0, 0, 0);
    CHECK(m.top == 0);
    for (int k = 1; k <= 15; k++) {
        CHECK(menu_key(&m, K_DOWN) == MA_REDRAW);
        CHECK(m.hl == k && m.hl >= m.top && m.hl < m.top + MENU_ROWS_VISIBLE);
    }
    CHECK(m.top == 4);
    for (int k = 0; k < 15; k++) menu_key(&m, K_UP);
    CHECK(m.hl == 0 && m.top == 0);
    menu_key(&m, K_UP);                             // wraps to the last row
    CHECK(m.hl == 19 && m.top == 8);
    menu_key(&m, K_DOWN);
    CHECK(m.hl == 0 && m.top == 0);
    menu_init(&m, ent, 20, &cfg, 0, 0, 17);         // starting low in the list shows it
    CHECK(m.hl == 17 && m.top == 6);
}
static void test_digit(void) {
    make_entries(5); make_cfg(0);
    hide(1);
    menu_init(&m, ent, 5, &cfg, 0, 0, 0);
    CHECK(menu_key(&m, 0x03) == MA_REDRAW);         // '3': the third visible row = entry 3
    CHECK(hl_entry() == 3);
    CHECK(menu_key(&m, 0x09) == MA_NONE && hl_entry() == 3);   // '9': no such row
    CHECK(menu_key(&m, 0x1e) == MA_REDRAW && hl_entry() == 2); // keypad 2
    CHECK(menu_key(&m, 0x01) == MA_REDRAW && hl_entry() == 0);
}
static void test_return(void) {
    make_entries(4); make_cfg(0);
    menu_init(&m, ent, 4, &cfg, 1, 0, 2);
    CHECK(menu_key(&m, K_RETURN) == MA_BOOT && menu_chosen(&m) == 2 && m.default_idx == 1);
    CHECK(menu_key(&m, 0x43) == MA_BOOT);           // keypad Enter
}
static void test_d(void) {
    make_entries(4); make_cfg(0);
    menu_init(&m, ent, 4, &cfg, 1, 0, 2);
    // Set default moves the star and the menu stays: a redraw, not an ending; again on the same row: nothing
    CHECK(menu_key(&m, K_D) == MA_REDRAW && m.default_idx == 2 && menu_row_is_default(&m, m.hl));
    CHECK(menu_key(&m, K_D) == MA_NONE && m.default_idx == 2);
    CHECK(menu_key(&m, K_UP) == MA_REDRAW && menu_key(&m, K_RETURN) == MA_BOOT && menu_chosen(&m) == 1 && m.default_idx == 2);
}
static void test_esc(void) {
    make_entries(4); make_cfg(0);
    menu_init(&m, ent, 4, &cfg, 1, 0, 2);
    CHECK(menu_key(&m, K_ESC) == MA_CANCEL);
}
static void test_countdown_boots(void) {
    make_entries(4); make_cfg(10);
    menu_init(&m, ent, 4, &cfg, 1, 0, 2);
    CHECK(menu_countdown_secs(&m) == 10);
    CHECK(menu_tick(&m, 5000) == MA_NONE);          // baseline
    CHECK(menu_tick(&m, 5400) == MA_NONE);          // still 10 s on the display (9.6 rounds up)
    CHECK(menu_tick(&m, 6500) == MA_REDRAW && menu_countdown_secs(&m) == 9);
    CHECK(menu_tick(&m, 14999) == MA_REDRAW && menu_countdown_secs(&m) == 1);
    CHECK(menu_tick(&m, 15000) == MA_BOOT && menu_chosen(&m) == 2 && m.default_idx == 1);
    CHECK(menu_tick(&m, 16000) == MA_NONE);         // once
    // The clock wraps.
    menu_init(&m, ent, 4, &cfg, 1, 0, 2);
    menu_tick(&m, 0xfffffc00u);
    CHECK(menu_tick(&m, 0xfffffc00u + 10000u) == MA_BOOT);
    // A long gap between ticks boots too.
    menu_init(&m, ent, 4, &cfg, 1, 0, 2);
    menu_tick(&m, 0);
    CHECK(menu_tick(&m, 100000) == MA_BOOT);
}
static void test_stops(void) {
    make_entries(4); make_cfg(10);
    menu_init(&m, ent, 4, &cfg, 1, 0, 2);
    menu_tick(&m, 0);
    CHECK(menu_key(&m, 0x5f) == MA_REDRAW && menu_countdown_secs(&m) == 0);   // Help: ignored, but a key
    CHECK(menu_tick(&m, 60000) == MA_NONE);
    CHECK(menu_key(&m, K_HELP) == MA_NONE);         // nothing left to redraw
    for (int mode = 0; mode < 3; mode++) {
        menu_init(&m, ent, 4, &cfg, 1, 0, 2);
        menu_tick(&m, 0);
        menu_action_t a = mode == 0 ? menu_key(&m, K_DOWN) : mode == 1 ? menu_click(&m, 5, 190, 100) : menu_key(&m, 0x77);
        CHECK(a == MA_REDRAW);
        CHECK(menu_tick(&m, 200000) == MA_NONE);
    }
    // A key-up (the key that opened the menu being released) is not input.
    menu_init(&m, ent, 4, &cfg, 1, 0, 2);
    CHECK(menu_key(&m, 0x5f | 0x80) == MA_NONE && menu_countdown_secs(&m) == 10);
}
static void test_countdown_off(void) {
    make_entries(4); make_cfg(0);
    menu_init(&m, ent, 4, &cfg, 1, 0, 2);
    CHECK(menu_countdown_secs(&m) == 0);
    menu_tick(&m, 0);
    CHECK(menu_tick(&m, 1000000) == MA_NONE);
}
static void test_double_click(void) {
    make_entries(5); make_cfg(10);
    menu_init(&m, ent, 5, &cfg, 0, 0, 0);
    menu_action_t a;
    click_row(2, 1000, &a);
    CHECK(a == MA_REDRAW && hl_entry() == 2 && menu_countdown_secs(&m) == 0);
    click_row(2, 1400, &a);
    CHECK(a == MA_BOOT && hl_entry() == 2);         // exactly 400 ms
    menu_init(&m, ent, 5, &cfg, 0, 0, 0);
    click_row(2, 1000, &a);
    click_row(2, 1401, &a);
    CHECK(a == MA_NONE);                            // too slow: a single click again (already highlighted)
    click_row(3, 1500, &a);
    click_row(2, 1600, &a);
    CHECK(a == MA_REDRAW);                          // a different row between: no double
    click_row(2, 1700, &a);
    CHECK(a == MA_BOOT);
    click_row(7, 1800, &a);                         // below the last row: nothing, and it breaks a double click
    CHECK(a == MA_NONE && hl_entry() == 2);
    // The wrapping clock.
    menu_init(&m, ent, 5, &cfg, 0, 0, 0);
    click_row(1, 0xfffffff0u, &a);
    click_row(1, 0x20u, &a);
    CHECK(a == MA_BOOT);
}
static void test_click_scrolled(void) {
    make_entries(20); make_cfg(0);
    menu_init(&m, ent, 20, &cfg, 0, 0, 15);         // top = 4
    menu_action_t a;
    click_row(0, 10, &a);
    CHECK(hl_entry() == 4 && a == MA_REDRAW);
    click_row(11, 5000, &a);
    CHECK(hl_entry() == 15);
}
static void test_buttons(void) {
    make_entries(4); make_cfg(0);
    menu_init(&m, ent, 4, &cfg, 1, 0, 2);
    int cx = MENU_BTN_X + MENU_BTN_W / 2;
    CHECK(menu_click(&m, cx, MENU_BTN_BOOT_Y + 5, 0) == MA_BOOT && menu_chosen(&m) == 2);
    CHECK(menu_click(&m, cx, MENU_BTN_DEFAULT_Y + 5, 0) == MA_REDRAW && m.default_idx == 2);
    CHECK(menu_click(&m, cx, MENU_BTN_CANCEL_Y + 5, 0) == MA_CANCEL);
    // Edges: first and last pixel are in, the next is out.
    CHECK(menu_click(&m, MENU_BTN_X, MENU_BTN_BOOT_Y, 0) == MA_BOOT);
    CHECK(menu_click(&m, MENU_BTN_X + MENU_BTN_W - 1, MENU_BTN_BOOT_Y + MENU_BTN_H - 1, 0) == MA_BOOT);
    CHECK(menu_click(&m, MENU_BTN_X + MENU_BTN_W, MENU_BTN_BOOT_Y, 0) == MA_NONE);
    CHECK(menu_click(&m, MENU_BTN_X, MENU_BTN_BOOT_Y + MENU_BTN_H, 0) == MA_NONE);   // the gap between buttons
}
static void test_geometry(void) {
    // The rectangles fit the screen and don't overlap.
    CHECK(MENU_LIST_X + MENU_LIST_W <= MENU_BTN_X);
    CHECK(MENU_BTN_X + MENU_BTN_W <= MENU_SCREEN_W);
    CHECK(MENU_ROW_X + MENU_ROW_W <= MENU_LIST_X + MENU_LIST_W && MENU_ROW_Y + MENU_ROWS_VISIBLE * MENU_ROW_H <= MENU_LIST_Y + MENU_LIST_H);
    CHECK(MENU_NOTE_X + 24 * MENU_CHAR_W == MENU_ROW_X + MENU_ROW_W);
    CHECK(MENU_BTN_BOOT_Y + MENU_BTN_H <= MENU_BTN_DEFAULT_Y && MENU_BTN_DEFAULT_Y + MENU_BTN_H <= MENU_BTN_CANCEL_Y);
    CHECK(MENU_BTN_CANCEL_Y + MENU_BTN_H <= MENU_LIST_Y + MENU_LIST_H);
    CHECK(MENU_LIST_Y + MENU_LIST_H <= MENU_STATUS_Y && MENU_STATUS_Y + MENU_STATUS_H <= MENU_HINT_Y && MENU_HINT_Y + MENU_HINT_H <= MENU_SCREEN_H);
    CHECK(MENU_TITLE_Y + MENU_TITLE_H <= MENU_LIST_Y);
    // the scroll arrows: inside the list box's bevel, right of the rows, within the rows' lines, apart
    CHECK(MENU_ARROW_X >= MENU_ROW_X + MENU_ROW_W && MENU_ARROW_X + MENU_ARROW_W <= MENU_LIST_X + MENU_LIST_W - 2);
    CHECK(MENU_ARROW_UP_Y >= MENU_ROW_Y && MENU_ARROW_UP_Y + MENU_ARROW_H <= MENU_ARROW_DOWN_Y);
    CHECK(MENU_ARROW_DOWN_Y + MENU_ARROW_H <= MENU_ROW_Y + MENU_ROWS_VISIBLE * MENU_ROW_H);
}
static void test_empty(void) {
    make_entries(0); make_cfg(10);
    menu_init(&m, ent, 0, &cfg, -1, -1, -1);
    CHECK(m.nrows == 0 && menu_chosen(&m) == -1 && menu_countdown_secs(&m) == 0);
    CHECK(menu_key(&m, K_RETURN) == MA_NONE && menu_key(&m, K_DOWN) == MA_NONE && menu_key(&m, K_ESC) == MA_CANCEL);
    CHECK(menu_click(&m, MENU_BTN_X, MENU_BTN_BOOT_Y, 0) == MA_NONE);
}
static void test_sizes(void) {
    make_entries(32); make_cfg(60);
    menu_init(&m, ent, 32, &cfg, 31, 31, 31);
    CHECK(m.nrows == 32 && m.hl == 31 && m.top == 20 && menu_countdown_secs(&m) == 60);
    CHECK(sizeof(menu_t) <= 100);
}

// The banner's stepping skips what ok() refuses, wrapping, and comes back to `from` if nothing else is usable.
static bool not_hidden(void *ctx, int i) { return !(((unsigned)(uintptr_t)ctx >> i) & 1); }
static void test_quick_switch_skips_hidden(void) {
    void *hid = (void *)(uintptr_t)((1u << 1) | (1u << 2));   // entries 1 and 2 hidden, of 5
    CHECK(rom_step(5, 0, 1, not_hidden, hid) == 3);
    CHECK(rom_step(5, 3, 1, not_hidden, hid) == 4);
    CHECK(rom_step(5, 4, 1, not_hidden, hid) == 0);
    CHECK(rom_step(5, 0, -1, not_hidden, hid) == 4);
    CHECK(rom_step(5, 3, -1, not_hidden, hid) == 0);
    CHECK(rom_step(5, 1, 1, not_hidden, hid) == 3);           // from a hidden one (the running image)
    void *all = (void *)(uintptr_t)0x1e;                       // everything but entry 0 hidden
    CHECK(rom_step(5, 0, 1, not_hidden, all) == 0);
}
// A blob read in place (what romswitch's 1-9 and stepping use) says which images are hidden.
static void test_blob_hidden(void) {
    make_entries(3); make_cfg(10);
    hide(1);
    cfg.item[cfg.n++] = (menu_item_t){.crc = ent[2].crc32, .size = ent[2].size, .name = "x", .note = "y"};
    uint8_t blob[MENU_BUF_SIZE];
    uint32_t n = menu_config_build(&cfg, blob, sizeof blob);
    CHECK(n > 0);
    CHECK(!menu_config_blob_hidden(blob, n, ent[0].crc32, ent[0].size));
    CHECK(menu_config_blob_hidden(blob, n, ent[1].crc32, ent[1].size));
    CHECK(!menu_config_blob_hidden(blob, n, ent[2].crc32, ent[2].size));
    CHECK(!menu_config_blob_hidden(blob, n - 1, ent[1].crc32, ent[1].size));
    CHECK(!menu_config_blob_hidden(NULL, 0, 1, 1));
}

// The banner's real filter (rom_listed.h, what romswitch.c's usable, 1-9 and "ROM n of m" use) with the hidden
// lookup it uses: menu_config_blob_hidden over a built blob.
static uint8_t lblob[MENU_BUF_SIZE];
static uint32_t lblob_len;
static bool blob_hid(void *ctx, const rom_entry_t *e) { (void)ctx; return menu_config_blob_hidden(lblob, lblob_len, e->crc32, e->size); }
static bool listed_cb(void *ctx, int i) { return rom_listed(ent, i, *(int *)ctx, -1, blob_hid, NULL); }
static void test_banner_filter(void) {
    make_entries(6); make_cfg(10);
    hide(1); hide(3); hide(4);
    lblob_len = menu_config_build(&cfg, lblob, sizeof lblob);
    CHECK(lblob_len > 0);
    int def = 4;                                    // hidden, but the default
    CHECK(rom_listed(ent, 0, def, -1, blob_hid, NULL) && !rom_listed(ent, 1, def, -1, blob_hid, NULL));
    CHECK(rom_listed(ent, 2, def, -1, blob_hid, NULL) && !rom_listed(ent, 3, def, -1, blob_hid, NULL));
    CHECK(rom_listed(ent, 4, def, -1, blob_hid, NULL) && rom_listed(ent, 5, def, -1, blob_hid, NULL));
    CHECK(rom_listed_count(ent, 6, def, -1, blob_hid, NULL) == 4);
    CHECK(rom_listed_count(ent, 6, 0, -1, blob_hid, NULL) == 3);   // the default moved: 4 is hidden now
    CHECK(rom_listed_position(ent, 6, 0, def, -1, blob_hid, NULL) == 1);
    CHECK(rom_listed_position(ent, 6, 2, def, -1, blob_hid, NULL) == 2);
    CHECK(rom_listed_position(ent, 6, 4, def, -1, blob_hid, NULL) == 3);
    CHECK(rom_listed_position(ent, 6, 5, def, -1, blob_hid, NULL) == 4);   // "ROM 4 of 4"
    CHECK(rom_listed_nth(ent, 6, 1, def, -1, blob_hid, NULL) == 0 && rom_listed_nth(ent, 6, 2, def, -1, blob_hid, NULL) == 2);
    CHECK(rom_listed_nth(ent, 6, 3, def, -1, blob_hid, NULL) == 4 && rom_listed_nth(ent, 6, 4, def, -1, blob_hid, NULL) == 5);
    CHECK(rom_listed_nth(ent, 6, 5, def, -1, blob_hid, NULL) == -1);
    // Stepping with it (the banner's usable minus the CRC check).
    CHECK(rom_step(6, 0, 1, listed_cb, &def) == 2 && rom_step(6, 2, 1, listed_cb, &def) == 4);
    CHECK(rom_step(6, 5, 1, listed_cb, &def) == 0 && rom_step(6, 0, -1, listed_cb, &def) == 5);
    int def0 = 0;
    CHECK(rom_step(6, 2, 1, listed_cb, &def0) == 5);           // 4 is not the default now: skipped
    ent[2].size = 100;                                          // not servable: not listed even when visible
    CHECK(rom_listed_count(ent, 6, def, -1, blob_hid, NULL) == 3);
    // No config blob at all: everything servable is listed.
    lblob_len = 0;
    CHECK(rom_listed_count(ent, 6, def, -1, blob_hid, NULL) == 5);
}

static void test_running_never_hidden(void) {
    // The running image is always a row, like the default: hidden applies only to images that are neither. Else a
    // "Show boot menu" while a hidden image runs would highlight the default, and an unwatched countdown boot it.
    make_entries(4); make_cfg(10);
    hide(2);
    menu_init(&m, ent, 4, &cfg, 0, 2, 2);          // default 0, running (and the start) the hidden 2
    CHECK(m.nrows == 4 && hl_entry() == 2 && menu_row_is_running(&m, 2));
    menu_init(&m, ent, 4, &cfg, 0, 1, 1);          // another image running: 2 hidden again
    CHECK(m.nrows == 3 && m.row[2] == 3);
    // ...and the banner's filter agrees, row for row
    lblob_len = menu_config_build(&cfg, lblob, sizeof lblob);
    CHECK(lblob_len > 0);
    for (int run = 0; run < 4; run++) {
        menu_init(&m, ent, 4, &cfg, 0, run, -1);
        CHECK(rom_listed_count(ent, 4, 0, run, blob_hid, NULL) == m.nrows);
        for (int r = 0; r < m.nrows; r++) CHECK(rom_listed_nth(ent, 4, r + 1, 0, run, blob_hid, NULL) == m.row[r]);
    }
}

static void test_scroll_arrows(void) {
    // More than MENU_ROWS_VISIBLE rows: arrows in the list box say so, and a click on one scrolls a row (the
    // highlight kept in view). Fewer: no arrows, and a click there is a click on nothing.
    make_entries(20); make_cfg(10);
    menu_init(&m, ent, 20, &cfg, 0, 0, 0);
    CHECK(!menu_more_above(&m) && menu_more_below(&m));
    int ax = MENU_ARROW_X + MENU_ARROW_W / 2, uy = MENU_ARROW_UP_Y + MENU_ARROW_H / 2, dy = MENU_ARROW_DOWN_Y + MENU_ARROW_H / 2;
    CHECK(menu_click(&m, ax, uy, 0) == MA_REDRAW && m.top == 0 && !m.counting);   // nothing above: only the countdown stops
    CHECK(menu_click(&m, ax, uy, 100) == MA_NONE && m.top == 0);
    CHECK(menu_click(&m, ax, dy, 1000) == MA_REDRAW && m.top == 1 && m.hl == 1);   // the highlight stays in view
    for (int k = 0; k < 7; k++) CHECK(menu_click(&m, ax, dy, 2000 + 1000u * k) == MA_REDRAW);
    CHECK(m.top == 8 && m.hl == 8 && menu_more_above(&m) && !menu_more_below(&m));
    CHECK(menu_click(&m, ax, dy, 20000) == MA_NONE && m.top == 8);   // at the end
    CHECK(menu_click(&m, ax, uy, 21000) == MA_REDRAW && m.top == 7 && m.hl == 8);   // still in view: kept
    for (int k = 0; k < 10; k++) menu_key(&m, K_DOWN);
    CHECK(m.hl == 18 && m.top == 7);
    CHECK(menu_click(&m, ax, uy, 22000) == MA_REDRAW && m.top == 6 && m.hl == 17);   // pushed up with the view
    // edges: the first and last pixel are in, the next ones out
    menu_init(&m, ent, 20, &cfg, 0, 0, 0);
    CHECK(menu_click(&m, MENU_ARROW_X, MENU_ARROW_DOWN_Y, 0) == MA_REDRAW && m.top == 1);
    CHECK(menu_click(&m, MENU_ARROW_X + MENU_ARROW_W - 1, MENU_ARROW_DOWN_Y + MENU_ARROW_H - 1, 1000) == MA_REDRAW && m.top == 2);
    CHECK(menu_click(&m, MENU_ARROW_X + MENU_ARROW_W, MENU_ARROW_DOWN_Y, 2000) == MA_NONE && m.top == 2);
    CHECK(menu_click(&m, MENU_ARROW_X - 1, MENU_ARROW_DOWN_Y + MENU_ARROW_H, 3000) == MA_NONE && m.top == 2);
    // a click on an arrow breaks a double click on a row
    click_row(0, 4000, &(menu_action_t){0});   // row 2
    menu_click(&m, ax, dy, 4100);
    menu_click(&m, ax, uy, 4150);               // back to top 2: row 0 on screen is row 2 again
    CHECK(m.top == 2);
    menu_action_t a;
    click_row(0, 4200, &a);
    CHECK(a != MA_BOOT);
    // twelve rows or fewer: nothing to scroll, no arrows
    make_entries(12); make_cfg(10);
    menu_init(&m, ent, 12, &cfg, 0, 0, 11);
    CHECK(!menu_more_above(&m) && !menu_more_below(&m));
    CHECK(menu_click(&m, ax, dy, 0) == MA_REDRAW && m.top == 0 && m.hl == 11);
    CHECK(menu_click(&m, ax, uy, 100) == MA_NONE);
}

int main(void) {
    host_reset_flash();   // the role (which sizes are servable) is read from the settings
    harness_test_t t[] = {
        {"start_from_banner_highlights_banner_rom", test_start_from_banner},
        {"start_from_link_highlights_running", test_start_from_link},
        {"hidden_skipped_default_never_hidden", test_hidden},
        {"unknown_config_items_ignored", test_unknown_items},
        {"names: config, built-in, notes", test_names},
        {"scroll_keeps_highlight_visible", test_scroll},
        {"digit_picks_by_position", test_digit},
        {"return_boots_highlight_without_default_change", test_return},
        {"d_sets_default", test_d},
        {"esc_cancels", test_esc},
        {"countdown_boots_highlight", test_countdown_boots},
        {"any_input_stops_countdown", test_stops},
        {"countdown_off_waits", test_countdown_off},
        {"double_click_boots", test_double_click},
        {"click on a scrolled list", test_click_scrolled},
        {"scroll arrows: shown when rows are off screen, a click scrolls a row", test_scroll_arrows},
        {"click_buttons", test_buttons},
        {"geometry fits the screen", test_geometry},
        {"no rows", test_empty},
        {"32 rows, size", test_sizes},
        {"quick_switch_skips_hidden", test_quick_switch_skips_hidden},
        {"menu_config_blob_hidden reads in place", test_blob_hidden},
        {"banner filter: listed, count, position, nth, stepping, default never hidden", test_banner_filter},
        {"the running image is never hidden (model and banner agree)", test_running_never_hidden},
    };
    return run_tests(t, sizeof t / sizeof *t);
}
