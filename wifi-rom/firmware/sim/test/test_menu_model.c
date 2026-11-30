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
    CHECK(menu_key(&m, K_UP) == MA_NONE && m.hl == 0 && m.top == 0);   // the top: no wrap
    for (int k = 0; k < 19; k++) menu_key(&m, K_DOWN);
    CHECK(m.hl == 19 && m.top == 8);
    CHECK(menu_key(&m, K_DOWN) == MA_NONE && m.hl == 19 && m.top == 8);   // the end: no wrap either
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
    CHECK(sizeof(menu_t) <= 120);   // 33 rows at the top level; the folder's are the cache's
}

// ---- the ROM: folder (menu_folder, the cache paged in: menu_lib_update) and the fetch

static menu_lib_entry_t libc[40];
// Cache entry k: crc 0xaaaa0000 + k, 256 KB, named "lib <k>" (entry 3 unnamed), unless set otherwise.
static void make_lib(void) {
    memset(libc, 0, sizeof libc);
    for (int k = 0; k < 40; k++) {
        libc[k] = (menu_lib_entry_t){.crc = 0xaaaa0000u + (uint32_t)k, .size = 256u * 1024u};
        if (k != 3) { strcpy(libc[k].name, "lib "); libc[k].name[4] = (char)('0' + k / 10); libc[k].name[5] = (char)('0' + k % 10); }
    }
}
static void old_lib_item(uint32_t crc, uint32_t size, const char *name) {
    menu_item_t *it = &cfg.item[cfg.n++];
    *it = (menu_item_t){.crc = crc, .size = size, .flags = MENU_FLAG_LIBRARY};
    strcpy(it->name, name);
}
// Entries 0-2 (2 hidden), the folder after them, cache cap 40; Return on the folder row enters it.
static void folder_menu(int countdown) {
    make_entries(3); make_cfg((uint8_t)countdown); make_lib();
    hide(2);
    menu_init(&m, ent, 3, &cfg, 0, 0, 0);
    menu_folder(&m, libc, 40);
}
static void enter(void) {
    m.hl = (uint16_t)(m.ntop - 1);
    CHECK(menu_key(&m, K_RETURN) == MA_REDRAW && m.in_folder);
}

static void test_folder_row(void) {
    // Older webadf's library items (flag bit 1) are ignored: no rows, and never a name for a board image.
    make_entries(3); make_cfg(0);
    old_lib_item(0xaaaa0001u, 256u * 1024u, "Kickstart 3.1");
    old_lib_item(ent[1].crc32, ent[1].size, "not this name");
    menu_init(&m, ent, 3, &cfg, 0, 0, 0);
    CHECK(m.nrows == 3 && strcmp(menu_row_name(&m, 1), "not this name"));
    for (int r = 0; r < 3; r++) CHECK(menu_row_kind(&m, r) == MENU_RK_BOARD);
    // The folder: after the board's rows, never first, booted by nothing but entering.
    folder_menu(0);
    CHECK(m.nrows == 3 && m.ntop == 3 && m.hl == 0 && menu_row_kind(&m, 2) == MENU_RK_FOLDER);
    CHECK(!strcmp(menu_row_name(&m, 2), "ROM:") && !strcmp(menu_row_note(&m, 2), "folder"));
    CHECK(!menu_row_is_default(&m, 2) && !menu_row_is_running(&m, 2));
    menu_folder(&m, libc, 40);                      // once only
    CHECK(m.nrows == 3);
    CHECK(menu_key(&m, 0x03) == MA_REDRAW && m.hl == 2 && menu_chosen(&m) == -1);
    CHECK(menu_key(&m, K_D) == MA_NONE && m.default_idx == 0);   // Set default on it: nothing
    // Nothing on the board: the folder alone, highlighted, no countdown.
    make_entries(0); make_cfg(10);
    menu_init(&m, ent, 0, &cfg, -1, -1, -1);
    menu_folder(&m, libc, 40);
    CHECK(m.nrows == 1 && m.hl == 0 && menu_countdown_secs(&m) == 0);
    // 32 entries and the folder: 33 rows.
    make_entries(32); make_cfg(0);
    menu_init(&m, ent, 32, &cfg, 0, 0, 0);
    menu_folder(&m, libc, 40);
    CHECK(m.nrows == 33 && menu_row_kind(&m, 32) == MENU_RK_FOLDER);
}

static void test_folder_enter_back(void) {
    folder_menu(0);
    CHECK(m.nrows == 3);                            // entries 0, 1 (2 hidden), the folder
    enter();
    CHECK(m.nrows == 2 && m.hl == 0 && m.top == 0 && menu_row_kind(&m, 0) == MENU_RK_BACK);   // Back, Loading...
    CHECK(menu_lib_tail(&m) == MENU_TAIL_LOADING && !strcmp(menu_row_name(&m, 1), "Loading...") && !strcmp(menu_row_name(&m, 0), "Back"));
    CHECK(menu_key(&m, K_DOWN) == MA_NONE && m.hl == 0);   // Loading... can't be selected, and Down doesn't wrap
    CHECK(menu_key(&m, K_UP) == MA_NONE && m.hl == 0);     // Up wraps to the end, which is Loading...: Back again
    CHECK(menu_key(&m, 0x02) == MA_NONE && m.hl == 0);     // nor by its digit
    menu_action_t a;
    click_row(1, 100, &a);
    CHECK(a == MA_NONE && m.hl == 0);                      // nor by a click
    menu_lib_update(&m, 3, true);                          // a page: 3 entries, more to come
    CHECK(m.nrows == 5 && m.hl == 0 && menu_row_lib(&m, 1) == 0 && menu_row_lib(&m, 3) == 2 && menu_row_lib(&m, 4) == -1);
    CHECK(!strcmp(menu_row_name(&m, 1), "lib 00") && !strcmp(menu_row_note(&m, 1), ""));
    for (int k = 0; k < 3; k++) CHECK(menu_key(&m, K_DOWN) == MA_REDRAW);
    CHECK(m.hl == 3 && menu_key(&m, K_DOWN) == MA_NONE && m.hl == 3);   // at the last loaded: stays
    // Esc: back to the top level, the highlight on ROM:.
    CHECK(menu_key(&m, K_ESC) == MA_REDRAW && !m.in_folder && m.nrows == 3 && m.hl == 2);
    // Entering again keeps what was loaded: the first entry highlighted.
    CHECK(menu_key(&m, K_RETURN) == MA_REDRAW && m.in_folder && m.nrows == 5 && m.hl == 1);
    CHECK(menu_key(&m, K_UP) == MA_REDRAW && m.hl == 0 && menu_key(&m, K_RETURN) == MA_REDRAW && !m.in_folder && m.hl == 2);
    // The Cancel button goes back too; at the top level Esc cancels the menu.
    enter();
    CHECK(menu_click(&m, MENU_BTN_X + 5, MENU_BTN_CANCEL_Y + 5, 0) == MA_REDRAW && !m.in_folder && m.hl == 2);
    CHECK(menu_key(&m, K_ESC) == MA_CANCEL);
    // All loaded: no tail; the folder doesn't wrap: Down stops at the last entry, Up at Back.
    enter();
    menu_lib_update(&m, 3, false);
    CHECK(m.nrows == 4 && menu_lib_tail(&m) == MENU_TAIL_NONE);
    m.hl = 3;
    CHECK(menu_key(&m, K_DOWN) == MA_NONE && m.hl == 3);
    CHECK(menu_key(&m, K_UP) == MA_REDRAW && m.hl == 2);
    m.hl = 0;
    CHECK(menu_key(&m, K_UP) == MA_NONE && m.hl == 0);
    m.hl = 3;
    // A long list scrolls; the scroll arrow never leaves the highlight on Loading...
    menu_lib_update(&m, 30, true);
    CHECK(m.nrows == 32);
    for (int k = 0; k < 30; k++) menu_key(&m, K_DOWN);
    CHECK(m.hl == 30 && m.top == 30 - MENU_ROWS_VISIBLE + 1 && menu_more_below(&m));
    a = menu_click(&m, MENU_ARROW_X + 5, MENU_ARROW_DOWN_Y + 5, 0);
    CHECK(a == MA_REDRAW && m.top == 20 && m.hl == 30 && !menu_more_below(&m));
    // The countdown stopped when the folder was entered (any key does).
    folder_menu(5);
    CHECK(m.counting);
    enter();
    CHECK(!m.counting);
}

static void test_folder_on_board(void) {
    folder_menu(0);
    libc[0].crc = ent[1].crc32;                     // on the board: entry 1
    libc[2].crc = ent[2].crc32;                     // on the board, hidden there: entry 2
    enter();
    menu_lib_update(&m, 5, false);
    CHECK(menu_lib_on_board(&m, 0) == 1 && menu_lib_on_board(&m, 1) == -1 && menu_lib_on_board(&m, 2) == 2);
    CHECK(!strcmp(menu_row_note(&m, 1), "on board") && !strcmp(menu_row_note(&m, 2), "") && !strcmp(menu_row_note(&m, 3), "on board"));
    CHECK(!strcmp(menu_row_name(&m, 4), "Kickstart"));   // unnamed
    CHECK(m.hl == 0);
    CHECK(menu_key(&m, K_DOWN) == MA_REDRAW && m.hl == 1 && menu_chosen(&m) == 1);
    CHECK(menu_row_is_running(&m, 0) == false && !menu_row_is_default(&m, 1));
    CHECK(menu_key(&m, K_D) == MA_REDRAW && m.default_idx == 1 && menu_row_is_default(&m, 1));   // that entry's default
    CHECK(menu_key(&m, K_RETURN) == MA_BOOT && menu_chosen(&m) == 1 && m.fetch == -1);         // boots it, as its row
    m.hl = 3;
    CHECK(menu_chosen(&m) == 2 && menu_key(&m, K_RETURN) == MA_BOOT);
    // Set default on the entry that is the hidden board image: allowed (the user chose it), the star on that row.
    CHECK(menu_key(&m, K_D) == MA_REDRAW && m.default_idx == 2 && menu_row_is_default(&m, 3) && !menu_row_is_default(&m, 1));
    CHECK(menu_key(&m, K_UP) == MA_REDRAW && menu_key(&m, K_UP) == MA_REDRAW && m.hl == 1);
    CHECK(menu_key(&m, K_D) == MA_REDRAW && m.default_idx == 1);   // and back
    // Not on the board: Set default nothing, Boot fetches it.
    m.hl = 2;
    CHECK(menu_chosen(&m) == -1 && menu_key(&m, K_D) == MA_NONE && m.default_idx == 1);
    CHECK(menu_key(&m, K_RETURN) == MA_REDRAW && m.fetch == 1 && m.fetch_pct == -1);   // a fetch, not the end
    CHECK(menu_key(&m, K_RETURN) == MA_NONE && m.fetch == 1);    // a second Boot: ignored
    CHECK(menu_key(&m, 0x43) == MA_NONE);                        // keypad Enter too
    CHECK(menu_click(&m, MENU_BTN_X + 5, MENU_BTN_BOOT_Y + 5, 0) == MA_NONE && m.fetch == 1);
    menu_fetch_progress(&m, 42);
    CHECK(m.fetch_pct == 42);
    CHECK(menu_key(&m, K_UP) == MA_REDRAW && m.hl == 1 && m.fetch == 1);   // moving on is fine; the fetch goes on
    CHECK(menu_key(&m, K_RETURN) == MA_NONE);                    // no Boot of an on-board one while it runs either
    CHECK(menu_key(&m, K_ESC) == MA_REDRAW && m.fetch == -1 && !m.fetch_failed && m.in_folder);   // Esc: the fetch only
    CHECK(menu_key(&m, K_ESC) == MA_REDRAW && !m.in_folder);    // a second one: back
    // The Cancel button cancels a fetch the same way; the Boot button starts one; a double click too.
    enter();
    m.hl = 2;
    CHECK(menu_click(&m, MENU_BTN_X + 5, MENU_BTN_BOOT_Y + 5, 0) == MA_REDRAW && m.fetch == 1);
    CHECK(menu_click(&m, MENU_BTN_X + 5, MENU_BTN_CANCEL_Y + 5, 0) == MA_REDRAW && m.fetch == -1 && m.in_folder);
    menu_action_t a;
    click_row(5, 1000, &a);
    click_row(5, 1100, &a);
    CHECK(a == MA_REDRAW && m.fetch == 4);
    click_row(1, 2000, &a);
    click_row(1, 2100, &a);
    CHECK(a != MA_BOOT && m.fetch == 4 && m.hl == 1);   // a fetch runs: no Boot of the on-board one
    // Failed: back to choosing, "Fetch failed" until the next key.
    menu_fetch_failed(&m);
    CHECK(m.fetch == -1 && m.fetch_failed);
    CHECK(menu_key(&m, K_HELP) == MA_REDRAW && !m.fetch_failed);
    menu_fetch_failed(&m);                          // no fetch: nothing
    menu_fetch_progress(&m, 10);
    CHECK(!m.fetch_failed && m.fetch_pct == -1);
}

static void test_folder_tail(void) {
    folder_menu(0);
    enter();
    menu_lib_update(&m, 3, true);
    m.hl = 3;
    menu_lib_failed(&m);                            // the request made no progress
    CHECK(menu_lib_tail(&m) == MENU_TAIL_FAILED && m.nrows == 5 && !strcmp(menu_row_name(&m, 4), "Couldn't load ROM:"));
    CHECK(!strcmp(menu_row_note(&m, 4), "Return: retry"));
    CHECK(menu_key(&m, K_DOWN) == MA_REDRAW && m.hl == 4);   // selectable
    CHECK(menu_key(&m, K_RETURN) == MA_REDRAW && !m.lib_failed && menu_lib_tail(&m) == MENU_TAIL_LOADING);
    CHECK(m.hl == 3);                               // Loading... can't hold it: the last entry
    // Failed with nothing loaded; leaving and entering again retries too.
    folder_menu(0);
    enter();
    menu_lib_failed(&m);
    CHECK(m.nrows == 2 && menu_key(&m, K_DOWN) == MA_REDRAW && m.hl == 1);
    CHECK(menu_key(&m, K_DOWN) == MA_NONE && m.hl == 1);     // the end: no wrap in the folder
    CHECK(menu_key(&m, K_ESC) == MA_REDRAW && m.lib_failed);
    enter();
    CHECK(!m.lib_failed && menu_lib_tail(&m) == MENU_TAIL_LOADING);
    // The cache full with more in the library: "...", not selectable, nothing more asked for.
    make_entries(1); make_cfg(0); make_lib();
    menu_init(&m, ent, 1, &cfg, 0, 0, 0);
    menu_folder(&m, libc, 4);
    enter();
    menu_lib_update(&m, 9, true);                   // more than the cap: held to it
    CHECK(m.lib_n == 4 && m.nrows == 6 && menu_lib_tail(&m) == MENU_TAIL_END && !strcmp(menu_row_name(&m, 5), "..."));
    m.hl = 4;
    CHECK(menu_key(&m, K_DOWN) == MA_NONE && m.hl == 4);
    // The tail's kind changing under the highlight (failed, then retried by entering): it moves off it.
    menu_lib_update(&m, 2, true);
    CHECK(m.nrows == 4 && m.hl == 2);
}

static void test_countdown_never_fetches(void) {
    folder_menu(3);                                 // run out with the highlight on the folder row: it just stops
    m.hl = 2;
    menu_tick(&m, 0);
    CHECK(menu_tick(&m, 3000) == MA_REDRAW && !m.in_folder && menu_countdown_secs(&m) == 0);
    CHECK(menu_tick(&m, 9000) == MA_NONE);
    folder_menu(3);                                 // a board image highlighted: it boots as ever
    m.hl = 1;
    menu_tick(&m, 0);
    CHECK(menu_tick(&m, 3000) == MA_BOOT && menu_chosen(&m) == 1);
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

// The slider: sized from the library's total before every page is in; the knob moves with the list; a click on the
// track pages; the top level shows it only when its rows don't fit.
static void test_folder_slider(void) {
    folder_menu(0);
    enter();
    CHECK(!menu_scrollable(&m));                    // nothing known yet: Back and Loading...
    menu_lib_total(&m, 40);
    menu_lib_update(&m, 20, true);                  // the first page of 40
    CHECK(menu_extent(&m) == 41 && menu_scrollable(&m));
    int y, h;
    menu_slider(&m, &y, &h);
    CHECK(y == MENU_SLIDER_Y && h == MENU_SLIDER_H * MENU_ROWS_VISIBLE / 41 && h >= MENU_KNOB_MIN);
    // A click below the knob: a page down, as far as the rows loaded go; the highlight comes along.
    CHECK(menu_click(&m, MENU_ARROW_X + 5, MENU_SLIDER_Y + MENU_SLIDER_H - 2, 0) == MA_REDRAW);
    CHECK(m.nrows == 22 && m.top == 22 - MENU_ROWS_VISIBLE && m.hl >= m.top);   // Back, 20 loaded, Loading...
    int y2, h2;
    menu_slider(&m, &y2, &h2);
    CHECK(y2 > y && h2 == h);
    CHECK(menu_click(&m, MENU_ARROW_X + 5, MENU_SLIDER_Y + 1, 0) == MA_REDRAW && m.top == 0);   // above: a page up
    // All in: the extent is the rows; at the end the knob touches the bottom of the track.
    menu_lib_update(&m, 40, false);
    CHECK(menu_extent(&m) == 41);
    m.hl = 39;
    CHECK(menu_key(&m, K_DOWN) == MA_REDRAW && m.hl == 40);
    CHECK(menu_key(&m, K_DOWN) == MA_NONE && m.hl == 40 && m.top == 41 - MENU_ROWS_VISIBLE);   // stops at the end
    menu_slider(&m, &y, &h);
    CHECK(y + h == MENU_SLIDER_Y + MENU_SLIDER_H);
    // Fewer came than the total said (entries this adapter can't serve): the rows are the extent once it ends.
    folder_menu(0);
    enter();
    menu_lib_total(&m, 40);
    menu_lib_update(&m, 30, false);
    CHECK(menu_extent(&m) == 31);
    // A short folder: no slider.
    folder_menu(0);
    enter();
    menu_lib_total(&m, 5);
    menu_lib_update(&m, 5, false);
    CHECK(!menu_scrollable(&m));
}

// K: only on a ROM: entry not on the board; Return there fetches once; K on a board entry, the Back row or at the top
// level does nothing.
static void test_folder_keep_key(void) {
    folder_menu(0);
    CHECK(menu_key(&m, 0x27) == MA_NONE || !m.fetch_keep);   // the top level: nothing to keep
    enter();
    menu_lib_update(&m, 3, false);
    CHECK(!menu_row_fetchable(&m));                 // Back
    CHECK(menu_key(&m, 0x27) == MA_NONE && m.fetch < 0);
    for (int r = 1; r < m.nrows; r++) {
        m.hl = (uint16_t)r;
        bool on = menu_lib_on_board(&m, r - 1) >= 0;
        CHECK(menu_row_fetchable(&m) == !on);
        if (on) { CHECK(menu_key(&m, 0x27) == MA_NONE && m.fetch < 0); continue; }
        CHECK(menu_key(&m, 0x27) == MA_REDRAW && m.fetch == r - 1 && m.fetch_keep && !menu_row_fetchable(&m));
        CHECK(menu_key(&m, K_ESC) == MA_REDRAW && m.fetch < 0 && !m.fetch_keep);
        CHECK(menu_key(&m, K_RETURN) == MA_REDRAW && m.fetch == r - 1 && !m.fetch_keep);   // Return: once
        menu_fetch_failed(&m);
        CHECK(!m.fetch_keep);
    }
}

// ---- the quick-switch banner's model (menu_banner_*)

static menu_banner_t bn;

// ---- the icon layout (the look's MENU_LAYOUT_ICONS)

#define K_LEFT 0x4f
#define K_RIGHT 0x4e
static menu_lib_entry_t ilib[8];
// n images in the icon layout (countdown 10), the folder after them if folder; default 0, running 1, start start.
static void icons_menu(int n, bool folder, int start) {
    make_entries(n); make_cfg(10);
    cfg.look.layout = MENU_LAYOUT_ICONS;
    menu_init(&m, ent, n, &cfg, 0, 1, start);
    if (folder) menu_folder(&m, ilib, 8);
}
// A click on cell i on screen (on its chip), at time t.
static menu_action_t click_cell(int i, uint32_t t) {
    return menu_click(&m, (uint16_t)(MENU_CELL_X + i * MENU_CELL_W + MENU_CHIP_DX + 10), MENU_CELL_Y + MENU_CHIP_DY + 10, t);
}

static void test_icons_geometry(void) {
    // the cells, the arrows beside them and the buttons fit the screen and don't overlap; the status and hints as the list
    CHECK(menu_visible(&m) > 0 && MENU_ICONS_VISIBLE == 4 && MENU_CELL_W == 152);
    CHECK(MENU_IARROW_LEFT_X >= 0 && MENU_IARROW_LEFT_X + MENU_IARROW_W <= MENU_CELL_X);
    CHECK(MENU_IARROW_RIGHT_X >= MENU_CELL_X + MENU_ICONS_VISIBLE * MENU_CELL_W && MENU_IARROW_RIGHT_X + MENU_IARROW_W <= MENU_SCREEN_W);
    CHECK(MENU_IARROW_Y >= MENU_CELL_Y && MENU_IARROW_Y + MENU_IARROW_H <= MENU_CELL_Y + MENU_CELL_H);
    CHECK(MENU_TITLE_Y + MENU_TITLE_H <= MENU_CELL_Y && MENU_CELL_Y + MENU_CELL_H <= MENU_IBTN_Y);
    CHECK(MENU_IBTN_Y + MENU_BTN_H <= MENU_STATUS_Y);
    CHECK(MENU_IBTN_BOOT_X + MENU_BTN_W <= MENU_IBTN_DEFAULT_X && MENU_IBTN_DEFAULT_X + MENU_BTN_W <= MENU_IBTN_CANCEL_X);
    CHECK(MENU_IBTN_CANCEL_X + MENU_BTN_W <= MENU_SCREEN_W);
    CHECK(MENU_IBTN_BOOT_X - 0 == MENU_SCREEN_W - (MENU_IBTN_CANCEL_X + MENU_BTN_W));   // centred
    // inside a cell: the chip, the marker left of it, two name lines of 18, all clear of the highlight's frame
    CHECK(MENU_ICON_MARK_DX >= MENU_ICON_FRAME && MENU_ICON_MARK_DX + 8 <= MENU_CHIP_DX);
    CHECK(MENU_CHIP_DY >= MENU_ICON_FRAME && MENU_CHIP_DY + MENU_CHIP_H <= MENU_ICON_NAME_DY);
    CHECK(MENU_ICON_NAME_DY + 2 * MENU_ROW_H <= MENU_CELL_H - MENU_ICON_FRAME);
    CHECK(MENU_ICON_NAME_CHARS * MENU_CHAR_W + 4 <= MENU_CELL_W - 2 * MENU_ICON_FRAME);
}

static void test_icons_keys(void) {
    icons_menu(7, false, 0);
    CHECK(menu_icons(&m) && menu_visible(&m) == MENU_ICONS_VISIBLE && m.nrows == 7 && m.hl == 0 && m.top == 0);
    CHECK(!menu_more_above(&m) && menu_more_below(&m));
    // Right and Down step on, Left and Up back; the screen follows a cell at a time; no wrapping at the ends
    CHECK(menu_key(&m, K_RIGHT) == MA_REDRAW && m.hl == 1 && !m.counting);   // (any key stops the countdown)
    CHECK(menu_key(&m, K_DOWN) == MA_REDRAW && m.hl == 2);
    CHECK(menu_key(&m, K_RIGHT) == MA_REDRAW && m.hl == 3 && m.top == 0);
    CHECK(menu_key(&m, K_RIGHT) == MA_REDRAW && m.hl == 4 && m.top == 1 && menu_more_above(&m));
    CHECK(menu_key(&m, K_RIGHT) == MA_REDRAW && menu_key(&m, K_RIGHT) == MA_REDRAW && m.hl == 6 && m.top == 3);
    CHECK(!menu_more_below(&m) && menu_key(&m, K_RIGHT) == MA_NONE && m.hl == 6);
    CHECK(menu_key(&m, K_UP) == MA_REDRAW && m.hl == 5 && m.top == 3);
    CHECK(menu_key(&m, K_LEFT) == MA_REDRAW && menu_key(&m, K_LEFT) == MA_REDRAW && menu_key(&m, K_LEFT) == MA_REDRAW && m.hl == 2 && m.top == 2);
    // 1-9 pick by position (scrolling to it), Return boots, D sets the default, Esc cancels
    CHECK(menu_key(&m, 0x01) == MA_REDRAW && m.hl == 0 && m.top == 0);
    CHECK(menu_key(&m, 0x07) == MA_REDRAW && m.hl == 6 && m.top == 3);
    CHECK(menu_key(&m, 0x08) == MA_NONE && m.hl == 6);   // no eighth
    CHECK(menu_key(&m, K_D) == MA_REDRAW && m.default_idx == 6 && menu_row_is_default(&m, 6));
    CHECK(menu_key(&m, K_RETURN) == MA_BOOT && menu_chosen(&m) == 6);
    CHECK(menu_key(&m, K_ESC) == MA_CANCEL);
    // started on an icon off the first screen: it is on screen
    icons_menu(7, false, 5);
    CHECK(m.hl == 5 && m.top == 2);
    // the countdown boots the highlighted one, as the list's
    icons_menu(3, false, 2);
    CHECK(menu_tick(&m, 0) == MA_NONE && menu_tick(&m, 10000) == MA_BOOT && menu_chosen(&m) == 2);
    // the list layout, the same config otherwise: 12 rows on screen, not 4
    icons_menu(7, false, 5);
    cfg.look.layout = MENU_LAYOUT_LIST;
    menu_init(&m, ent, 7, &cfg, 0, 1, 5);
    CHECK(!menu_icons(&m) && menu_visible(&m) == MENU_ROWS_VISIBLE && m.top == 0);
    // no config: the list
    menu_init(&m, ent, 7, NULL, 0, 1, 5);
    CHECK(!menu_icons(&m));
}

static void test_icons_clicks(void) {
    icons_menu(7, false, 0);
    // a click on an icon highlights it, a second on it within MENU_DOUBLE_MS boots it
    CHECK(click_cell(2, 1000) == MA_REDRAW && m.hl == 2 && !m.counting);
    CHECK(click_cell(2, 1000 + MENU_DOUBLE_MS) == MA_BOOT && menu_chosen(&m) == 2);
    icons_menu(7, false, 0);
    CHECK(click_cell(1, 1000) == MA_REDRAW && click_cell(1, 1001 + MENU_DOUBLE_MS) == MA_NONE && m.hl == 1);   // too slow
    CHECK(click_cell(2, 3000) == MA_REDRAW && click_cell(1, 3100) == MA_REDRAW && m.hl == 1);                 // another icon
    CHECK(click_cell(1, 3200) == MA_BOOT);
    // between icons' chips is still the cell: its icon; past the last icon on screen (3 images), nothing
    icons_menu(3, false, 0);
    CHECK(menu_click(&m, MENU_CELL_X + MENU_CELL_W + 2, MENU_CELL_Y + MENU_CELL_H - 3, 500) == MA_REDRAW && m.hl == 1);
    CHECK(click_cell(3, 2000) == MA_NONE && m.hl == 1);
    CHECK(menu_click(&m, MENU_CELL_X + 5, MENU_CELL_Y + MENU_CELL_H, 2100) == MA_NONE && m.hl == 1);   // below the row
    // the buttons, in their row: Boot, Set default, Cancel; the list's places do nothing here
    CHECK(menu_click(&m, MENU_IBTN_DEFAULT_X + 5, MENU_IBTN_Y + 5, 3000) == MA_REDRAW && m.default_idx == 1);
    CHECK(menu_click(&m, MENU_IBTN_BOOT_X + 5, MENU_IBTN_Y + 5, 3100) == MA_BOOT && menu_chosen(&m) == 1);
    CHECK(menu_click(&m, MENU_BTN_X + 5, MENU_BTN_CANCEL_Y + 5, 3200) == MA_NONE);
    CHECK(menu_click(&m, MENU_IBTN_CANCEL_X + MENU_BTN_W - 1, MENU_IBTN_Y + MENU_BTN_H - 1, 3300) == MA_CANCEL);
    // the scroll arrows: a click scrolls a cell, the highlight pushed along; only while icons are off screen that way
    icons_menu(7, false, 0);
    menu_action_t a = menu_click(&m, MENU_IARROW_LEFT_X + 3, MENU_IARROW_Y + 3, 100);
    CHECK(a == MA_REDRAW && m.top == 0 && m.hl == 0);   // nothing to the left: only the countdown stopped
    CHECK(menu_click(&m, MENU_IARROW_LEFT_X + 3, MENU_IARROW_Y + 3, 200) == MA_NONE);
    CHECK(menu_click(&m, MENU_IARROW_RIGHT_X + 3, MENU_IARROW_Y + 3, 300) == MA_REDRAW && m.top == 1 && m.hl == 1);
    CHECK(menu_click(&m, MENU_IARROW_RIGHT_X + 3, MENU_IARROW_Y + 30, 400) == MA_REDRAW && m.top == 2 && m.hl == 2);
    CHECK(menu_click(&m, MENU_IARROW_RIGHT_X + 3, MENU_IARROW_Y + 3, 500) == MA_REDRAW && m.top == 3 && m.hl == 3);
    CHECK(!menu_more_below(&m) && menu_click(&m, MENU_IARROW_RIGHT_X + 3, MENU_IARROW_Y + 3, 600) == MA_NONE && m.top == 3);
    CHECK(menu_key(&m, 0x07) == MA_REDRAW && m.hl == 6);
    CHECK(menu_click(&m, MENU_IARROW_LEFT_X + 3, MENU_IARROW_Y + 3, 700) == MA_REDRAW && m.top == 2 && m.hl == 5);
    // a scroll breaks a double click
    CHECK(click_cell(0, 800) == MA_REDRAW && m.hl == 2);
    CHECK(menu_click(&m, MENU_IARROW_LEFT_X + 3, MENU_IARROW_Y + 3, 850) == MA_REDRAW && m.top == 1);
    CHECK(click_cell(1, 900) == MA_NONE && m.hl == 2 && m.click_row == 2);   // the same icon, now cell 1: a first click
    CHECK(click_cell(1, 950) == MA_BOOT && menu_chosen(&m) == 2);
}

static void test_icons_folder(void) {
    icons_menu(5, true, 0);
    CHECK(m.nrows == 6 && menu_row_kind(&m, 5) == MENU_RK_FOLDER && menu_icons(&m));
    // the folder icon is the last; the countdown run out on it only stops
    CHECK(menu_key(&m, 0x06) == MA_REDRAW && m.hl == 5 && m.top == 2);
    icons_menu(5, true, 0);
    m.hl = 5; m.top = 2;
    CHECK(menu_tick(&m, 0) == MA_NONE && menu_tick(&m, 10000) == MA_REDRAW && !m.counting);
    // Return on it enters the folder: shown as the list (12 rows a screen)
    CHECK(menu_key(&m, K_RETURN) == MA_REDRAW && m.in_folder && !menu_icons(&m) && menu_visible(&m) == MENU_ROWS_VISIBLE);
    menu_lib_update(&m, 8, false);
    CHECK(m.nrows == 9 && m.hl == 0 && m.top == 0);   // (nothing loaded as it entered: Back)
    // in the folder, the list's clicks (a row), not the icons'
    menu_action_t a;
    click_row(3, 100, &a);
    CHECK(a == MA_REDRAW && m.hl == 3);
    // Back returns to the icons, the folder icon highlighted and on screen
    CHECK(menu_key(&m, 0x01) == MA_REDRAW && menu_key(&m, K_RETURN) == MA_REDRAW);
    CHECK(!m.in_folder && menu_icons(&m) && m.hl == 5 && m.top == 2 && menu_row_kind(&m, m.hl) == MENU_RK_FOLDER);
    // Esc in the folder too; then Esc cancels the menu
    CHECK(menu_key(&m, K_RETURN) == MA_REDRAW && m.in_folder);
    CHECK(menu_key(&m, K_ESC) == MA_REDRAW && menu_icons(&m) && m.hl == 5);
    // the Cancel button in the folder is the list's (it goes back), in the icons the icons' (it cancels)
    CHECK(menu_key(&m, K_RETURN) == MA_REDRAW && m.in_folder);
    CHECK(menu_click(&m, MENU_BTN_X + 5, MENU_BTN_CANCEL_Y + 5, 2000) == MA_REDRAW && menu_icons(&m));
    CHECK(menu_click(&m, MENU_IBTN_CANCEL_X + 5, MENU_IBTN_Y + 5, 3000) == MA_CANCEL);
    // a double click on the folder icon enters it
    icons_menu(2, true, 0);
    CHECK(click_cell(2, 100) == MA_REDRAW && click_cell(2, 200) == MA_REDRAW && m.in_folder && m.top == 0);
    // only the folder: its icon, no countdown
    icons_menu(0, true, 0);
    CHECK(m.nrows == 1 && menu_icons(&m) && menu_countdown_secs(&m) == 0 && menu_row_kind(&m, 0) == MENU_RK_FOLDER);
}

static void test_banner_keys(void) {
    make_entries(5);
    make_cfg(0);
    // entry 3 not chosable (its CRC check failed: listed, not usable), entry 4 not listed (hidden): 1-4 listed
    menu_banner_init(&bn, ent, 5, &cfg, 0x0f, 0x07, 0, 1);
    CHECK(bn.next == 1 && menu_banner_position(&bn) == 2 && menu_banner_count(&bn) == 4);
    CHECK(menu_banner_key(&bn, K_DOWN) == MA_REDRAW && bn.next == 2);
    CHECK(menu_banner_key(&bn, 0x4e) == MA_REDRAW && bn.next == 0);   // Right: 3 and 4 skipped, round to the running one
    CHECK(menu_banner_key(&bn, K_UP) == MA_REDRAW && bn.next == 2);   // Up: round the other way
    CHECK(menu_banner_key(&bn, 0x4f) == MA_REDRAW && bn.next == 1);   // Left
    CHECK(menu_banner_key(&bn, 0x03) == MA_REDRAW && bn.next == 2);   // 3: the third listed
    CHECK(menu_banner_key(&bn, 0x04) == MA_NONE && bn.next == 2);     // 4: listed (entry 3), not chosable
    CHECK(menu_banner_key(&bn, 0x05) == MA_NONE && bn.next == 2);     // 5: only four listed
    CHECK(menu_banner_key(&bn, 0x1d) == MA_REDRAW && bn.next == 0);   // keypad 1
    CHECK(menu_banner_key(&bn, 0x0a) == MA_NONE);                      // 0 = tenth: none
    CHECK(menu_banner_key(&bn, 0x82) == MA_NONE && bn.next == 0);     // a key-up
    CHECK(menu_banner_key(&bn, 0x20) == MA_NONE);                      // A: nothing
    CHECK(menu_banner_key(&bn, K_HELP) == MA_MENU);
    CHECK(menu_banner_right(&bn) == MA_MENU);
    CHECK(menu_banner_key(&bn, 0x02) == MA_REDRAW && bn.next == 1);
    CHECK(menu_banner_key(&bn, K_RETURN) == MA_BOOT && bn.next == 1);
    CHECK(menu_banner_key(&bn, 0x43) == MA_BOOT && bn.next == 1);     // keypad Enter
    CHECK(menu_banner_key(&bn, K_ESC) == MA_BOOT && bn.next == 0);    // Esc: the running one
    // nothing else chosable: the stepping stays put
    menu_banner_init(&bn, ent, 3, &cfg, 0x07, 0x01, 0, 0);
    CHECK(menu_banner_key(&bn, K_DOWN) == MA_NONE && bn.next == 0);
}

static void test_banner_countdown(void) {
    make_entries(3);
    menu_banner_init(&bn, ent, 3, NULL, 7, 7, 0, 1);
    CHECK(menu_banner_tick(&bn, 1000) == MA_NONE);   // the baseline: it starts now
    CHECK(menu_banner_tick(&bn, 1000 + MENU_BANNER_MS - 1) == MA_NONE);
    CHECK(menu_banner_tick(&bn, 1000 + MENU_BANNER_MS) == MA_BOOT && bn.next == 1);
    menu_banner_init(&bn, ent, 3, NULL, 7, 7, 0, 1);
    menu_banner_tick(&bn, 0);
    CHECK(menu_banner_tick(&bn, 5000) == MA_NONE);
    menu_banner_key(&bn, 0x20);   // any key-down starts it again...
    CHECK(menu_banner_tick(&bn, 5000 + MENU_BANNER_MS - 1) == MA_NONE);
    CHECK(menu_banner_tick(&bn, 5000 + MENU_BANNER_MS) == MA_BOOT);
    menu_banner_init(&bn, ent, 3, NULL, 7, 7, 0, 1);
    menu_banner_tick(&bn, 0);
    menu_banner_key(&bn, 0xa0);   // ...a key-up doesn't
    CHECK(menu_banner_tick(&bn, MENU_BANNER_MS) == MA_BOOT);
    menu_banner_init(&bn, ent, 3, NULL, 7, 7, 0, 1);   // the clock wraps cleanly
    menu_banner_tick(&bn, 0xfffff000u);
    CHECK(menu_banner_tick(&bn, 0xfffff000u + MENU_BANNER_MS) == MA_BOOT);
}

static void test_banner_names(void) {
    make_entries(3);
    ent[1].ver = 37; ent[1].rev = 175;
    ent[2].kick = false;
    make_cfg(0);
    cfg.item[cfg.n++] = (menu_item_t){.crc = ent[0].crc32, .size = ent[0].size, .name = "My 3.1"};
    menu_banner_init(&bn, ent, 3, &cfg, 7, 7, 0, 0);
    CHECK(!strcmp(menu_banner_name(&bn, 0), "My 3.1"));   // the config's, as the menu shows it
    CHECK(!strcmp(menu_banner_name(&bn, 1), rom_kickstart_name(37, 175)));
    CHECK(!strcmp(menu_banner_name(&bn, 2), "ROM image") && !strcmp(menu_banner_name(&bn, 9), ""));
    menu_banner_init(&bn, ent, 3, NULL, 7, 7, 0, 2);
    CHECK(!strcmp(menu_banner_name(&bn, 0), rom_kickstart_name(40, 60)) || !strcmp(menu_banner_name(&bn, 0), "Kickstart"));
    CHECK(menu_banner_position(&bn) == 3 && menu_banner_count(&bn) == 3);
    menu_banner_init(&bn, ent, 3, NULL, 0x5, 7, 0, 1);   // the one shown not listed: the listed ones before it
    CHECK(menu_banner_position(&bn) == 1 && menu_banner_count(&bn) == 2);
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
        {"folder: the ROM: row after the board's; older library items ignored", test_folder_row},
        {"folder: enter, Back, Esc, Cancel; Loading... not selectable; Down doesn't wrap while more comes", test_folder_enter_back},
        {"folder: K keeps a fetched ROM, Return fetches it once", test_folder_keep_key},
        {"folder: the slider (sized from the total, moves, track clicks page) and no wrap at the ends", test_folder_slider},
        {"folder: on-board entries boot (and Set default); others fetch; Esc/Cancel cancel the fetch first", test_folder_on_board},
        {"folder: Couldn't load ROM: (retry), the cache full (...)", test_folder_tail},
        {"folder: the countdown never enters it (on the ROM: row it only stops)", test_countdown_never_fetches},
        {"quick_switch_skips_hidden", test_quick_switch_skips_hidden},
        {"menu_config_blob_hidden reads in place", test_blob_hidden},
        {"banner filter: listed, count, position, nth, stepping, default never hidden", test_banner_filter},
        {"the running image is never hidden (model and banner agree)", test_running_never_hidden},
        {"icons: the geometry fits and nothing overlaps", test_icons_geometry},
        {"icons: Left/Right (Up/Down) step, 1-9, Return, D, Esc; the countdown; 4 on screen", test_icons_keys},
        {"icons: a click highlights, a double click boots; buttons; scroll arrows scroll a cell", test_icons_clicks},
        {"icons: the folder icon, its folder a list, Back to the icons", test_icons_folder},
        {"banner: arrows, 1-9 and the keypad over the listed, chosable ones; Return, Enter, Esc, Help, the right button", test_banner_keys},
        {"banner: the 8 s countdown, started again by a key-down", test_banner_countdown},
        {"banner: names (the config's first), ROM n of m", test_banner_names},
    };
    return run_tests(t, sizeof t / sizeof *t);
}
