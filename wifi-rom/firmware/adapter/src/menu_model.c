#include "menu_model.h"
#include <string.h>
#include "menu_geometry.h"
#include "rom_step.h"

// Amiga raw key codes.
#define K_RETURN 0x44
#define K_ENTER  0x43
#define K_ESC    0x45
#define K_UP     0x4c
#define K_DOWN   0x4d
#define K_RIGHT  0x4e
#define K_LEFT   0x4f
#define K_D      0x22
#define K_K      0x27

// The config's item for entry e: library items (older webadf's) never name an entry.
static const menu_item_t *item_for(const menu_config_t *c, const rom_entry_t *e) {
    if (!c) return NULL;
    for (int i = 0; i < c->n && i < MENU_ITEMS_MAX; i++) {
        const menu_item_t *it = &c->item[i];
        if (!(it->flags & MENU_FLAG_LIBRARY) && it->crc == e->crc32 && it->size == e->size) return it;
    }
    return NULL;
}
static const menu_item_t *item_of(const menu_t *m, int idx) { return item_for(m->c, &m->e[idx]); }

// What an entry is called: the config's name, else the Kickstart name (as the banner has always shown it).
static const char *entry_name(const menu_config_t *c, const rom_entry_t *e) {
    const menu_item_t *it = item_for(c, e);
    if (it && it->name[0]) return it->name;
    const char *k = e->kick ? rom_kickstart_name(e->ver, e->rev) : NULL;
    return k ? k : (e->kick ? "Kickstart" : "ROM image");
}

static bool hidden(const menu_t *m, int idx) {
    const menu_item_t *it = item_of(m, idx);
    return it && (it->flags & MENU_FLAG_HIDDEN) && idx != m->default_idx && idx != m->running_idx;
}

bool menu_icons(const menu_t *m) { return m->layout == MENU_LAYOUT_ICONS && !m->in_folder; }
int menu_visible(const menu_t *m) { return menu_icons(m) ? MENU_ICONS_VISIBLE : MENU_ROWS_VISIBLE; }

void menu_init(menu_t *m, const rom_entry_t *e, int n, const menu_config_t *c, int default_idx, int running_idx,
               int start_idx) {
    memset(m, 0, sizeof *m);
    m->e = e;
    m->c = c;
    m->layout = c && c->look.layout <= MENU_LAYOUT_MAX ? c->look.layout : MENU_LAYOUT_LIST;
    if (n > ROM_STORE_MAX) n = ROM_STORE_MAX;
    if (n < 0) n = 0;
    m->ne = (uint8_t)n;
    m->default_idx = (int8_t)(default_idx >= 0 && default_idx < n ? default_idx : -1);
    m->running_idx = (int8_t)(running_idx >= 0 && running_idx < n ? running_idx : -1);
    m->click_row = -1;
    m->fetch = -1;
    m->fetch_pct = -1;
    for (int i = 0; i < n; i++)
        if (rom_entry_servable(&e[i]) && !hidden(m, i)) m->row[m->nrows++] = (uint8_t)i;
    m->ntop = (uint8_t)m->nrows;
    int hl = -1, def = -1;
    for (int r = 0; r < m->nrows; r++) {
        if (m->row[r] == start_idx) hl = r;
        if (m->row[r] == m->default_idx) def = r;
    }
    m->hl = (uint16_t)(hl >= 0 ? hl : def >= 0 ? def : 0);
    int vis = menu_visible(m);
    m->top = m->hl >= vis ? (uint16_t)(m->hl - vis + 1) : 0;
    unsigned secs = c ? c->countdown : MENU_COUNTDOWN_DEF;
    m->remaining_ms = (uint16_t)(secs * 1000u);
    m->counting = secs > 0 && m->nrows > 0;   // the countdown only boots a board image: with none there is no countdown
}

void menu_folder(menu_t *m, const menu_lib_entry_t *lib, int cap) {
    if (m->lib || m->in_folder) return;
    m->lib = lib;
    m->lib_cap = (uint16_t)(cap < 0 ? 0 : cap > 0xffff ? 0xffff : cap);
    m->lib_more = true;   // how many isn't known until the first page
    m->row[m->ntop++] = MENU_ROW_FOLDER;
    m->nrows = m->ntop;
}

// ---- rows

int menu_lib_tail(const menu_t *m) {
    if (m->lib_failed) return MENU_TAIL_FAILED;
    if (m->lib_more) return m->lib_n >= m->lib_cap ? MENU_TAIL_END : MENU_TAIL_LOADING;
    return MENU_TAIL_NONE;
}

static uint16_t folder_rows(const menu_t *m) { return (uint16_t)(1 + m->lib_n + (menu_lib_tail(m) != MENU_TAIL_NONE)); }

int menu_row_kind(const menu_t *m, int row) {
    if (!m->in_folder) return m->row[row] == MENU_ROW_FOLDER ? MENU_RK_FOLDER : MENU_RK_BOARD;
    if (row == 0) return MENU_RK_BACK;
    return row <= m->lib_n ? MENU_RK_LIB : MENU_RK_TAIL;
}

uint32_t menu_row_id(const menu_t *m, int row) {
    switch (menu_row_kind(m, row)) {
    case MENU_RK_BOARD: return m->row[row];
    case MENU_RK_FOLDER: return 0x100;
    case MENU_RK_BACK: return 0x200;
    case MENU_RK_TAIL: return 0x300u + (uint32_t)menu_lib_tail(m);
    default: return 0x10000u + (uint32_t)(row - 1);
    }
}

int menu_row_lib(const menu_t *m, int row) { return menu_row_kind(m, row) == MENU_RK_LIB ? row - 1 : -1; }

int menu_lib_on_board(const menu_t *m, int k) {
    if (!m->lib || k < 0 || k >= m->lib_n) return -1;
    const menu_lib_entry_t *l = &m->lib[k];
    for (int i = 0; i < m->ne; i++)   // hidden ones too: still on the board
        if (m->e[i].crc32 == l->crc && m->e[i].size == l->size && rom_entry_servable(&m->e[i])) return i;
    return -1;
}

// A row Boot (or a click) can act on: all at the top; in the folder all but "Loading..." and "...".
static bool selectable(const menu_t *m, int row) {
    if (row < 0 || row >= m->nrows) return false;
    if (menu_row_kind(m, row) != MENU_RK_TAIL) return true;
    return menu_lib_tail(m) == MENU_TAIL_FAILED;
}

// The entry a row boots: a board row's, or a folder entry's that is on the board; else -1.
static int row_entry(const menu_t *m, int row) {
    if (row < 0 || row >= m->nrows) return -1;
    switch (menu_row_kind(m, row)) {
    case MENU_RK_BOARD: return m->row[row];
    case MENU_RK_LIB: return menu_lib_on_board(m, row - 1);
    default: return -1;
    }
}

int menu_chosen(const menu_t *m) { return row_entry(m, m->hl); }

// The highlight stays on a selectable row (the tail's kind may change under it) and on screen.
static void settle(menu_t *m) {
    int vis = menu_visible(m);
    if (m->hl >= m->nrows) m->hl = m->nrows ? (uint16_t)(m->nrows - 1) : 0;
    while (m->hl > 0 && !selectable(m, m->hl)) m->hl--;
    if (m->top + vis > m->nrows) m->top = m->nrows > vis ? (uint16_t)(m->nrows - vis) : 0;
    if (m->hl < m->top) m->top = m->hl;
    else if (m->hl >= m->top + vis) m->top = (uint16_t)(m->hl - vis + 1);
}

void menu_lib_total(menu_t *m, int total) {
    m->lib_total = (uint16_t)(total < 0 ? 0 : total > 0xffff ? 0xffff : total);
}

void menu_lib_update(menu_t *m, int n, bool more) {
    if (!m->lib) return;
    if (n < 0) n = 0;
    if (n > m->lib_cap) n = m->lib_cap;
    m->lib_n = (uint16_t)n;
    m->lib_more = more;
    if (m->in_folder) { m->nrows = folder_rows(m); settle(m); }
}

void menu_lib_failed(menu_t *m) {
    if (!m->lib) return;
    m->lib_failed = true;
    if (m->in_folder) { m->nrows = folder_rows(m); settle(m); }
}

void menu_fetch_progress(menu_t *m, int pct) {
    if (m->fetch >= 0) m->fetch_pct = (int8_t)(pct < 0 ? 0 : pct > 100 ? 100 : pct);
}
void menu_fetch_failed(menu_t *m) {
    if (m->fetch < 0) return;
    m->fetch = -1;
    m->fetch_pct = -1;
    m->fetch_keep = false;
    m->fetch_failed = true;
}

const char *menu_row_name(const menu_t *m, int row) {
    switch (menu_row_kind(m, row)) {
    case MENU_RK_BOARD: return menu_entry_name(m, m->row[row]);
    case MENU_RK_FOLDER: return "ROM:";
    case MENU_RK_BACK: return "Back";
    case MENU_RK_TAIL: {
        int t = menu_lib_tail(m);
        return t == MENU_TAIL_FAILED ? "Couldn't load ROM:" : t == MENU_TAIL_END ? "..." : "Loading...";
    }
    default: { const char *n = m->lib[row - 1].name; return n[0] ? n : "Kickstart"; }
    }
}
const char *menu_entry_name(const menu_t *m, int idx) { return entry_name(m->c, &m->e[idx]); }
const char *menu_row_note(const menu_t *m, int row) {
    switch (menu_row_kind(m, row)) {
    case MENU_RK_BOARD: { const menu_item_t *it = item_of(m, m->row[row]); return it ? it->note : ""; }
    case MENU_RK_FOLDER: return "folder";
    case MENU_RK_LIB: return menu_lib_on_board(m, row - 1) >= 0 ? "on board" : "";
    case MENU_RK_TAIL: return menu_lib_tail(m) == MENU_TAIL_FAILED ? "Return: retry" : "";
    default: return "";
    }
}
bool menu_row_is_default(const menu_t *m, int row) { int i = row_entry(m, row); return i >= 0 && i == m->default_idx; }
bool menu_row_is_running(const menu_t *m, int row) { int i = row_entry(m, row); return i >= 0 && i == m->running_idx; }

bool menu_more_above(const menu_t *m) { return m->top > 0; }
bool menu_more_below(const menu_t *m) { return m->top + menu_visible(m) < m->nrows; }

int menu_extent(const menu_t *m) {
    // In the folder while pages are still coming: Back plus the whole library (an entry this adapter can't serve is
    // skipped, so the end may come a little short: then the rows loaded are the extent).
    if (m->in_folder && m->lib_more && 1 + m->lib_total > m->nrows) return 1 + m->lib_total;
    return m->nrows;
}

bool menu_scrollable(const menu_t *m) { return menu_extent(m) > MENU_ROWS_VISIBLE; }

void menu_slider(const menu_t *m, int *knob_y, int *knob_h) {
    int ext = menu_extent(m), h = MENU_SLIDER_H, y = MENU_SLIDER_Y;
    if (ext > MENU_ROWS_VISIBLE) {
        h = MENU_SLIDER_H * MENU_ROWS_VISIBLE / ext;
        if (h < MENU_KNOB_MIN) h = MENU_KNOB_MIN;
        int span = ext - MENU_ROWS_VISIBLE, top = m->top < span ? m->top : span;
        y += (MENU_SLIDER_H - h) * top / span;
    }
    *knob_y = y;
    *knob_h = h;
}

int menu_countdown_secs(const menu_t *m) { return m->counting ? (m->remaining_ms + 999) / 1000 : 0; }

// ---- input

// Stops the countdown, and clears "Fetch failed": true if the status line changes.
static bool stop(menu_t *m) {
    bool was = m->counting || m->fetch_failed;
    m->counting = m->fetch_failed = false;
    return was;
}

static void show_hl(menu_t *m) {
    int vis = menu_visible(m);
    if (m->hl < m->top) m->top = m->hl;
    else if (m->hl >= m->top + vis) m->top = (uint16_t)(m->hl - vis + 1);
}

// Highlights row r: REDRAW if that changed anything on screen.
static menu_action_t go(menu_t *m, int r, bool stopped) {
    uint16_t hl = m->hl, top = m->top;
    m->hl = (uint16_t)r;
    show_hl(m);
    return stopped || hl != m->hl || top != m->top ? MA_REDRAW : MA_NONE;
}

static menu_action_t nothing(bool stopped) { return stopped ? MA_REDRAW : MA_NONE; }

// Up (dir -1) or Down (+1), past rows that can't be selected; it stops at the ends (no wrapping, at either level).
static menu_action_t step(menu_t *m, int dir, bool stopped) {
    int r = m->hl + dir;
    while (r >= 0 && r < m->nrows && !selectable(m, r)) r += dir;
    if (r < 0 || r >= m->nrows) return nothing(stopped);
    return go(m, r, stopped);
}

static menu_action_t enter_folder(menu_t *m) {
    m->in_folder = true;
    m->lib_failed = false;   // entering again retries a failed load
    m->nrows = folder_rows(m);
    m->hl = m->lib_n ? 1 : 0;
    m->top = 0;
    m->click_row = -1;
    return MA_REDRAW;
}

static menu_action_t leave_folder(menu_t *m) {
    m->in_folder = false;
    m->nrows = m->ntop;
    m->hl = (uint16_t)(m->ntop - 1);   // the folder row
    m->top = 0;
    show_hl(m);
    m->click_row = -1;
    return MA_REDRAW;
}

// Boot (Return, Enter, the button, a double click) on the highlighted row: a board image (or a folder entry on the
// board) ends the menu; the folder row enters the folder, Back leaves it; another folder entry starts its fetch;
// "Couldn't load ROM:" retries. While a fetch runs, nothing.
static menu_action_t boot(menu_t *m, bool stopped) {
    if (!m->nrows || m->fetch >= 0 || !selectable(m, m->hl)) return nothing(stopped);
    switch (menu_row_kind(m, m->hl)) {
    case MENU_RK_BOARD: return MA_BOOT;
    case MENU_RK_FOLDER: return enter_folder(m);
    case MENU_RK_BACK: return leave_folder(m);
    case MENU_RK_TAIL:
        m->lib_failed = false;
        m->nrows = folder_rows(m);
        settle(m);
        return MA_REDRAW;
    default:
        if (menu_lib_on_board(m, m->hl - 1) >= 0) return MA_BOOT;
        m->fetch = (int16_t)(m->hl - 1);
        m->fetch_pct = -1;
        m->fetch_keep = false;   // Return, Boot, a double click: once (K keeps)
        return MA_REDRAW;
    }
}

bool menu_row_fetchable(const menu_t *m) {
    return m->in_folder && m->fetch < 0 && m->hl < m->nrows && menu_row_kind(m, m->hl) == MENU_RK_LIB &&
           menu_lib_on_board(m, m->hl - 1) < 0;
}

// K: fetch the highlighted ROM: entry and keep it on the board. Only on an entry that isn't on the board.
static menu_action_t keep(menu_t *m, bool stopped) {
    if (!menu_row_fetchable(m)) return nothing(stopped);
    menu_action_t a = boot(m, stopped);
    m->fetch_keep = true;
    return a;
}

// Esc, the Cancel button: a fetch running is cancelled (the menu stays); else in the folder, back to the top level;
// else the menu is cancelled.
static menu_action_t cancel(menu_t *m) {
    if (m->fetch >= 0) {
        m->fetch = -1;
        m->fetch_pct = -1;
        m->fetch_keep = false;
        return MA_REDRAW;
    }
    if (m->in_folder) return leave_folder(m);
    return MA_CANCEL;
}

// Set default: the ★ moves to the highlighted row's image and the menu stays (the caller saves it when the menu ends,
// however it ends), so one can set 3.1 as the default and then boot 3.2 once.
static menu_action_t set_default(menu_t *m, bool stopped) {
    int idx = menu_chosen(m);
    if (idx < 0 || idx == m->default_idx) return nothing(stopped);
    m->default_idx = (int8_t)idx;
    return MA_REDRAW;
}

menu_action_t menu_key(menu_t *m, uint8_t raw) {
    static const uint8_t pad[10] = {0x0f, 0x1d, 0x1e, 0x1f, 0x2d, 0x2e, 0x2f, 0x3d, 0x3e, 0x3f};   // keypad 0-9
    if (raw & 0x80) return MA_NONE;   // a key-up
    bool stopped = stop(m);
    int n = -1;
    switch (raw) {
    case K_ESC: return cancel(m);
    case K_RETURN: case K_ENTER: return boot(m, stopped);
    case K_D: return set_default(m, stopped);
    case K_K: return keep(m, stopped);
    case K_DOWN: case K_RIGHT: return step(m, 1, stopped);
    case K_UP: case K_LEFT: return step(m, -1, stopped);
    default:
        if (raw >= 0x01 && raw <= 0x0a) n = raw == 0x0a ? 10 : raw;   // 1-9, 0 = 10
        else for (int d = 0; d < 10; d++) if (pad[d] == raw) n = d ? d : 10;
    }
    if (n > 0 && selectable(m, n - 1)) return go(m, n - 1, stopped);
    return nothing(stopped);
}

// Rows (or icons) up or down; the highlight stays on screen (and on a row it can be on).
static menu_action_t scroll_by(menu_t *m, int scroll) {
    int vis = menu_visible(m);
    m->click_row = -1;
    m->top = (uint16_t)(m->top + scroll);
    if (m->hl < m->top) m->hl = m->top;
    else if (m->hl >= m->top + vis) m->hl = (uint16_t)(m->top + vis - 1);
    while (m->hl > 0 && !selectable(m, m->hl)) m->hl--;
    return MA_REDRAW;
}

// A click on row (or icon) r: it is highlighted; a second click on it within MENU_DOUBLE_MS boots it.
static menu_action_t pick(menu_t *m, int r, uint32_t now_ms, bool stopped) {
    if (!selectable(m, r)) { m->click_row = -1; return nothing(stopped); }
    bool dbl = m->click_row == r && now_ms - m->click_ms <= MENU_DOUBLE_MS;   // uint32 arithmetic: wraps right
    m->click_row = -1;
    if (dbl) {
        if (m->fetch >= 0) return go(m, r, stopped);   // a fetch runs: no second Boot
        m->hl = (uint16_t)r;
        return boot(m, true);
    }
    m->click_row = (int16_t)r;
    m->click_ms = now_ms;
    return go(m, r, stopped);
}

// The icon layout's click: the buttons in their row, the arrows beside the icons, an icon.
static menu_action_t icon_click(menu_t *m, uint16_t x, uint16_t y, uint32_t now_ms, bool stopped) {
    if (MENU_IN(x, y, MENU_IBTN_BOOT_X, MENU_IBTN_Y, MENU_BTN_W, MENU_BTN_H)) return boot(m, stopped);
    if (MENU_IN(x, y, MENU_IBTN_DEFAULT_X, MENU_IBTN_Y, MENU_BTN_W, MENU_BTN_H)) return set_default(m, stopped);
    if (MENU_IN(x, y, MENU_IBTN_CANCEL_X, MENU_IBTN_Y, MENU_BTN_W, MENU_BTN_H)) return cancel(m);
    if (MENU_IN(x, y, MENU_IARROW_LEFT_X, MENU_IARROW_Y, MENU_IARROW_W, MENU_IARROW_H) && menu_more_above(m)) return scroll_by(m, -1);
    if (MENU_IN(x, y, MENU_IARROW_RIGHT_X, MENU_IARROW_Y, MENU_IARROW_W, MENU_IARROW_H) && menu_more_below(m)) return scroll_by(m, 1);
    if (MENU_IN(x, y, MENU_CELL_X, MENU_CELL_Y, MENU_ICONS_VISIBLE * MENU_CELL_W, MENU_CELL_H))
        return pick(m, m->top + (x - MENU_CELL_X) / MENU_CELL_W, now_ms, stopped);
    m->click_row = -1;   // a click elsewhere breaks a double click
    return nothing(stopped);
}

menu_action_t menu_click(menu_t *m, uint16_t x, uint16_t y, uint32_t now_ms) {
    bool stopped = stop(m);
    if (menu_icons(m)) return icon_click(m, x, y, now_ms, stopped);
    if (MENU_IN(x, y, MENU_BTN_X, MENU_BTN_BOOT_Y, MENU_BTN_W, MENU_BTN_H)) return boot(m, stopped);
    if (MENU_IN(x, y, MENU_BTN_X, MENU_BTN_DEFAULT_Y, MENU_BTN_W, MENU_BTN_H)) return set_default(m, stopped);
    if (MENU_IN(x, y, MENU_BTN_X, MENU_BTN_CANCEL_Y, MENU_BTN_W, MENU_BTN_H)) return cancel(m);
    int scroll = MENU_IN(x, y, MENU_ARROW_X, MENU_ARROW_UP_Y, MENU_ARROW_W, MENU_ARROW_H) && menu_more_above(m) ? -1
               : MENU_IN(x, y, MENU_ARROW_X, MENU_ARROW_DOWN_Y, MENU_ARROW_W, MENU_ARROW_H) && menu_more_below(m) ? 1 : 0;
    if (!scroll && menu_scrollable(m) && MENU_IN(x, y, MENU_ARROW_X, MENU_SLIDER_Y, MENU_ARROW_W, MENU_SLIDER_H)) {
        int ky, kh;   // the track: above the knob a page up, below it a page down (as far as the rows loaded go)
        menu_slider(m, &ky, &kh);
        if (y < ky && menu_more_above(m)) scroll = m->top < MENU_ROWS_VISIBLE ? -(int)m->top : -MENU_ROWS_VISIBLE;
        else if (y >= ky + kh && menu_more_below(m)) {
            int room = m->nrows - MENU_ROWS_VISIBLE - m->top;
            scroll = room < MENU_ROWS_VISIBLE ? room : MENU_ROWS_VISIBLE;
        }
        if (!scroll) return nothing(stopped);
    }
    if (scroll) return scroll_by(m, scroll);
    if (MENU_IN(x, y, MENU_ROW_X, MENU_ROW_Y, MENU_ROW_W, MENU_ROWS_VISIBLE * MENU_ROW_H))
        return pick(m, m->top + (y - MENU_ROW_Y) / MENU_ROW_H, now_ms, stopped);
    m->click_row = -1;   // a click elsewhere breaks a double click
    return nothing(stopped);
}

menu_action_t menu_tick(menu_t *m, uint32_t now_ms) {
    if (!m->ticking) { m->ticking = true; m->tick_ms = now_ms; return MA_NONE; }
    uint32_t dt = now_ms - m->tick_ms;
    m->tick_ms = now_ms;
    if (!m->counting || dt == 0) return MA_NONE;
    int before = menu_countdown_secs(m);
    if (dt >= m->remaining_ms) {   // run out: boots a board image; on the folder row it only stops
        m->remaining_ms = 0;
        m->counting = false;
        return menu_chosen(m) >= 0 ? MA_BOOT : MA_REDRAW;
    }
    m->remaining_ms = (uint16_t)(m->remaining_ms - dt);
    return menu_countdown_secs(m) != before ? MA_REDRAW : MA_NONE;
}

// ---------------------------------------------------------------------------------------------------
// The quick-switch banner

static bool banner_ok(void *ctx, int i) { const menu_banner_t *b = ctx; return (b->usable >> i) & 1u; }

void menu_banner_init(menu_banner_t *b, const rom_entry_t *e, int n, const menu_config_t *c, uint32_t listed,
                      uint32_t usable, int current, int next) {
    memset(b, 0, sizeof *b);
    if (n > ROM_STORE_MAX) n = ROM_STORE_MAX;
    if (n < 0) n = 0;
    uint32_t all = n >= 32 ? 0xffffffffu : (1u << n) - 1u;
    b->e = e;
    b->c = c;
    b->ne = (uint8_t)n;
    b->listed = listed & all;
    b->usable = usable & all;
    b->current = (int8_t)(current >= 0 && current < n ? current : -1);
    b->next = (int8_t)(next >= 0 && next < n ? next : b->current);
    b->remaining_ms = MENU_BANNER_MS;
}

menu_action_t menu_banner_key(menu_banner_t *b, uint8_t raw) {
    static const uint8_t pad[10] = {0x0f, 0x1d, 0x1e, 0x1f, 0x2d, 0x2e, 0x2f, 0x3d, 0x3e, 0x3f};   // keypad 0-9
    if (raw & 0x80) return MA_NONE;   // a key-up
    b->remaining_ms = MENU_BANNER_MS;   // every key-down restarts the countdown
    if (raw == K_RETURN || raw == K_ENTER) return MA_BOOT;
    if (raw == K_ESC) { b->next = b->current; return MA_BOOT; }
    if (raw == 0x5f) return MA_MENU;   // Help
    int to = -1, k = -1;
    if (b->next >= 0 && (raw == K_RIGHT || raw == K_DOWN)) to = rom_step(b->ne, b->next, 1, banner_ok, b);
    else if (b->next >= 0 && (raw == K_LEFT || raw == K_UP)) to = rom_step(b->ne, b->next, -1, banner_ok, b);
    else if (raw >= 0x01 && raw <= 0x0a) k = raw == 0x0a ? 10 : raw;   // 1-9, 0 = 10
    else for (int d = 0; d < 10; d++) if (pad[d] == raw) k = d ? d : 10;
    if (k > 0)   // the k-th listed image, if it may be chosen
        for (int i = 0, c = 0; i < b->ne; i++)
            if ((b->listed >> i & 1u) && ++c == k) { if (b->usable >> i & 1u) to = i; break; }
    if (to < 0 || to == b->next) return MA_NONE;
    b->next = (int8_t)to;
    return MA_REDRAW;
}

menu_action_t menu_banner_right(menu_banner_t *b) { b->remaining_ms = MENU_BANNER_MS; return MA_MENU; }

menu_action_t menu_banner_tick(menu_banner_t *b, uint32_t now_ms) {
    if (!b->ticking) { b->ticking = true; b->tick_ms = now_ms; return MA_NONE; }
    uint32_t dt = now_ms - b->tick_ms;
    b->tick_ms = now_ms;
    if (dt >= b->remaining_ms) { b->remaining_ms = 0; return MA_BOOT; }
    b->remaining_ms = (uint16_t)(b->remaining_ms - dt);
    return MA_NONE;
}

int menu_banner_count(const menu_banner_t *b) {
    int c = 0;
    for (int i = 0; i < b->ne; i++) c += (int)(b->listed >> i & 1u);
    return c;
}

int menu_banner_position(const menu_banner_t *b) {
    int c = 0;
    for (int i = 0; i <= b->next && i < b->ne; i++) c += (int)(b->listed >> i & 1u);
    return c ? c : 1;
}

const char *menu_banner_name(const menu_banner_t *b, int idx) {
    return idx >= 0 && idx < b->ne ? entry_name(b->c, &b->e[idx]) : "";
}
