// Host tests for the boot menu's renderer (menu_render.c): colours, clipping, markers, the dirty range, the plane layout.
#include <stdlib.h>
#include <string.h>
#include "crc32.h"
#include "harness.h"
#include "menu_config.h"
#include "menu_geometry.h"
#include "menu_render.h"
#include "topaz_fixture.h"

static uint16_t pl[MENU_PLANES_WORDS], pl2[MENU_PLANES_WORDS];
static rom_entry_t ent[32];
static menu_config_t cfg;
static menu_t m, m2;

static int px(const uint16_t *p, int x, int y) {
    uint16_t bit = (uint16_t)(0x8000u >> (x & 15));
    return ((p[y * 40 + x / 16] & bit) ? 1 : 0) | ((p[MENU_PLANE_WORDS + y * 40 + x / 16] & bit) ? 2 : 0);
}
static int count(const uint16_t *p, int x, int y, int w, int h, int col) {
    int n = 0;
    for (int yy = y; yy < y + h; yy++)
        for (int xx = x; xx < x + w; xx++) n += px(p, xx, yy) == col;
    return n;
}

static void make(int n, int countdown, int def, int running, int start) {
    memset(ent, 0, sizeof ent);
    for (int i = 0; i < n; i++)
        ent[i] = (rom_entry_t){.offset = 0x100000u + 0x41000u * (uint32_t)i, .size = 256u * 1024u, .crc32 = 0x1000u + (uint32_t)i,
                               .ver = 40, .rev = (uint16_t)(60 + i), .kick = true};
    menu_config_defaults(&cfg);
    cfg.countdown = (uint8_t)countdown;
    menu_init(&m, ent, n, &cfg, def, running, start);
}
static void name_row(int i, const char *name, const char *note) {
    menu_item_t *it = &cfg.item[cfg.n++];
    memset(it, 0, sizeof *it);
    it->crc = ent[i].crc32; it->size = ent[i].size;
    strcpy(it->name, name); strcpy(it->note, note);
}
static int row_y(int r) { return MENU_ROW_Y + r * MENU_ROW_H; }

static uint32_t crc_of(const uint16_t *p) {
    uint32_t c = 0;
    for (int i = 0; i < MENU_PLANES_WORDS; i++) {
        uint8_t b[2] = {(uint8_t)(p[i] >> 8), (uint8_t)p[i]};   // as the Amiga reads it: big-endian, host independent
        c = crc32_update(c, b, 2);
    }
    return c;
}

static void test_render_fits_and_clips(void) {
    make(3, 0, 0, 1, 1);
    const char *w32 = "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW", *w24 = "WWWWWWWWWWWWWWWWWWWWWWWW";
    name_row(0, w32, w24); name_row(1, w32, w24); name_row(2, w32, w24);
    memset(pl, 0xaa, sizeof pl);   // the renderer must not rely on a clear buffer
    menu_render_full(&m, NULL, NULL, pl);
    for (int r = 0; r < 3; r++) {
        int y = row_y(r);
        // the strip between the row and the box's inner edge, on both sides, is untouched grey
        CHECK(count(pl, MENU_ROW_X + MENU_ROW_W, y, 2, MENU_ROW_H, 0) == 2 * MENU_ROW_H);
        CHECK(count(pl, MENU_LIST_X + 2, y, MENU_ROW_X - MENU_LIST_X - 2, MENU_ROW_H, 0) == (MENU_ROW_X - MENU_LIST_X - 2) * MENU_ROW_H);
        // the text really reaches the end of its column
        CHECK(count(pl, MENU_ROW_X + MENU_ROW_W - 8, y, 8, MENU_ROW_H, 0) < 8 * MENU_ROW_H);
        // and the note starts where the name ends: the name column never spills into the note's
        CHECK(count(pl, MENU_NOTE_X - 8, y, 8, MENU_ROW_H, 0) < 8 * MENU_ROW_H);
    }
    // an over-long title stays out of the "Boot ROM menu" text and the title bar's edges
    menu_render_full(&m, "TTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTT", NULL, pl);
    CHECK(count(pl, 8 + 32 * 8, 0, 528 - 8 - 32 * 8, MENU_TITLE_H, 3) == (528 - 8 - 32 * 8) * MENU_TITLE_H);
    CHECK(count(pl, 0, 0, 8, MENU_TITLE_H, 3) == 8 * MENU_TITLE_H);
    // a control or non-Latin-1 byte in a string is drawn as '?', never read out of the font's range
    make(1, 0, 0, 0, 0);
    name_row(0, "a\x01\x7f\x90z", "");
    menu_render_full(&m, NULL, NULL, pl);
    menu_render_full(&m, NULL, NULL, pl2);
    CHECK(memcmp(pl, pl2, sizeof pl) == 0);
}

static void test_highlight_colour(void) {
    make(4, 0, 0, -1, 2);
    menu_render_full(&m, NULL, NULL, pl);
    int y = row_y(2);
    CHECK(px(pl, MENU_ROW_X, y) == 3 && px(pl, MENU_ROW_X + MENU_ROW_W - 1, y + MENU_ROW_H - 1) == 3);
    CHECK(px(pl, MENU_ROW_X - 1, y) == 0 && px(pl, MENU_ROW_X + MENU_ROW_W, y) == 0);
    CHECK(count(pl, MENU_NAME_X, y, 256, MENU_ROW_H, 2) > 20);     // white text on the bar
    CHECK(count(pl, MENU_NAME_X, y, 256, MENU_ROW_H, 1) == 0);
    // the other rows: black text, no blue
    CHECK(count(pl, MENU_ROW_X, row_y(1), MENU_ROW_W, MENU_ROW_H, 3) == 0);
    CHECK(count(pl, MENU_NAME_X, row_y(1), 256, MENU_ROW_H, 1) > 20);
    CHECK(count(pl, MENU_NAME_X, row_y(1), 256, MENU_ROW_H, 2) == 0);
    // the empty rows below stay grey
    CHECK(count(pl, MENU_ROW_X, row_y(4), MENU_ROW_W, 8 * MENU_ROW_H, 0) == MENU_ROW_W * 8 * MENU_ROW_H);
}

static void test_bevel_colours(void) {
    make(2, 5, 0, -1, 0);
    menu_render_full(&m, NULL, NULL, pl);
    int mx = MENU_LIST_X + MENU_LIST_W / 2, my = MENU_LIST_Y + MENU_LIST_H / 2;
    CHECK(px(pl, mx, MENU_LIST_Y) == 2 && px(pl, mx, MENU_LIST_Y + 1) == 2);
    CHECK(px(pl, mx, MENU_LIST_Y + MENU_LIST_H - 1) == 1 && px(pl, mx, MENU_LIST_Y + MENU_LIST_H - 2) == 1);
    CHECK(px(pl, MENU_LIST_X, my) == 2 && px(pl, MENU_LIST_X + MENU_LIST_W - 1, my) == 1);
    int ys[3] = {MENU_BTN_BOOT_Y, MENU_BTN_DEFAULT_Y, MENU_BTN_CANCEL_Y};
    for (int i = 0; i < 3; i++) {
        int bx = MENU_BTN_X + 40, by = ys[i] + 3;
        CHECK(px(pl, bx, ys[i]) == 2 && px(pl, MENU_BTN_X, by) == 2);
        CHECK(px(pl, bx, ys[i] + MENU_BTN_H - 1) == 1 && px(pl, MENU_BTN_X + MENU_BTN_W - 1, by) == 1);
        CHECK(count(pl, MENU_BTN_X + 2, ys[i] + 2, MENU_BTN_W - 4, MENU_BTN_H - 4, 1) > 20);   // the label
        CHECK(px(pl, MENU_BTN_X + 3, ys[i] + 3) == 0);
    }
    // the title bar: blue, white text, "Boot ROM menu" on the right
    CHECK(px(pl, 0, 0) == 3 && px(pl, 639, 15) == 3 && px(pl, 0, 16) == 0);
    CHECK(count(pl, 8, 0, 100, 16, 2) > 20 && count(pl, 528, 0, 104, 16, 2) > 20);
}

static void test_planes_layout(void) {
    make(1, 0, 0, -1, 0);
    menu_render_full(&m, NULL, NULL, pl);
    // (8, 20) is the bevel's white top left: colour 2 = plane 1 only. Word 0 of the line, bit 15 - 8.
    CHECK((pl[20 * 40] & (0x8000 >> 8)) == 0);
    CHECK((pl[MENU_PLANE_WORDS + 20 * 40] & (0x8000 >> 8)) != 0);
    // (0, 0) is the title bar's blue: both planes, leftmost pixel in bit 15
    CHECK((pl[0] & 0x8000) && (pl[MENU_PLANE_WORDS] & 0x8000));
    // (639, 0): the last word's bit 0
    CHECK((pl[39] & 1) && (pl[MENU_PLANE_WORDS + 39] & 1));
}

static void test_dirty_range(void) {
    make(5, 0, 0, 0, 0);               // no countdown: only the rows move
    m2 = m;
    menu_action_t a = menu_key(&m2, 0x4d);   // Down
    CHECK(a != MA_NONE && m2.hl == 1);
    menu_lines_t d = menu_render_dirty(&m, &m2);
    CHECK(d.first == row_y(0) && d.last == row_y(1) + MENU_ROW_H - 1);
    // what really differs between the two renders lies inside the range
    menu_render_full(&m, NULL, NULL, pl);
    menu_render_full(&m2, NULL, NULL, pl2);
    int lo = 999, hi = -1;
    for (int y = 0; y < MENU_SCREEN_H; y++)
        if (memcmp(&pl[y * 40], &pl2[y * 40], 80) || memcmp(&pl[MENU_PLANE_WORDS + y * 40], &pl2[MENU_PLANE_WORDS + y * 40], 80)) {
            if (y < lo) lo = y;
            if (y > hi) hi = y;
        }
    CHECK(lo >= d.first && hi <= d.last && hi > lo);
    // nothing changed: empty
    d = menu_render_dirty(&m, &m);
    CHECK(d.first > d.last);
    // a jump of two rows covers the rows between
    m2 = m; m2.hl = 3;
    d = menu_render_dirty(&m, &m2);
    CHECK(d.first == row_y(0) && d.last == row_y(3) + MENU_ROW_H - 1);
    // the countdown's seconds: only the status line
    make(5, 10, 0, 0, 0);
    m.counting = true; m.remaining_ms = 9500;
    m2 = m; m2.remaining_ms = 8200;     // 10 s -> 9 s
    d = menu_render_dirty(&m, &m2);
    CHECK(d.first == MENU_STATUS_Y && d.last == MENU_STATUS_Y + MENU_STATUS_H - 1);
    m2.remaining_ms = 9100;             // still 10 s
    d = menu_render_dirty(&m, &m2);
    CHECK(d.first > d.last);
    // setting the default moves a marker: the two rows
    make(5, 0, 0, -1, 0);
    m2 = m; m2.default_idx = 2;
    d = menu_render_dirty(&m, &m2);
    CHECK(d.first == row_y(0) && d.last == row_y(2) + MENU_ROW_H - 1);
    // scrolling: every row
    make(20, 0, 0, -1, 0);
    m2 = m; m2.top = 1; m2.hl = 1;
    d = menu_render_dirty(&m, &m2);
    CHECK(d.first == row_y(0) && d.last == row_y(MENU_ROWS_VISIBLE - 1) + MENU_ROW_H - 1);
}

static void test_dirty_covers_every_change(void) {
    // A range is only right if outside it the two renders are identical; check a few transitions.
    make(20, 10, 3, 5, 0);
    m.counting = true; m.remaining_ms = 5000;
    for (int step = 0; step < 6; step++) {
        m2 = m;
        switch (step) {
        case 0: m2.hl = 1; break;
        case 1: m2.hl = 15; m2.top = 4; break;
        case 2: m2.remaining_ms = 2000; break;
        case 3: m2.counting = false; break;
        case 4: m2.running_idx = 7; break;
        case 5: m2.default_idx = 9; m2.hl = 9; m2.top = 0; break;
        }
        menu_lines_t d = menu_render_dirty(&m, &m2);
        menu_render_full(&m, "x", NULL, pl);
        menu_render_full(&m2, "x", NULL, pl2);
        for (int y = 0; y < MENU_SCREEN_H; y++) {
            if (y >= d.first && y <= d.last) continue;
            CHECK(!memcmp(&pl[y * 40], &pl2[y * 40], 80) && !memcmp(&pl[MENU_PLANE_WORDS + y * 40], &pl2[MENU_PLANE_WORDS + y * 40], 80));
        }
    }
}

static void test_fallback_font_when_no_topaz(void) {
    make(2, 0, 0, -1, 1);
    menu_render_full(&m, NULL, NULL, pl);
    CHECK(count(pl, MENU_NAME_X, row_y(0), 256, MENU_ROW_H, 1) > 20);    // black text on grey
    CHECK(count(pl, MENU_STATUS_X, MENU_STATUS_Y, 300, MENU_STATUS_H, 1) > 50);
    CHECK(count(pl, 8, 0, 100, MENU_TITLE_H, 2) > 20);                    // "wifirom": the default title
}

static void test_topaz_matches_fallback(void) {
    topaz_t t;
    CHECK(fx_topaz(&t));
    make(6, 7, 1, 2, 3);
    name_row(0, "Kickstart 3.1 \xe9\xdf\xa3\xb7", "A1200 \xbd");
    m.counting = true; m.remaining_ms = 6200;
    menu_render_full(&m, "My Amiga \xc4", NULL, pl);
    menu_render_full(&m, "My Amiga \xc4", &t, pl2);
    CHECK(memcmp(pl, pl2, sizeof pl) == 0);
    // a different strike really changes the text
    fx_rom[FX_DATA + 3 * FX_MOD + ('K' - 0x20)] ^= 0xff;
    menu_render_full(&m, "My Amiga \xc4", &t, pl2);
    CHECK(memcmp(pl, pl2, sizeof pl) != 0);
}

static void test_markers(void) {
    make(4, 0, 1, 2, 0);   // default 1, running 2
    menu_render_full(&m, NULL, NULL, pl);
    int d = count(pl, MENU_MARK_X, row_y(1), 8, MENU_ROW_H, 1), r = count(pl, MENU_MARK_X, row_y(2), 8, MENU_ROW_H, 1);
    CHECK(d > 10 && r > 10 && d != r);
    CHECK(count(pl, MENU_MARK_X, row_y(3), 8, MENU_ROW_H, 1) == 0);
    CHECK(count(pl, MENU_MARK_X, row_y(0), 8, MENU_ROW_H, 1) == 0);   // the highlighted row shows white markers
    // one row both default and running: the star, same pixels as a plain default
    make(4, 0, 1, 1, 3);
    menu_render_full(&m, NULL, NULL, pl2);
    CHECK(count(pl2, MENU_MARK_X, row_y(1), 8, MENU_ROW_H, 1) == d);
    // markers on the highlighted row are white
    make(4, 0, 1, 2, 1);
    menu_render_full(&m, NULL, NULL, pl);
    CHECK(count(pl, MENU_MARK_X, row_y(1), 8, MENU_ROW_H, 2) == d);
    // the running image is named in the hint line; hidden in the config, it is still a row (never hidden)
    make(3, 0, 0, 2, 0);
    cfg.item[cfg.n++] = (menu_item_t){.crc = ent[2].crc32, .size = ent[2].size, .flags = MENU_FLAG_HIDDEN};
    menu_init(&m, ent, 3, &cfg, 0, 2, 0);
    CHECK(m.nrows == 3 && menu_row_is_running(&m, 2));
    menu_render_full(&m, NULL, NULL, pl);
    CHECK(count(pl, MENU_HINT_X, MENU_HINT_Y, 400, MENU_HINT_H, 1) > 50);
}

static void test_hint_line_long_running_name(void) {
    // a running image with a full-length name (MENU_NAME_MAX): it ends two characters short of the key hints
    make(3, 0, 0, 1, 0);
    name_row(1, "Kickstart 3.1 (A500/A600/A2000)x", "");
    menu_render_full(&m, NULL, NULL, pl);
    int keys_x = MENU_HINT_X + MENU_HINT_W - 33 * MENU_CHAR_W;   // "Esc cancel . D default . 1-9 pick"
    int name_end = MENU_HINT_X + (9 + MENU_NAME_MAX) * MENU_CHAR_W;
    CHECK(name_end <= keys_x - 2 * MENU_CHAR_W);
    CHECK(count(pl, name_end, MENU_HINT_Y, keys_x - name_end, MENU_HINT_H, 1) == 0);   // the gap stays clear
    CHECK(count(pl, name_end - MENU_CHAR_W, MENU_HINT_Y, MENU_CHAR_W, MENU_HINT_H, 1) > 0);   // the name's last char
    CHECK(count(pl, keys_x, MENU_HINT_Y, MENU_CHAR_W, MENU_HINT_H, 1) > 0);   // the "E" of Esc
}

static void test_status_line(void) {
    make(3, 10, 0, -1, 0);
    m.counting = true; m.remaining_ms = 7000;
    menu_render_full(&m, NULL, NULL, pl);
    m.counting = false;
    menu_render_full(&m, NULL, NULL, pl2);
    int differs = 0;
    for (int y = MENU_STATUS_Y; y < MENU_STATUS_Y + MENU_STATUS_H; y++) differs |= memcmp(&pl[y * 40], &pl2[y * 40], 80) != 0;
    CHECK(differs);
    for (int y = 0; y < MENU_STATUS_Y; y++) CHECK(!memcmp(&pl[y * 40], &pl2[y * 40], 80));
    CHECK(count(pl, MENU_STATUS_X, MENU_STATUS_Y, MENU_STATUS_W, MENU_STATUS_H, 1) > 50);
}

static bool rows_same(const uint16_t *a, const uint16_t *b, int y0, int h) {
    for (int y = y0; y < y0 + h; y++)
        if (memcmp(&a[y * 40], &b[y * 40], 80) || memcmp(&a[MENU_PLANE_WORDS + y * 40], &b[MENU_PLANE_WORDS + y * 40], 80))
            return false;
    return true;
}

// The ROM: folder: its row on the top level, the folder's rows, the fetch's status line (dirty: only what changed).
static menu_lib_entry_t libc[30];
static void make_lib(void) {
    memset(libc, 0, sizeof libc);
    for (int k = 0; k < 30; k++) {
        libc[k] = (menu_lib_entry_t){.crc = 0xabcd0000u + (uint32_t)k, .size = 512u * 1024u};
        strcpy(libc[k].name, "Kickstart 3.1");
    }
}
static void test_folder_and_fetch(void) {
    // A library entry looks like a board row named the same with the note "on board" (its markers too) or none.
    make(3, 0, 0, 0, 0);
    name_row(2, "Kickstart 3.1", "");
    menu_init(&m, ent, 3, &cfg, 0, 0, 0);
    menu_render_full(&m, NULL, NULL, pl2);
    make(2, 0, 0, 0, 0);
    make_lib();
    menu_init(&m, ent, 2, &cfg, 0, 0, 0);
    menu_folder(&m, libc, 30);
    menu_render_full(&m, NULL, NULL, pl);
    CHECK(rows_same(pl, pl2, 0, row_y(2)) && !rows_same(pl, pl2, row_y(2), MENU_ROW_H));   // the ROM: row
    CHECK(count(pl, MENU_MARK_X, row_y(2), 8, MENU_ROW_H, 1) > 8);                          // its folder marker
    CHECK(count(pl, MENU_NOTE_X, row_y(2), 24 * 8, MENU_ROW_H, 1) > 20);                   // "folder"
    m2 = m;
    m.hl = 2;
    CHECK(menu_key(&m, 0x44) == MA_REDRAW && m.in_folder);
    menu_lines_t d = menu_render_dirty(&m2, &m);
    CHECK(d.first <= row_y(0) && d.last >= MENU_STATUS_Y + MENU_STATUS_H - 1);   // the list and the status line
    menu_render_full(&m, NULL, NULL, pl);
    CHECK(count(pl, MENU_MARK_X, row_y(0), 8, MENU_ROW_H, 2) > 8);              // Back's marker, highlighted (white)
    CHECK(count(pl, MENU_ROW_X, row_y(2), MENU_ROW_W, MENU_ROW_H, 1) == 0);     // Back, Loading..., nothing below
    CHECK(count(pl, MENU_ROW_X, row_y(1), MENU_ROW_W, MENU_ROW_H, 1) > 20);
    // A page: only the rows that changed (Loading... became an entry, a new Loading... below).
    m2 = m;
    menu_lib_update(&m, 1, true);
    d = menu_render_dirty(&m2, &m);
    CHECK(d.first == row_y(1) && d.last == row_y(3) - 1);
    menu_render_full(&m2, NULL, NULL, pl2);
    menu_render_full(&m, NULL, NULL, pl);
    CHECK(rows_same(pl, pl2, 0, row_y(1)) && rows_same(pl, pl2, row_y(3), MENU_SCREEN_H - row_y(3)));
    // The entry's row is a board row's: same name, no note (not on the board), no marker.
    menu_t top;
    make(3, 0, 0, 0, 0);
    name_row(2, "Kickstart 3.1", "");
    menu_init(&top, ent, 3, &cfg, 0, -1, 0);
    top.hl = 2;
    menu_render_full(&top, NULL, NULL, pl2);   // (before make: top reads ent and cfg)
    make(2, 0, 0, 0, 0);
    menu_init(&m, ent, 2, &cfg, 0, 0, 0);
    menu_folder(&m, libc, 30);
    m.hl = 2;
    menu_key(&m, 0x44);
    menu_lib_update(&m, 1, true);
    m.hl = 1;
    menu_render_full(&m, NULL, NULL, pl);
    for (int y = 0; y < MENU_ROW_H; y++)   // row 1 there, row 2 here: the list box's words (x 0-479), not the buttons
        CHECK(!memcmp(&pl[(row_y(1) + y) * 40], &pl2[(row_y(2) + y) * 40], 60) &&
              !memcmp(&pl[MENU_PLANE_WORDS + (row_y(1) + y) * 40], &pl2[MENU_PLANE_WORDS + (row_y(2) + y) * 40], 60));
    // On the board: "on board".
    libc[0].crc = ent[1].crc32; libc[0].size = ent[1].size;
    m2 = m;
    menu_render_full(&m, NULL, NULL, pl2);
    CHECK(count(pl2, MENU_NOTE_X, row_y(1), 24 * 8, MENU_ROW_H, 2) > 20);
    libc[0].crc = 0xabcd0000u; libc[0].size = 512u * 1024u;
    // Fetching: the status line changes, nothing else.
    m2 = m;
    CHECK(menu_key(&m, 0x44) == MA_REDRAW && m.fetch == 0);
    d = menu_render_dirty(&m2, &m);
    CHECK(d.first == MENU_STATUS_Y && d.last == MENU_STATUS_Y + MENU_STATUS_H - 1);
    menu_render_full(&m2, NULL, NULL, pl2);
    menu_render_full(&m, NULL, NULL, pl);
    CHECK(rows_same(pl, pl2, 0, MENU_STATUS_Y) && !rows_same(pl, pl2, MENU_STATUS_Y, MENU_STATUS_H));
    CHECK(rows_same(pl, pl2, MENU_STATUS_Y + MENU_STATUS_H, MENU_SCREEN_H - MENU_STATUS_Y - MENU_STATUS_H));
    // Progress: only the status line, and only when the percentage moves.
    m2 = m;
    menu_fetch_progress(&m, 0);
    d = menu_render_dirty(&m2, &m);
    CHECK(d.first == MENU_STATUS_Y && d.last == MENU_STATUS_Y + MENU_STATUS_H - 1);
    m2 = m;
    menu_fetch_progress(&m, 0);
    d = menu_render_dirty(&m2, &m);
    CHECK(d.first > d.last);
    for (int p = 0; p <= 100; p += 7) {   // the text grows with the digits, and stays on the line
        menu_fetch_progress(&m, p);
        menu_render_full(&m, NULL, NULL, pl);
        CHECK(count(pl, MENU_STATUS_X, MENU_STATUS_Y, MENU_STATUS_W, MENU_STATUS_H, 1) > 100);
    }
    menu_fetch_progress(&m, 100);
    menu_render_full(&m, NULL, NULL, pl);
    menu_fetch_progress(&m, 99);
    menu_render_full(&m, NULL, NULL, pl2);
    CHECK(!rows_same(pl, pl2, MENU_STATUS_Y, MENU_STATUS_H));
    // A full-length name at 100% fits the status line.
    strcpy(libc[0].name, "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW");
    menu_render_full(&m, NULL, NULL, pl);
    CHECK(count(pl, MENU_STATUS_X + MENU_STATUS_W, MENU_STATUS_Y, MENU_SCREEN_W - MENU_STATUS_X - MENU_STATUS_W, MENU_STATUS_H, 1) == 0);
    CHECK(count(pl, MENU_STATUS_X + 70 * MENU_CHAR_W, MENU_STATUS_Y, 3 * MENU_CHAR_W, MENU_STATUS_H, 1) > 0);   // "cancel"'s end
    // Failed: the status line again, different from both.
    m2 = m;
    menu_fetch_failed(&m);
    d = menu_render_dirty(&m2, &m);
    CHECK(d.first == MENU_STATUS_Y && d.last == MENU_STATUS_Y + MENU_STATUS_H - 1);
    menu_render_full(&m, NULL, NULL, pl2);
    CHECK(!rows_same(pl, pl2, MENU_STATUS_Y, MENU_STATUS_H));
    CHECK(count(pl2, MENU_STATUS_X, MENU_STATUS_Y, 12 * MENU_CHAR_W, MENU_STATUS_H, 1) > 30);
    // "Couldn't load ROM:" in place of Loading...: that row only.
    m2 = m;
    menu_lib_failed(&m);
    d = menu_render_dirty(&m2, &m);
    CHECK(d.first == row_y(2) && d.last == row_y(3) - 1);
    // Back at the top level: the whole list, and the status line (no "Esc back").
    m2 = m;
    menu_key(&m, 0x45);
    CHECK(!m.in_folder);
    d = menu_render_dirty(&m2, &m);
    CHECK(d.first <= row_y(0) && d.last >= MENU_STATUS_Y + MENU_STATUS_H - 1);
}

// The folder alone (nothing on the board to boot): "Waiting", never "Boots in N", whatever the config's countdown.
static void test_folder_only_waits(void) {
    make(0, 10, -1, -1, -1);
    menu_render_full(&m, NULL, NULL, pl2);           // no rows at all: Waiting
    make_lib();
    menu_folder(&m, libc, 30);
    CHECK(m.nrows == 1 && menu_countdown_secs(&m) == 0);
    menu_render_full(&m, NULL, NULL, pl);
    CHECK(rows_same(pl, pl2, MENU_STATUS_Y, MENU_STATUS_H));
}

// The look is pinned by a CRC of one fixed render (fallback font). Change the look on purpose: look at menu.ppm (make
// menu_png), then update GOLDEN_CRC from the line this prints.
#define GOLDEN_CRC 0x94c36ccdu   // key hints "D default": a full-length running name fits beside them
static void test_golden(void) {
    make(8, 10, 1, 2, 3);
    name_row(0, "Kickstart 1.3", "A500");
    name_row(1, "Kickstart 3.1", "A1200 / A4000");
    name_row(3, "Diag ROM", "WWWWWWWWWWWWWWWWWWWWWWWW");
    m.counting = true; m.remaining_ms = 6500;
    menu_render_full(&m, "My Amiga", NULL, pl);
    uint32_t c = crc_of(pl);
    if (c != GOLDEN_CRC) printf("    golden CRC is 0x%08x\n", c);
    CHECK(c == GOLDEN_CRC);
}

// The golden case on a board that shows the folder (menu_run.c adds it on 16-bit boards; the golden render above is
// without it, so its CRC is unchanged): the same screen but for the ROM: row below the eighth.
static void test_golden_folder(void) {
    make(8, 10, 1, 2, 3);
    name_row(0, "Kickstart 1.3", "A500");
    name_row(1, "Kickstart 3.1", "A1200 / A4000");
    name_row(3, "Diag ROM", "WWWWWWWWWWWWWWWWWWWWWWWW");
    m.counting = true; m.remaining_ms = 6500;
    menu_render_full(&m, "My Amiga", NULL, pl2);
    make_lib();
    menu_folder(&m, libc, 30);
    menu_render_full(&m, "My Amiga", NULL, pl);
    CHECK(rows_same(pl, pl2, 0, row_y(8)) && !rows_same(pl, pl2, row_y(8), MENU_ROW_H));
    CHECK(rows_same(pl, pl2, row_y(9), MENU_SCREEN_H - row_y(9)));
}

// The look's show bits: the notes column and the key hints line, drawn or left blank; nothing else moves. The golden
// screen (both shown, the default) is unchanged by them.
static void test_show_bits(void) {
    make(8, 10, 1, 2, 3);
    name_row(0, "Kickstart 1.3", "A500");
    name_row(1, "Kickstart 3.1", "A1200 / A4000");
    m.counting = true; m.remaining_ms = 6500;
    menu_render_full(&m, "My Amiga", NULL, pl2);   // both shown
    menu_look_set_shows(&cfg.look, MENU_SHOW_HINTS);   // the notes off
    menu_render_full(&m, "My Amiga", NULL, pl);
    for (int r = 0; r < 3; r++) {   // row 0's and 1's notes gone (row 3, highlighted: its bar, no text)
        int bg = r == 3 ? 3 : 0;
        CHECK(count(pl, MENU_NOTE_X, row_y(r), MENU_ROW_X + MENU_ROW_W - MENU_NOTE_X, MENU_ROW_H, bg) ==
              (MENU_ROW_X + MENU_ROW_W - MENU_NOTE_X) * MENU_ROW_H);
        CHECK(!memcmp(&pl[row_y(r) * 40], &pl2[row_y(r) * 40], 2 * (MENU_NOTE_X / 16)));   // the marker and name the same
    }
    CHECK(!rows_same(pl, pl2, row_y(0), MENU_ROW_H) && rows_same(pl, pl2, row_y(2), MENU_ROW_H));   // row 2 has no note
    CHECK(rows_same(pl, pl2, 0, row_y(0)) && rows_same(pl, pl2, row_y(8), MENU_SCREEN_H - row_y(8)));
    menu_look_set_shows(&cfg.look, MENU_SHOW_NOTES);   // the hints off: the line blank, all else as shown
    menu_render_full(&m, "My Amiga", NULL, pl);
    CHECK(count(pl, 0, MENU_HINT_Y, MENU_SCREEN_W, MENU_HINT_H, 0) == MENU_SCREEN_W * MENU_HINT_H);
    CHECK(count(pl2, 0, MENU_HINT_Y, MENU_SCREEN_W, MENU_HINT_H, 1) > 100);
    CHECK(rows_same(pl, pl2, 0, MENU_HINT_Y) && rows_same(pl, pl2, MENU_HINT_Y + MENU_HINT_H, MENU_SCREEN_H - MENU_HINT_Y - MENU_HINT_H));
    // In the ROM: folder the column is the folder's own ("on board"): it stays with the notes off.
    make(2, 0, 0, 0, 0);
    make_lib();
    libc[0].crc = ent[1].crc32; libc[0].size = ent[1].size;   // on the board
    menu_look_set_shows(&cfg.look, 0);
    menu_init(&m, ent, 2, &cfg, 0, 0, 0);
    menu_folder(&m, libc, 30);
    menu_render_full(&m, NULL, NULL, pl);
    CHECK(count(pl, MENU_NOTE_X, row_y(2), 24 * 8, MENU_ROW_H, 1) == 0);   // the ROM: row's "folder": off
    menu_lib_update(&m, 3, false);
    CHECK(menu_key(&m, 0x03) == MA_REDRAW && menu_key(&m, 0x44) == MA_REDRAW && m.in_folder);   // 3, Return: in
    menu_render_full(&m, NULL, NULL, pl);
    CHECK(count(pl, MENU_NOTE_X, row_y(1), 24 * 8, MENU_ROW_H, 1) + count(pl, MENU_NOTE_X, row_y(1), 24 * 8, MENU_ROW_H, 2) > 20);
}

// ---- the icon layout

// make(), in the icon layout; the folder after the images if folder (libc's 30 entries as its cache).
static void make_icons(int n, int countdown, int def, int running, int start, bool folder) {
    make(n, countdown, def, running, start);
    cfg.look.layout = MENU_LAYOUT_ICONS;
    menu_init(&m, ent, n, &cfg, def, running, start);
    if (folder) { make_lib(); menu_folder(&m, libc, 30); }
}
static int cell_x(int i) { return MENU_CELL_X + i * MENU_CELL_W; }

static void test_icons_draw(void) {
    make_icons(7, 0, 0, 1, 5, false);   // top 2: cells show 2-5, 5 highlighted (cell 3)
    name_row(2, "Kickstart 3.1", "a note");
    name_row(4, "Kickstart 3.2.2 for the A1200 wi", "");   // 32 characters: two lines
    menu_render_full(&m, NULL, NULL, pl);
    CHECK(m.top == 2 && m.hl == 5);
    // the highlighted cell: a 2 px frame in the accent; the others none
    int x = cell_x(3), y = MENU_CELL_Y;
    CHECK(count(pl, x, y, MENU_CELL_W, 2, 3) == 2 * MENU_CELL_W && count(pl, x, y + MENU_CELL_H - 2, MENU_CELL_W, 2, 3) == 2 * MENU_CELL_W);
    CHECK(count(pl, x, y, 2, MENU_CELL_H, 3) == 2 * MENU_CELL_H && count(pl, x + MENU_CELL_W - 2, y, 2, MENU_CELL_H, 3) == 2 * MENU_CELL_H);
    for (int i = 0; i < 3; i++) CHECK(count(pl, cell_x(i), y, MENU_CELL_W, 2, 3) == 0);
    // its name light on the accent (no text colour there); the others' in the text colour on the background
    int ny = y + MENU_ICON_NAME_DY;
    CHECK(count(pl, x + 2, ny, MENU_CELL_W - 4, MENU_ROW_H, 2) > 20 && count(pl, x + 2, ny, MENU_CELL_W - 4, MENU_ROW_H, 1) == 0);
    CHECK(count(pl, cell_x(0) + 2, ny, MENU_CELL_W - 4, MENU_ROW_H, 1) > 20 && count(pl, cell_x(0), ny, MENU_CELL_W, MENU_ROW_H, 3) == 0);
    // the chip: the body in the text colour, the label the background with the version on it in the text colour
    int cx = cell_x(0) + MENU_CHIP_DX, cy = y + MENU_CHIP_DY;
    CHECK(px(pl, cx + 4, cy + 8) == 1 && px(pl, cx + 60, cy + 30) == 1);   // the body
    CHECK(px(pl, cx + 5, cy + 2) == 2 && px(pl, cx + 2, cy + 2) == 0);     // a leg, the gap before it
    CHECK(count(pl, cx + 8, cy + 13, 48, 14, 1) > 10 && count(pl, cx + 8, cy + 13, 48, 14, 0) > 300);   // "3.1" on its label
    // the long name in two lines, both inside the cell; the short ones in one
    CHECK(count(pl, cell_x(2), ny, MENU_CELL_W, MENU_ROW_H, 1) > 20 && count(pl, cell_x(2), ny + MENU_ROW_H, MENU_CELL_W, MENU_ROW_H, 1) > 20);
    CHECK(count(pl, cell_x(0), ny + MENU_ROW_H, MENU_CELL_W, MENU_ROW_H, 1) == 0);
    // the notes aren't shown in the icons: only the name
    // markers: the running one (entry 1) is off screen; the default (0) too
    for (int i = 0; i < 4; i++) CHECK(count(pl, cell_x(i) + MENU_ICON_MARK_DX, y + MENU_ICON_MARK_DY, 8, 8, 1) == 0);
    // both arrows (icons off screen both ways)
    CHECK(count(pl, MENU_IARROW_LEFT_X + 2, MENU_IARROW_Y + 2, MENU_IARROW_W - 4, MENU_IARROW_H - 4, 1) >= 30);
    CHECK(count(pl, MENU_IARROW_RIGHT_X + 2, MENU_IARROW_Y + 2, MENU_IARROW_W - 4, MENU_IARROW_H - 4, 1) >= 30);
    CHECK(px(pl, MENU_IARROW_LEFT_X, MENU_IARROW_Y) == 2 && px(pl, MENU_IARROW_RIGHT_X + MENU_IARROW_W - 1, MENU_IARROW_Y + MENU_IARROW_H - 1) == 1);
    // the buttons in a row, raised, labelled
    int bx[3] = {MENU_IBTN_BOOT_X, MENU_IBTN_DEFAULT_X, MENU_IBTN_CANCEL_X};
    for (int i = 0; i < 3; i++) {
        CHECK(px(pl, bx[i] + 40, MENU_IBTN_Y) == 2 && px(pl, bx[i] + 40, MENU_IBTN_Y + MENU_BTN_H - 1) == 1);
        CHECK(count(pl, bx[i] + 2, MENU_IBTN_Y + 2, MENU_BTN_W - 4, MENU_BTN_H - 4, 1) > 20);
    }
    // the list's box isn't there (its bevel's bottom edge, below the buttons)
    CHECK(count(pl, MENU_LIST_X, MENU_LIST_Y + MENU_LIST_H - 2, MENU_LIST_W, 2, 0) == 2 * MENU_LIST_W);
    // the first screen: no left arrow; markers beside the chips (default 0 a star, running 1)
    make_icons(7, 0, 0, 1, 0, false);
    menu_render_full(&m, NULL, NULL, pl);
    CHECK(count(pl, MENU_IARROW_LEFT_X, MENU_IARROW_Y, MENU_IARROW_W, MENU_IARROW_H, 0) == MENU_IARROW_W * MENU_IARROW_H);
    CHECK(count(pl, MENU_IARROW_RIGHT_X + 2, MENU_IARROW_Y + 2, MENU_IARROW_W - 4, MENU_IARROW_H - 4, 1) >= 30);
    CHECK(count(pl, cell_x(0) + MENU_ICON_MARK_DX, y + MENU_ICON_MARK_DY, 8, 8, 1) > 5);
    CHECK(count(pl, cell_x(1) + MENU_ICON_MARK_DX, y + MENU_ICON_MARK_DY, 8, 8, 1) > 5);
    CHECK(count(pl, cell_x(2) + MENU_ICON_MARK_DX, y + MENU_ICON_MARK_DY, 8, 8, 1) == 0);
    // nothing drawn between the cells and the arrows, nor below the cells above the buttons
    CHECK(count(pl, 0, MENU_CELL_Y + MENU_CELL_H, MENU_SCREEN_W, MENU_IBTN_Y - MENU_CELL_Y - MENU_CELL_H, 0) ==
          MENU_SCREEN_W * (MENU_IBTN_Y - MENU_CELL_Y - MENU_CELL_H));
    // a ROM that isn't a Kickstart: "ROM" on its chip; an unknown Kickstart: its version numbers
    make_icons(2, 0, 0, 1, 0, false);
    ent[0].kick = false;
    menu_render_full(&m, NULL, NULL, pl);
    ent[0].kick = true; ent[0].ver = 44; ent[0].rev = 2;
    menu_render_full(&m, NULL, NULL, pl2);
    CHECK(!rows_same(pl, pl2, MENU_CELL_Y + MENU_CHIP_DY + 13, 14));
    // the status line: "ROM n of m" with no countdown (the list says "Waiting"), and the icons' keys
    make_icons(3, 0, 0, 1, 1, false);
    menu_render_full(&m, NULL, NULL, pl);
    make_icons(3, 0, 0, 1, 2, false);
    menu_render_full(&m, NULL, NULL, pl2);
    CHECK(!rows_same(pl, pl2, MENU_STATUS_Y, MENU_STATUS_H));   // "ROM 2 of 3" / "ROM 3 of 3"
    make(3, 0, 0, 1, 1);
    menu_render_full(&m, NULL, NULL, pl2);
    CHECK(!rows_same(pl, pl2, MENU_STATUS_Y, MENU_STATUS_H) && rows_same(pl, pl2, MENU_HINT_Y, MENU_HINT_H));
}

// The folder icon, and its folder shown as the list (the list's look exactly); Back draws the icons again.
static void test_icons_folder(void) {
    make_icons(3, 0, 0, 1, 0, true);
    CHECK(m.nrows == 4 && menu_key(&m, 0x04) == MA_REDRAW && m.hl == 3);
    menu_render_full(&m, NULL, NULL, pl);
    int cx = cell_x(3) + MENU_CHIP_DX, cy = MENU_CELL_Y + MENU_CHIP_DY;
    CHECK(count(pl, cx, cy, MENU_CHIP_W, MENU_CHIP_H, 2) > 1000);   // a light folder, not a black chip
    CHECK(count(pl, cell_x(3), MENU_CELL_Y + MENU_ICON_NAME_DY, MENU_CELL_W, MENU_ROW_H, 2) > 10);   // "ROM:", highlighted
    menu_t before = m;
    CHECK(menu_key(&m, 0x44) == MA_REDRAW && m.in_folder);
    menu_lines_t d = menu_render_dirty(&before, &m);
    CHECK(d.first == 0 && d.last == MENU_SCREEN_H - 1);   // a different screen: all of it
    menu_render_full(&m, NULL, NULL, pl);
    // the same folder in a list-layout menu: the same pixels
    menu_t li = m;
    li.layout = MENU_LAYOUT_LIST;
    menu_render_full(&li, NULL, NULL, pl2);
    CHECK(!memcmp(pl, pl2, sizeof pl));
    before = m;
    CHECK(menu_key(&m, 0x45) == MA_REDRAW && menu_icons(&m) && m.hl == 3);
    d = menu_render_dirty(&before, &m);
    CHECK(d.first == 0 && d.last == MENU_SCREEN_H - 1);
}

// The dirty range is right for the icons (and the list), whatever happens: outside it, the two renders are the same.
// A long walk of keys, clicks and ticks over a menu with the folder, through it and back.
static void test_icons_dirty(void) {
    static const uint8_t keys[] = {0x4e, 0x4f, 0x4c, 0x4d, 0x44, 0x45, 0x22, 0x01, 0x03, 0x05, 0x08, 0x0a, 0x0a, 0x44, 0x5f};
    for (int layout = 0; layout < 2; layout++) {
        make(9, 10, 2, 4, 0);
        name_row(1, "Kickstart 3.2.2 for the A1200 wi", "a note");
        cfg.look.layout = (uint8_t)layout;
        menu_init(&m, ent, 9, &cfg, 2, 4, 0);
        make_lib();
        menu_folder(&m, libc, 30);
        uint32_t seed = 12345, t = 0;
        int changes = 0, folders = 0;
        for (int step = 0; step < 3000; step++) {
            seed = seed * 1103515245u + 12345u;
            unsigned r = seed >> 16;
            m2 = m;
            menu_action_t a;
            t += 50 + r % 400;
            switch (r % 5) {
            case 0: case 1: a = menu_key(&m2, keys[r / 5 % sizeof keys]); break;
            case 2: a = menu_click(&m2, (uint16_t)(r / 7 % 640), (uint16_t)(r / 3 % 200), t); break;
            case 3: a = menu_click(&m2, (uint16_t)(cell_x((int)(r / 7 % 4)) + 40), MENU_CELL_Y + 20, t); break;
            default: a = menu_tick(&m2, t); break;
            }
            if (m2.in_folder && m2.lib_n == 0) menu_lib_update(&m2, 12, true);   // a page arrives
            if (a == MA_BOOT || a == MA_CANCEL) continue;   // the menu would end: stay where we were
            folders += m2.in_folder != m.in_folder;
            menu_lines_t d = menu_render_dirty(&m, &m2);
            menu_render_full(&m, "x", NULL, pl);
            menu_render_full(&m2, "x", NULL, pl2);
            bool ok = true;
            for (int y = 0; y < MENU_SCREEN_H && ok; y++) {
                if (y >= d.first && y <= d.last) continue;
                ok = !memcmp(&pl[y * 40], &pl2[y * 40], 80) && !memcmp(&pl[MENU_PLANE_WORDS + y * 40], &pl2[MENU_PLANE_WORDS + y * 40], 80);
            }
            CHECK(ok);
            if (!ok) printf("    step %d layout %d: dirty %d-%d\n", step, layout, d.first, d.last);
            changes += memcmp(pl, pl2, sizeof pl) != 0;
            m = m2;
        }
        if (!(changes > 300 && folders > 10)) printf("    layout %d: %d changes, %d in or out of the folder\n", layout, changes, folders);
        CHECK(changes > 300 && folders > 10);   // the walk really went places
    }
}

// The icon layout's look, pinned by one CRC per case (fallback font). Change it on purpose: look at it (make menu_png;
// ./menu_png out.ppm builtin icons), then update ICON_GOLDEN from the lines this prints. The list's GOLDEN_CRC above is
// untouched by the icons.
static const uint32_t ICON_GOLDEN[5] = {0x000d76ffu, 0xf1f98624u, 0x24cbd41eu, 0xd81f4dd4u, 0xab7cd75cu};
static void test_icons_golden(void) {
    for (int k = 0; k < 5; k++) {
        switch (k) {
        case 0: make_icons(1, 10, 0, 0, 0, false); m.counting = true; m.remaining_ms = 6500; break;   // one image
        case 1:                                                                                       // four, named
            make_icons(4, 10, 1, 2, 3, false);
            name_row(0, "Kickstart 1.3", "A500");
            name_row(1, "Kickstart 3.2.2 for the A1200 wi", "");
            name_row(3, "DiagROM", "");
            ent[3].kick = false;
            m.counting = true; m.remaining_ms = 9100;
            break;
        case 2: make_icons(7, 0, 1, 2, 5, false); break;   // seven, the highlight past the first screen: both arrows
        case 3: make_icons(7, 0, 1, 2, 0, true); menu_key(&m, 0x08); break;   // the folder icon, highlighted, at the end
        default: make_icons(0, 10, -1, -1, 0, true); break;                    // only the folder
        }
        menu_render_full(&m, "My Amiga", NULL, pl);
        uint32_t c = crc_of(pl);
        if (c != ICON_GOLDEN[k]) printf("    icons golden %d CRC is 0x%08x\n", k, c);
        CHECK(c == ICON_GOLDEN[k]);
    }
}

static void test_scroll_arrows(void) {
    // While the rows don't fit: both arrows (black triangles in raised bevels) and the slider between them, its
    // raised knob at the top, moving down with the list, touching the bottom at the end. All on screen: none of it.
    int aw = MENU_ARROW_W, ah = MENU_ARROW_H;
    make(20, 0, 0, -1, 0);   // top 0
    menu_render_full(&m, NULL, NULL, pl);
    CHECK(count(pl, MENU_ARROW_X + 2, MENU_ARROW_UP_Y + 2, aw - 4, ah - 4, 1) > 10);     // the up triangle
    CHECK(count(pl, MENU_ARROW_X + 2, MENU_ARROW_DOWN_Y + 2, aw - 4, ah - 4, 1) > 10);   // the down triangle
    CHECK(px(pl, MENU_ARROW_X, MENU_ARROW_DOWN_Y) == 2 && px(pl, MENU_ARROW_X + aw - 1, MENU_ARROW_DOWN_Y + ah - 1) == 1);
    int up = count(pl, MENU_ARROW_X, MENU_ARROW_UP_Y, aw, ah, 1), down = count(pl, MENU_ARROW_X, MENU_ARROW_DOWN_Y, aw, ah, 1);
    int ky, kh;
    menu_slider(&m, &ky, &kh);
    CHECK(ky == MENU_SLIDER_Y && kh == MENU_SLIDER_H * MENU_ROWS_VISIBLE / 20);
    CHECK(px(pl, MENU_ARROW_X, MENU_SLIDER_Y + MENU_SLIDER_H / 2) == 1);                 // the track: black left edge
    CHECK(px(pl, MENU_ARROW_X + aw - 1, MENU_SLIDER_Y + MENU_SLIDER_H / 2) == 2);        // ... white right edge
    CHECK(px(pl, MENU_ARROW_X + 2, ky + 3) == 2 && px(pl, MENU_ARROW_X + aw - 3, ky + 3) == 1);   // the raised knob
    CHECK(px(pl, MENU_ARROW_X + 2, MENU_SLIDER_Y + MENU_SLIDER_H - 4) != 2);            // nothing raised at the bottom
    make(20, 0, 0, -1, 19);   // the end: the knob at the bottom, the arrows the same
    menu_render_full(&m, NULL, NULL, pl);
    menu_slider(&m, &ky, &kh);
    CHECK(m.top == 8 && ky + kh == MENU_SLIDER_Y + MENU_SLIDER_H);
    CHECK(count(pl, MENU_ARROW_X, MENU_ARROW_UP_Y, aw, ah, 1) == up && count(pl, MENU_ARROW_X, MENU_ARROW_DOWN_Y, aw, ah, 1) == down);
    CHECK(px(pl, MENU_ARROW_X + 2, MENU_SLIDER_Y + MENU_SLIDER_H - 4) == 2);
    make(12, 0, 0, -1, 11);   // all on screen: none
    menu_render_full(&m, NULL, NULL, pl);
    CHECK(count(pl, MENU_ARROW_X, MENU_ARROW_UP_Y, aw, MENU_ARROW_DOWN_Y + ah - MENU_ARROW_UP_Y, 0) ==
          aw * (MENU_ARROW_DOWN_Y + ah - MENU_ARROW_UP_Y));
    // the dirty range covers the knob moving (scrolling off the top, to the end)
    for (int step = 0; step < 2; step++) {
        make(20, 0, 0, -1, step ? 18 : 11);
        m2 = m;
        menu_key(&m2, 0x4d);
        CHECK(m.top != m2.top);
        menu_lines_t d = menu_render_dirty(&m, &m2);
        menu_render_full(&m, NULL, NULL, pl);
        menu_render_full(&m2, NULL, NULL, pl2);
        for (int y = 0; y < MENU_SCREEN_H; y++) {
            if (y >= d.first && y <= d.last) continue;
            CHECK(!memcmp(&pl[y * 40], &pl2[y * 40], 80) && !memcmp(&pl[MENU_PLANE_WORDS + y * 40], &pl2[MENU_PLANE_WORDS + y * 40], 80));
        }
    }
}

// The banner's strip (menu_render_banner): one plane, the four lines centred, pinned by its own golden CRC (the menu's
// above is unchanged). Change the look on purpose: look at banner.ppm (./menu_png menu.ppm builtin banner), then
// update BANNER_GOLDEN_CRC from the line this prints.
#define BANNER_GOLDEN_CRC 0x2fb65437u
static uint32_t crc_banner(const uint16_t *p) {
    uint32_t c = 0;
    for (int i = 0; i < MENU_BANNER_WORDS; i++) {
        uint8_t b[2] = {(uint8_t)(p[i] >> 8), (uint8_t)p[i]};
        c = crc32_update(c, b, 2);
    }
    return c;
}
static int bpx(const uint16_t *p, int x, int y) { return (p[y * 40 + x / 16] >> (15 - (x & 15))) & 1; }
static int bcount(const uint16_t *p, int y0, int y1, int *xmin, int *xmax) {
    int n = 0;
    *xmin = MENU_SCREEN_W; *xmax = -1;
    for (int y = y0; y < y1; y++)
        for (int x = 0; x < MENU_SCREEN_W; x++)
            if (bpx(p, x, y)) { n++; if (x < *xmin) *xmin = x; if (x > *xmax) *xmax = x; }
    return n;
}
static void test_banner(void) {
    make(6, 0, 0, 0, 0);
    ent[2].ver = 37; ent[2].rev = 175;
    menu_banner_t b;
    menu_banner_init(&b, ent, 6, &cfg, 0x3f, 0x3f, 0, 2);
    static uint16_t bp[MENU_BANNER_WORDS + 8];
    for (int i = 0; i < MENU_BANNER_WORDS + 8; i++) bp[i] = 0xaaaa;   // not a clear buffer; nothing past the strip
    menu_render_banner(&b, NULL, bp);
    for (int i = MENU_BANNER_WORDS; i < MENU_BANNER_WORDS + 8; i++) CHECK(bp[i] == 0xaaaa);
    int x0, x1, n;
    // every line's text in its band, centred, nothing between them
    static const int ys[4] = {MENU_BANNER_Y_POS, MENU_BANNER_Y_NAME, MENU_BANNER_Y_VER, MENU_BANNER_Y_KEYS};
    static const int hs[4] = {8, 16, 8, 8};
    for (int k = 0; k < 4; k++) {
        n = bcount(bp, ys[k], ys[k] + hs[k], &x0, &x1);
        CHECK(n > 0 && abs((x0 + x1 + 1) / 2 - MENU_SCREEN_W / 2) <= 8);
        int end = k < 3 ? ys[k + 1] : MENU_BANNER_LINES;
        CHECK(bcount(bp, ys[k] + hs[k], end, &x0, &x1) == 0);
    }
    CHECK(bcount(bp, 0, MENU_BANNER_Y_POS, &x0, &x1) == 0);
    // the name at twice the size: as wide as its glyphs at 16 px each
    const char *name = menu_banner_name(&b, 2);
    n = bcount(bp, MENU_BANNER_Y_NAME, MENU_BANNER_Y_NAME + 16, &x0, &x1);
    CHECK(x1 - x0 + 1 <= (int)strlen(name) * 16 && x1 - x0 + 1 > ((int)strlen(name) - 1) * 16);
    // "(now)" only on the running image: the version line is wider then
    int w_other, w_now;
    bcount(bp, MENU_BANNER_Y_VER, MENU_BANNER_Y_VER + 8, &x0, &x1);
    w_other = x1 - x0;
    b.next = 0;
    menu_render_banner(&b, NULL, bp);
    bcount(bp, MENU_BANNER_Y_VER, MENU_BANNER_Y_VER + 8, &x0, &x1);
    w_now = x1 - x0;
    CHECK(w_now > w_other + 4 * 8);   // " (now)" is 6 characters, and 40.60 one shorter than 37.175
    b.next = 2;
    menu_render_banner(&b, NULL, bp);
    uint32_t c = crc_banner(bp);
    if (c != BANNER_GOLDEN_CRC) printf("    banner golden CRC is 0x%08x\n", c);
    CHECK(c == BANNER_GOLDEN_CRC);
}

int main(void) {
    host_reset_flash();   // the role (which sizes are servable) is read from the settings
    harness_test_t t[] = {
        {"render_fits_and_clips", test_render_fits_and_clips}, {"highlight_colour", test_highlight_colour},
        {"bevel_colours", test_bevel_colours},                 {"planes_layout", test_planes_layout},
        {"dirty_range_for_highlight_move", test_dirty_range},  {"dirty_covers_every_change", test_dirty_covers_every_change},
        {"fallback_font_when_no_topaz", test_fallback_font_when_no_topaz},
        {"topaz_matches_fallback", test_topaz_matches_fallback}, {"markers", test_markers},
        {"hint_line_long_running_name", test_hint_line_long_running_name}, {"status_line", test_status_line},                     {"golden_crc", test_golden},
        {"scroll_arrows", test_scroll_arrows},
        {"show bits: the notes column and the key hints line, drawn or left blank", test_show_bits},
        {"icons: cells, the frame, chips and labels, names in two lines, markers, arrows, buttons, status", test_icons_draw},
        {"icons: the folder icon; the folder as the list; Back: the icons (dirty: the whole screen)", test_icons_folder},
        {"icons and list: the dirty range covers every change of a long walk", test_icons_dirty},
        {"icons: golden CRCs (1, 4, 7 images, the folder icon, the folder alone)", test_icons_golden},
        {"folder: its row, its rows, a page, the fetch's status line (dirty: what changed only)", test_folder_and_fetch},
        {"folder alone: Waiting, no countdown", test_folder_only_waits},
        {"golden with the folder: the ROM: row adds to it, nothing else changes", test_golden_folder},
        {"banner: the strip's four lines, centred; its own golden CRC", test_banner},
    };
    return run_tests(t, sizeof t / sizeof t[0]);
}
