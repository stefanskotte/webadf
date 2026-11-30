#include "menu_render.h"
#include <string.h>
#include "menu_font8.h"
#include "menu_geometry.h"

typedef struct {
    uint16_t *p;
    const topaz_t *font;
} ctx_t;

// ---------------------------------------------------------------------------------------------------
// Pixels

static void put_pixel(ctx_t *c, int x, int y, int col) {
    if (x < 0 || x >= MENU_SCREEN_W || y < 0 || y >= MENU_SCREEN_H) return;
    uint16_t bit = (uint16_t)(0x8000u >> (x & 15));
    uint16_t *w0 = &c->p[y * MENU_LINE_WORDS + x / 16], *w1 = w0 + MENU_PLANE_WORDS;
    *w0 = (col & 1) ? (uint16_t)(*w0 | bit) : (uint16_t)(*w0 & ~bit);
    *w1 = (col & 2) ? (uint16_t)(*w1 | bit) : (uint16_t)(*w1 & ~bit);
}

static void fill(ctx_t *c, int x, int y, int w, int h, int col) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > MENU_SCREEN_W) w = MENU_SCREEN_W - x;
    if (y + h > MENU_SCREEN_H) h = MENU_SCREEN_H - y;
    for (int yy = y; yy < y + h; yy++) {
        for (int wd = x / 16; wd <= (x + w - 1) / 16 && w > 0; wd++) {
            int lo = wd * 16 > x ? wd * 16 : x, hi = wd * 16 + 16 < x + w ? wd * 16 + 16 : x + w;   // [lo, hi)
            uint16_t mask = (uint16_t)((0xffffu >> (lo - wd * 16)) & ~(0xffffu >> (hi - wd * 16)));
            uint16_t *w0 = &c->p[yy * MENU_LINE_WORDS + wd], *w1 = w0 + MENU_PLANE_WORDS;
            *w0 = (col & 1) ? (uint16_t)(*w0 | mask) : (uint16_t)(*w0 & ~mask);
            *w1 = (col & 2) ? (uint16_t)(*w1 | mask) : (uint16_t)(*w1 & ~mask);
        }
    }
}

// A 2 px bevel inside the rectangle: raised = white top and left, black bottom and right (Kickstart 2.0).
static void bevel(ctx_t *c, int x, int y, int w, int h, int t) {
    fill(c, x, y, w, t, MENU_COL_WHITE);
    fill(c, x, y, t, h, MENU_COL_WHITE);
    fill(c, x, y + h - t, w, t, MENU_COL_BLACK);
    fill(c, x + w - t, y, t, h, MENU_COL_BLACK);
}

// ---------------------------------------------------------------------------------------------------
// Text

static uint8_t glyph_row(const ctx_t *c, uint8_t ch, int y) {
    if (ch < 0x20 || (ch >= 0x7f && ch < 0xa0)) ch = '?';
    return c->font ? topaz_row(c->font, ch, y) : menu_font8_row(ch, y);
}

static int str_len(const char *s, int max) {
    int n = 0;
    while (s && n < max && s[n]) n++;
    return n;
}

// s[0..n) with its top left at (x, y), pixels only inside [clip0, clip1); returns the x after the text.
static int text(ctx_t *c, int x, int y, const char *s, int n, int col, int clip0, int clip1) {
    for (int i = 0; i < n; i++, x += MENU_CHAR_W) {
        for (int r = 0; r < 8; r++) {
            uint8_t g = glyph_row(c, (uint8_t)s[i], r);
            for (int b = 0; b < 8; b++)
                if ((g & (0x80 >> b)) && x + b >= clip0 && x + b < clip1) put_pixel(c, x + b, y + r, col);
        }
    }
    return x;
}

// A string of at most `max` characters, at x, in a text line starting at y; unclipped but for the screen.
static int line_text(ctx_t *c, int x, int y, const char *s, int max, int col) {
    return text(c, x, y, s, str_len(s, max), col, 0, MENU_SCREEN_W);
}

// Markers: Topaz has neither a star nor a pointer, so they are bitmaps (leftmost pixel in bit 7).
static const uint8_t mark_default[8] = {0x20, 0x20, 0xf8, 0x70, 0x70, 0xd8, 0x88, 0x00};
static const uint8_t mark_running[8] = {0x40, 0x60, 0x70, 0x78, 0x70, 0x60, 0x40, 0x00};
static const uint8_t mark_folder[8] = {0x00, 0x70, 0x88, 0xfe, 0x82, 0x82, 0xfe, 0x00};   // a folder, tab top left
static const uint8_t mark_back[8] = {0x04, 0x0c, 0x1c, 0x3c, 0x1c, 0x0c, 0x04, 0x00};     // the running mark, mirrored

static void mark(ctx_t *c, int x, int y, const uint8_t *bm, int col) {
    for (int r = 0; r < 8; r++)
        for (int b = 0; b < 8; b++)
            if (bm[r] & (0x80 >> b)) put_pixel(c, x + b, y + r, col);
}

// ---------------------------------------------------------------------------------------------------
// The parts of the screen

#define TEXT_DY 1   // an 8 px glyph in a 10 px row

// The config's look (menu_config.h), the default one without a config.
static const menu_look_t *look_of(const menu_t *m) {
    static const menu_look_t def;   // all zeros: the default look
    return m->c ? &m->c->look : &def;
}
// What the look shows (MENU_SHOW_*).
static bool shows(const menu_t *m, uint8_t what) { return (menu_look_shows(look_of(m)) & what) != 0; }

static void draw_row(ctx_t *c, const menu_t *m, int r, int row) {
    int y = MENU_ROW_Y + r * MENU_ROW_H;
    bool hl = row == m->hl;
    int fg = hl ? MENU_COL_WHITE : MENU_COL_BLACK;
    fill(c, MENU_ROW_X, y, MENU_ROW_W, MENU_ROW_H, hl ? MENU_COL_BLUE : MENU_COL_BG);
    int kind = menu_row_kind(m, row);
    if (kind == MENU_RK_FOLDER) mark(c, MENU_MARK_X, y + TEXT_DY, mark_folder, fg);
    else if (kind == MENU_RK_BACK) mark(c, MENU_MARK_X, y + TEXT_DY, mark_back, fg);
    else if (menu_row_is_default(m, row)) mark(c, MENU_MARK_X, y + TEXT_DY, mark_default, fg);   // both: the star wins
    else if (menu_row_is_running(m, row)) mark(c, MENU_MARK_X, y + TEXT_DY, mark_running, fg);
    const char *name = menu_row_name(m, row), *note = menu_row_note(m, row);
    // The notes column off (the look): blank at the top level. In the ROM: folder it says what an entry is ("on board",
    // "Return: retry"), which is the folder's own, not a note: it stays.
    if (!m->in_folder && !shows(m, MENU_SHOW_NOTES)) note = "";
    int nn = str_len(name, MENU_NAME_MAX), nl = str_len(note, MENU_NOTE_MAX);
    text(c, MENU_NAME_X, y + TEXT_DY, name, nn, fg, MENU_NAME_X, MENU_NOTE_X);
    text(c, MENU_ROW_X + MENU_ROW_W - nl * MENU_CHAR_W, y + TEXT_DY, note, nl, fg, MENU_NOTE_X, MENU_ROW_X + MENU_ROW_W);
}

// A scroll arrow: a raised bevel with a black triangle, pointing up (up) or down.
static void draw_arrow(ctx_t *c, int y, bool up) {
    bevel(c, MENU_ARROW_X, y, MENU_ARROW_W, MENU_ARROW_H, 2);
    for (int r = 0; r < 6; r++) {   // rows of 2, 4, ... 12 pixels, centred
        int w = 2 + 2 * r, yy = up ? y + 7 + r : y + MENU_ARROW_H - 8 - r;
        fill(c, MENU_ARROW_X + (MENU_ARROW_W - w) / 2, yy, w, 1, MENU_COL_BLACK);
    }
}

// While the list is longer than the screen: both arrows, and between them a sunken track (black top and left, white
// bottom and right) holding a raised knob whose size and place show the part of the list on screen.
static void draw_scroller(ctx_t *c, const menu_t *m) {
    draw_arrow(c, MENU_ARROW_UP_Y, true);
    draw_arrow(c, MENU_ARROW_DOWN_Y, false);
    fill(c, MENU_ARROW_X, MENU_SLIDER_Y, MENU_ARROW_W, 1, MENU_COL_BLACK);
    fill(c, MENU_ARROW_X, MENU_SLIDER_Y, 1, MENU_SLIDER_H, MENU_COL_BLACK);
    fill(c, MENU_ARROW_X, MENU_SLIDER_Y + MENU_SLIDER_H - 1, MENU_ARROW_W, 1, MENU_COL_WHITE);
    fill(c, MENU_ARROW_X + MENU_ARROW_W - 1, MENU_SLIDER_Y, 1, MENU_SLIDER_H, MENU_COL_WHITE);
    int ky, kh;
    menu_slider(m, &ky, &kh);
    int y0 = ky < MENU_SLIDER_Y + 1 ? MENU_SLIDER_Y + 1 : ky, y1 = ky + kh > MENU_SLIDER_Y + MENU_SLIDER_H - 1
                                                                   ? MENU_SLIDER_Y + MENU_SLIDER_H - 1 : ky + kh;
    bevel(c, MENU_ARROW_X + 2, y0, MENU_ARROW_W - 4, y1 - y0, 2);
}

static void draw_button(ctx_t *c, int y, const char *label) {
    bevel(c, MENU_BTN_X, y, MENU_BTN_W, MENU_BTN_H, 2);
    int n = str_len(label, 14);
    text(c, MENU_BTN_X + (MENU_BTN_W - n * MENU_CHAR_W) / 2, y + (MENU_BTN_H - 8) / 2, label, n, MENU_COL_BLACK,
         MENU_BTN_X + 2, MENU_BTN_X + MENU_BTN_W - 2);
}

// A fetch: "Fetching <name> over Wi-Fi... NN% · Esc cancel" (the percentage from the first bytes on).
static void draw_fetch(ctx_t *c, const menu_t *m, int x, int y) {
    const char *name = m->lib ? m->lib[m->fetch].name : "";
    x = line_text(c, x, y, "Fetching ", 9, MENU_COL_BLACK);
    x = line_text(c, x, y, name[0] ? name : "Kickstart", MENU_NAME_MAX, MENU_COL_BLACK);
    x = m->fetch_keep ? line_text(c, x, y, " to keep...", 11, MENU_COL_BLACK)
                      : line_text(c, x, y, " over Wi-Fi...", 14, MENU_COL_BLACK);
    if (m->fetch_pct >= 0) {
        char d[5] = {' '};
        int n = 1, p = m->fetch_pct;
        if (p >= 100) d[n++] = '1';
        if (p >= 10) d[n++] = (char)('0' + p / 10 % 10);
        d[n++] = (char)('0' + p % 10);
        d[n++] = '%';
        x = text(c, x, y, d, n, MENU_COL_BLACK, 0, MENU_SCREEN_W);
    }
    line_text(c, x, y, " \xb7 Esc cancel", 14, MENU_COL_BLACK);
}

static int put_dec(char *d, unsigned v);

// The icon layout's status line with no countdown: where the highlight is, "ROM n of m" among the images (the
// folder icon: "ROM: folder"), as the list's position would be.
static int draw_position(ctx_t *c, const menu_t *m, int x, int y) {
    if (!m->nrows) return line_text(c, x, y, "Waiting", 7, MENU_COL_BLACK);
    if (menu_row_kind(m, m->hl) == MENU_RK_FOLDER) return line_text(c, x, y, "ROM: folder", 11, MENU_COL_BLACK);
    int images = m->ntop - (m->lib ? 1 : 0);
    char d[24] = "ROM ";
    int n = 4;
    n += put_dec(d + n, (unsigned)m->hl + 1u);
    memcpy(d + n, " of ", 4); n += 4;
    n += put_dec(d + n, (unsigned)images);
    return text(c, x, y, d, n, MENU_COL_BLACK, 0, MENU_SCREEN_W);
}

static void draw_status(ctx_t *c, const menu_t *m) {
    int x = MENU_STATUS_X, y = MENU_STATUS_Y + TEXT_DY, secs = menu_countdown_secs(m);
    bool icons = menu_icons(m);
    if (m->fetch >= 0) {
        draw_fetch(c, m, x, y);
        return;
    }
    if (m->fetch_failed) {
        x = line_text(c, x, y, "Fetch failed", 12, MENU_COL_BLACK);
    } else if (secs > 0) {
        x = line_text(c, x, y, "Boots in ", 9, MENU_COL_BLACK);
        char d[3] = {0};
        int n = 0;
        if (secs >= 10) d[n++] = (char)('0' + secs / 10);
        d[n++] = (char)('0' + secs % 10);
        x = text(c, x, y, d, n, MENU_COL_BLACK, 0, MENU_SCREEN_W);
        x = line_text(c, x, y, " s", 2, MENU_COL_BLACK);
    } else if (icons) {
        x = draw_position(c, m, x, y);
    } else {
        x = line_text(c, x, y, "Waiting", 7, MENU_COL_BLACK);
    }
    x = line_text(c, x, y, icons ? " \xb7 Left/Right choose \xb7 Return boot" : " \xb7 Up/Down choose \xb7 Return boot", 40,
                  MENU_COL_BLACK);
    if (menu_row_fetchable(m)) x = line_text(c, x, y, " once \xb7 K keep", 15, MENU_COL_BLACK);   // the choice: once or kept
    if (m->in_folder) line_text(c, x, y, " \xb7 Esc back", 11, MENU_COL_BLACK);
}

// "Running: <name>" on the left, the keys on the right. The keys are short enough that a whole name (MENU_NAME_MAX)
// fits with two characters to spare; the name is still held to whole characters short of them.
static void draw_hint(ctx_t *c, const menu_t *m) {
    int y = MENU_HINT_Y + TEXT_DY;
    static const char keys[] = "Esc cancel \xb7 D default \xb7 1-9 pick";
    int n = (int)sizeof keys - 1, kx = MENU_HINT_X + MENU_HINT_W - n * MENU_CHAR_W;
    if (m->running_idx >= 0) {
        int x = line_text(c, MENU_HINT_X, y, "Running: ", 9, MENU_COL_BLACK);
        int room = (kx - 2 * MENU_CHAR_W - x) / MENU_CHAR_W;
        line_text(c, x, y, menu_entry_name(m, m->running_idx), room < MENU_NAME_MAX ? room : MENU_NAME_MAX, MENU_COL_BLACK);
    }
    line_text(c, kx, y, keys, n, MENU_COL_BLACK);
}

// ---------------------------------------------------------------------------------------------------
// The icon layout (menu_geometry.h): a row of cells, the buttons under it

// The chip's label: the Kickstart version ("3.1", "3.2.1"; one this file doesn't name: "ver.rev"), "ROM" for an image
// that isn't a Kickstart. At most 6 characters (the label is 48 px).
static int chip_label(const rom_entry_t *e, char *d) {
    if (!e->kick) { memcpy(d, "ROM", 3); return 3; }
    const char *k = rom_kickstart_name(e->ver, e->rev);
    int n = 0;
    if (k) {
        if (!strncmp(k, "Kickstart ", 10)) k += 10;
        while (k[n] && n < 6) { d[n] = k[n]; n++; }
        return n;
    }
    char t[12];
    int tn = put_dec(t, e->ver);
    t[tn++] = '.';
    tn += put_dec(t + tn, e->rev);
    for (n = 0; n < tn && n < 6; n++) d[n] = t[n];
    return n;
}

// A DIP chip seen from above, 64x40 at (x, y): eight legs a side (light), the body (text colour) with its notch on the
// left, the label (background) with the version on it in the text colour: text on the background, which every palette
// keeps readable.
static void draw_chip(ctx_t *c, int x, int y, const rom_entry_t *e) {
    for (int k = 0; k < 8; k++) {
        fill(c, x + 4 + 8 * k, y, 4, 6, MENU_COL_WHITE);
        fill(c, x + 4 + 8 * k, y + MENU_CHIP_H - 6, 4, 6, MENU_COL_WHITE);
    }
    fill(c, x, y + 6, MENU_CHIP_W, MENU_CHIP_H - 12, MENU_COL_BLACK);
    fill(c, x, y + 16, 2, 8, MENU_COL_BG);       // the notch: a half circle, roughly
    fill(c, x + 2, y + 17, 1, 6, MENU_COL_BG);
    fill(c, x + 3, y + 18, 1, 4, MENU_COL_BG);
    fill(c, x + 8, y + 13, 48, 14, MENU_COL_BG);
    char l[8];
    int n = chip_label(e, l);
    text(c, x + 8 + (48 - n * MENU_CHAR_W) / 2, y + 16, l, n, MENU_COL_BLACK, x + 8, x + 56);
}

// The ROM: folder's icon, 64x40 at (x, y): a folder with its tab, outlined in the text colour, filled light.
static void draw_folder_icon(ctx_t *c, int x, int y) {
    fill(c, x + 2, y + 4, 24, 8, MENU_COL_BLACK);    // the tab
    fill(c, x + 4, y + 6, 20, 4, MENU_COL_WHITE);
    fill(c, x, y + 9, MENU_CHIP_W, MENU_CHIP_H - 9, MENU_COL_BLACK);
    fill(c, x + 2, y + 11, MENU_CHIP_W - 4, MENU_CHIP_H - 13, MENU_COL_WHITE);
    fill(c, x + 2, y + 17, MENU_CHIP_W - 4, 2, MENU_COL_BLACK);   // the flap's edge
}

// A name in up to two lines of MENU_ICON_NAME_CHARS: broken at the last space that fits (else at the limit), the second
// line cut at the limit. *n1 the first line's length, *s2 / *n2 where the second starts and its length (0: none).
static void split_name(const char *s, int *n1, int *s2, int *n2) {
    int n = str_len(s, MENU_NAME_MAX), w = MENU_ICON_NAME_CHARS;
    *s2 = *n2 = 0;
    if (n <= w) { *n1 = n; return; }
    int br = -1;
    for (int i = w; i > 0; i--) if (s[i] == ' ') { br = i; break; }
    if (br > 0) { *n1 = br; *s2 = br + 1; }
    else { *n1 = w; *s2 = w; }
    while (*s2 < n && s[*s2] == ' ') (*s2)++;
    *n2 = n - *s2 < w ? n - *s2 : w;
    while (*n1 > 0 && s[*n1 - 1] == ' ') (*n1)--;
}

// Cell i on screen, showing row `row`: the icon, its marker, the name; the highlighted one framed in the accent, its
// name light on the accent.
static void draw_cell(ctx_t *c, const menu_t *m, int i, int row) {
    int x = MENU_CELL_X + i * MENU_CELL_W, y = MENU_CELL_Y;
    bool hl = row == m->hl;
    int kind = menu_row_kind(m, row);
    if (hl) {
        int t = MENU_ICON_FRAME;
        fill(c, x, y, MENU_CELL_W, t, MENU_COL_BLUE);
        fill(c, x, y + MENU_CELL_H - t, MENU_CELL_W, t, MENU_COL_BLUE);
        fill(c, x, y, t, MENU_CELL_H, MENU_COL_BLUE);
        fill(c, x + MENU_CELL_W - t, y, t, MENU_CELL_H, MENU_COL_BLUE);
    }
    if (kind == MENU_RK_FOLDER) draw_folder_icon(c, x + MENU_CHIP_DX, y + MENU_CHIP_DY);
    else draw_chip(c, x + MENU_CHIP_DX, y + MENU_CHIP_DY, &m->e[m->row[row]]);
    int mx = x + MENU_ICON_MARK_DX, my = y + MENU_ICON_MARK_DY;
    if (menu_row_is_default(m, row)) mark(c, mx, my, mark_default, MENU_COL_BLACK);   // both: the star wins
    else if (menu_row_is_running(m, row)) mark(c, mx, my, mark_running, MENU_COL_BLACK);
    const char *name = menu_row_name(m, row);
    int n1, s2, n2;
    split_name(name, &n1, &s2, &n2);
    for (int l = 0; l < 2; l++) {
        const char *s = l ? name + s2 : name;
        int n = l ? n2 : n1, ly = y + MENU_ICON_NAME_DY + l * MENU_ROW_H;
        if (!n) continue;
        int tx = x + (MENU_CELL_W - n * MENU_CHAR_W) / 2;
        if (hl) fill(c, tx - 2, ly, n * MENU_CHAR_W + 4, MENU_ROW_H, MENU_COL_BLUE);
        text(c, tx, ly + TEXT_DY, s, n, hl ? MENU_COL_WHITE : MENU_COL_BLACK, x + MENU_ICON_FRAME,
             x + MENU_CELL_W - MENU_ICON_FRAME);
    }
}

// A scroll arrow beside the icons: a raised bevel with a black triangle pointing left (left) or right.
static void draw_iarrow(ctx_t *c, int x, bool left) {
    bevel(c, x, MENU_IARROW_Y, MENU_IARROW_W, MENU_IARROW_H, 2);
    for (int k = 0; k < 5; k++) {   // columns of 2, 4, ... 10 pixels, centred
        int h = 2 + 2 * k, xx = left ? x + 4 + k : x + MENU_IARROW_W - 5 - k;
        fill(c, xx, MENU_IARROW_Y + (MENU_IARROW_H - h) / 2, 1, h, MENU_COL_BLACK);
    }
}

static void draw_ibutton(ctx_t *c, int x, const char *label) {
    bevel(c, x, MENU_IBTN_Y, MENU_BTN_W, MENU_BTN_H, 2);
    int n = str_len(label, 14);
    text(c, x + (MENU_BTN_W - n * MENU_CHAR_W) / 2, MENU_IBTN_Y + (MENU_BTN_H - 8) / 2, label, n, MENU_COL_BLACK, x + 2,
         x + MENU_BTN_W - 2);
}

static void draw_icons(ctx_t *c, const menu_t *m) {
    for (int i = 0; i < MENU_ICONS_VISIBLE && m->top + i < m->nrows; i++) draw_cell(c, m, i, m->top + i);
    if (menu_more_above(m)) draw_iarrow(c, MENU_IARROW_LEFT_X, true);
    if (menu_more_below(m)) draw_iarrow(c, MENU_IARROW_RIGHT_X, false);
    draw_ibutton(c, MENU_IBTN_BOOT_X, "Boot");
    draw_ibutton(c, MENU_IBTN_DEFAULT_X, "Set default");
    draw_ibutton(c, MENU_IBTN_CANCEL_X, "Cancel");
}

void menu_render_full(const menu_t *m, const char *title, const topaz_t *font, uint16_t *planes) {
    ctx_t cx = {planes, font}, *c = &cx;
    fill(c, 0, 0, MENU_SCREEN_W, MENU_SCREEN_H, MENU_COL_BG);

    fill(c, MENU_TITLE_X, MENU_TITLE_Y, MENU_TITLE_W, MENU_TITLE_H, MENU_COL_BLUE);
    if (!title || !title[0]) title = MENU_TITLE_DEF;
    int tn = str_len(title, MENU_TITLE_MAX);
    text(c, 8, MENU_TITLE_Y + (MENU_TITLE_H - 8) / 2, title, tn, MENU_COL_WHITE, 8, 8 + MENU_TITLE_MAX * MENU_CHAR_W);
    static const char right[] = "Boot ROM menu";
    line_text(c, MENU_TITLE_W - 8 - (int)(sizeof right - 1) * MENU_CHAR_W, MENU_TITLE_Y + (MENU_TITLE_H - 8) / 2, right,
              (int)sizeof right - 1, MENU_COL_WHITE);

    if (menu_icons(m)) {
        draw_icons(c, m);
    } else {
        bevel(c, MENU_LIST_X, MENU_LIST_Y, MENU_LIST_W, MENU_LIST_H, 2);
        for (int r = 0; r < MENU_ROWS_VISIBLE && m->top + r < m->nrows; r++) draw_row(c, m, r, m->top + r);
        if (menu_scrollable(m)) draw_scroller(c, m);
        draw_button(c, MENU_BTN_BOOT_Y, "Boot");
        draw_button(c, MENU_BTN_DEFAULT_Y, "Set default");
        draw_button(c, MENU_BTN_CANCEL_Y, "Cancel");
    }
    draw_status(c, m);
    if (shows(m, MENU_SHOW_HINTS)) draw_hint(c, m);   // off (the look): the line left blank
}

// ---------------------------------------------------------------------------------------------------
// What changed

static bool row_differs(const menu_t *a, const menu_t *b, int r) {
    int ra = a->top + r, rb = b->top + r;
    bool va = ra < a->nrows, vb = rb < b->nrows;
    if (va != vb) return true;
    if (!va) return false;
    return menu_row_id(a, ra) != menu_row_id(b, rb) || (ra == a->hl) != (rb == b->hl) || menu_row_is_default(a, ra) != menu_row_is_default(b, rb) ||
           menu_row_is_running(a, ra) != menu_row_is_running(b, rb);
}

menu_lines_t menu_render_dirty(const menu_t *a, const menu_t *b) {
    menu_lines_t d = {MENU_SCREEN_H, -1};
#define ADD(y0, h) do { if ((y0) < d.first) d.first = (int16_t)(y0); if ((y0) + (h) - 1 > d.last) d.last = (int16_t)((y0) + (h) - 1); } while (0)
    if (a->e != b->e || a->c != b->c || a->lib != b->lib) return (menu_lines_t){0, MENU_SCREEN_H - 1};   // names or notes may differ
    // The icons and the folder's list are different screens: one to the other is all of it.
    if (menu_icons(a) != menu_icons(b)) return (menu_lines_t){0, MENU_SCREEN_H - 1};
    if (menu_icons(a)) {
        for (int i = 0; i < MENU_ICONS_VISIBLE; i++)   // the cells share their lines: one changed is all of them
            if (row_differs(a, b, i)) { ADD(MENU_CELL_Y, MENU_CELL_H); break; }
        if (menu_more_above(a) != menu_more_above(b) || menu_more_below(a) != menu_more_below(b)) ADD(MENU_IARROW_Y, MENU_IARROW_H);
        // the status line: the countdown, or the highlight's position; a fetch (none at this level: for safety)
        if (menu_countdown_secs(a) != menu_countdown_secs(b) || a->hl != b->hl || a->nrows != b->nrows ||
            a->fetch != b->fetch || a->fetch_pct != b->fetch_pct || a->fetch_failed != b->fetch_failed ||
            menu_row_fetchable(a) != menu_row_fetchable(b))
            ADD(MENU_STATUS_Y, MENU_STATUS_H);
        if (a->running_idx != b->running_idx) ADD(MENU_HINT_Y, MENU_HINT_H);
        if (d.last < d.first) return (menu_lines_t){0, -1};
        return d;
    }
    for (int r = 0; r < MENU_ROWS_VISIBLE; r++)
        if (row_differs(a, b, r)) ADD(MENU_ROW_Y + r * MENU_ROW_H, MENU_ROW_H);
    int ay, ah, by, bh;   // the arrows and the slider come and go together; the knob moves or resizes
    menu_slider(a, &ay, &ah);
    menu_slider(b, &by, &bh);
    if (menu_scrollable(a) != menu_scrollable(b) || (menu_scrollable(a) && (ay != by || ah != bh)))
        ADD(MENU_ARROW_UP_Y, MENU_ARROW_DOWN_Y + MENU_ARROW_H - MENU_ARROW_UP_Y);
    if (menu_countdown_secs(a) != menu_countdown_secs(b) || a->fetch != b->fetch || a->fetch_pct != b->fetch_pct ||
        a->fetch_failed != b->fetch_failed || a->in_folder != b->in_folder || menu_row_fetchable(a) != menu_row_fetchable(b))
        ADD(MENU_STATUS_Y, MENU_STATUS_H);
    if (a->running_idx != b->running_idx) ADD(MENU_HINT_Y, MENU_HINT_H);
    if (d.last < d.first) return (menu_lines_t){0, -1};
    return d;
}

// ---------------------------------------------------------------------------------------------------
// The quick-switch banner

// s[0..n) centred on the line at y, each font pixel scale x scale, in one plane.
static void banner_text(uint16_t *pl, const topaz_t *font, int y, const char *s, int n, int scale) {
    ctx_t c = {NULL, font};
    int x0 = (MENU_SCREEN_W - n * MENU_CHAR_W * scale) / 2;
    if (x0 < 0) x0 = 0;
    for (int i = 0; i < n; i++)
        for (int r = 0; r < 8; r++) {
            uint8_t g = glyph_row(&c, (uint8_t)s[i], r);
            for (int bx = 0; bx < 8; bx++) {
                if (!(g & (0x80 >> bx))) continue;
                for (int dy = 0; dy < scale; dy++)
                    for (int dx = 0; dx < scale; dx++) {
                        int x = x0 + (i * MENU_CHAR_W + bx) * scale + dx, yy = y + r * scale + dy;
                        if (x >= 0 && x < MENU_SCREEN_W && yy >= 0 && yy < MENU_BANNER_LINES)
                            pl[yy * MENU_LINE_WORDS + x / 16] |= (uint16_t)(0x8000u >> (x & 15));
                    }
            }
        }
}

// v as decimal digits at d; returns their count.
static int put_dec(char *d, unsigned v) {
    char t[10];
    int n = 0, k = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 10);
    while (n) d[k++] = t[--n];
    return k;
}

void menu_render_banner(const menu_banner_t *b, const topaz_t *font, uint16_t *plane) {
    memset(plane, 0, MENU_BANNER_WORDS * sizeof *plane);
    char l[MENU_SCREEN_W / MENU_CHAR_W + 1];
    int n = 0, total = menu_banner_count(b);
    memcpy(l, "ROM ", 4); n = 4;
    n += put_dec(l + n, (unsigned)menu_banner_position(b));
    memcpy(l + n, " of ", 4); n += 4;
    n += put_dec(l + n, (unsigned)total);
    banner_text(plane, font, MENU_BANNER_Y_POS, l, n, 1);
    const char *name = menu_banner_name(b, b->next);
    banner_text(plane, font, MENU_BANNER_Y_NAME, name, str_len(name, MENU_NAME_MAX), 2);
    n = 0;
    if (b->next >= 0) {
        const rom_entry_t *e = &b->e[b->next];
        if (e->kick) {
            n += put_dec(l + n, e->ver);
            l[n++] = '.';
            n += put_dec(l + n, e->rev);
        } else {
            static const char hex[] = "0123456789abcdef";
            for (int k = 7; k >= 0; k--) l[n++] = hex[e->crc32 >> (4 * k) & 15];
        }
        if (b->next == b->current) { memcpy(l + n, " (now)", 6); n += 6; }
    }
    banner_text(plane, font, MENU_BANNER_Y_VER, l, n, 1);
    // The keys: 1-n below ten listed images; from ten on 0-9 (0 picks the tenth)
    static const char k0[] = "<- -> choose \xb7 ", k1[] = " pick \xb7 Return boot \xb7 Esc keep \xb7 Help: boot menu";
    n = 0;
    memcpy(l, k0, sizeof k0 - 1); n = (int)sizeof k0 - 1;
    l[n++] = total >= 10 ? '0' : '1';
    l[n++] = '-';
    n += put_dec(l + n, (unsigned)(total < 1 ? 1 : total > 9 ? 9 : total));
    memcpy(l + n, k1, sizeof k1 - 1); n += (int)sizeof k1 - 1;
    banner_text(plane, font, MENU_BANNER_Y_KEYS, l, n, 1);
}
