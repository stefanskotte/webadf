#include "menu_model.h"
#include <string.h>
#include "menu_geometry.h"

// Amiga raw key codes.
#define K_RETURN 0x44
#define K_ENTER  0x43
#define K_ESC    0x45
#define K_UP     0x4c
#define K_DOWN   0x4d
#define K_RIGHT  0x4e
#define K_LEFT   0x4f
#define K_D      0x22

static const menu_item_t *item_of(const menu_t *m, int idx) {
    return m->c ? menu_config_find(m->c, m->e[idx].crc32, m->e[idx].size) : NULL;
}

static bool hidden(const menu_t *m, int idx) {
    const menu_item_t *it = item_of(m, idx);
    return it && (it->flags & MENU_FLAG_HIDDEN) && idx != m->default_idx && idx != m->running_idx;
}

// A library item gets a row if it is one, not hidden, servable by its size, and no entry is that image.
static bool library_row(const menu_item_t *it, const rom_entry_t *e, int n) {
    if (!(it->flags & MENU_FLAG_LIBRARY) || (it->flags & MENU_FLAG_HIDDEN)) return false;
    rom_entry_t probe = {.size = it->size};
    if (!rom_entry_servable(&probe)) return false;
    for (int i = 0; i < n; i++)
        if (e[i].crc32 == it->crc && e[i].size == it->size) return false;
    return true;
}

static bool is_lib(const menu_t *m, int row) { return (m->row[row] & MENU_ROW_LIB) != 0; }
static const menu_item_t *lib_item(const menu_t *m, int row) { return &m->c->item[m->row[row] & ~MENU_ROW_LIB]; }

void menu_init(menu_t *m, const rom_entry_t *e, int n, const menu_config_t *c, int default_idx, int running_idx,
               int start_idx) {
    memset(m, 0, sizeof *m);
    m->e = e;
    m->c = c;
    if (n > ROM_STORE_MAX) n = ROM_STORE_MAX;
    m->default_idx = (int8_t)(default_idx >= 0 && default_idx < n ? default_idx : -1);
    m->running_idx = (int8_t)(running_idx >= 0 && running_idx < n ? running_idx : -1);
    m->click_row = -1;
    m->fetch = m->fetch_pct = -1;
    for (int i = 0; i < n; i++)
        if (rom_entry_servable(&e[i]) && !hidden(m, i)) m->row[m->nrows++] = (uint8_t)i;
    for (int k = 0; c && k < c->n && k < MENU_ITEMS_MAX; k++)
        if (library_row(&c->item[k], e, n)) m->row[m->nrows++] = (uint8_t)(MENU_ROW_LIB | k);
    int hl = -1, def = -1;
    for (int r = 0; r < m->nrows; r++) {
        if (is_lib(m, r)) continue;
        if (m->row[r] == start_idx) hl = r;
        if (m->row[r] == m->default_idx) def = r;
    }
    m->hl = (uint8_t)(hl >= 0 ? hl : def >= 0 ? def : 0);
    m->top = m->hl >= MENU_ROWS_VISIBLE ? (uint8_t)(m->hl - MENU_ROWS_VISIBLE + 1) : 0;
    unsigned secs = c ? c->countdown : MENU_COUNTDOWN_DEF;
    m->remaining_ms = (uint16_t)(secs * 1000u);
    bool board = false;   // the countdown only boots a board image: with library rows alone there is none
    for (int r = 0; r < m->nrows; r++) board |= !is_lib(m, r);
    m->counting = secs > 0 && board;
}

int menu_chosen(const menu_t *m) { return m->nrows && !is_lib(m, m->hl) ? m->row[m->hl] : -1; }
int menu_row_library(const menu_t *m, int row) { return is_lib(m, row) ? (int)(m->row[row] & ~MENU_ROW_LIB) : -1; }

void menu_fetch_progress(menu_t *m, int pct) {
    if (m->fetch >= 0) m->fetch_pct = (int8_t)(pct < 0 ? 0 : pct > 100 ? 100 : pct);
}
void menu_fetch_failed(menu_t *m) {
    if (m->fetch < 0) return;
    m->fetch = m->fetch_pct = -1;
    m->fetch_failed = true;
}

const char *menu_row_name(const menu_t *m, int row) {
    if (is_lib(m, row)) { const menu_item_t *it = lib_item(m, row); return it->name[0] ? it->name : "Kickstart"; }
    return menu_entry_name(m, m->row[row]);
}
const char *menu_entry_name(const menu_t *m, int idx) {
    const menu_item_t *it = item_of(m, idx);
    if (it && it->name[0]) return it->name;
    const rom_entry_t *e = &m->e[idx];
    const char *k = e->kick ? rom_kickstart_name(e->ver, e->rev) : NULL;   // as the banner shows it
    return k ? k : (e->kick ? "Kickstart" : "ROM image");
}
const char *menu_row_note(const menu_t *m, int row) {
    if (is_lib(m, row)) { const menu_item_t *it = lib_item(m, row); return it->note[0] ? it->note : "from ROM:"; }
    const menu_item_t *it = item_of(m, m->row[row]);
    return it ? it->note : "";
}
bool menu_row_is_default(const menu_t *m, int row) { return !is_lib(m, row) && m->row[row] == m->default_idx; }
bool menu_row_is_running(const menu_t *m, int row) { return !is_lib(m, row) && m->row[row] == m->running_idx; }

bool menu_more_above(const menu_t *m) { return m->top > 0; }
bool menu_more_below(const menu_t *m) { return m->top + MENU_ROWS_VISIBLE < m->nrows; }

int menu_countdown_secs(const menu_t *m) { return m->counting ? (m->remaining_ms + 999) / 1000 : 0; }

// Stops the countdown, and clears "Fetch failed": true if the status line changes.
static bool stop(menu_t *m) {
    bool was = m->counting || m->fetch_failed;
    m->counting = m->fetch_failed = false;
    return was;
}

static void show_hl(menu_t *m) {
    if (m->hl < m->top) m->top = m->hl;
    else if (m->hl >= m->top + MENU_ROWS_VISIBLE) m->top = (uint8_t)(m->hl - MENU_ROWS_VISIBLE + 1);
}

// Highlights row r: REDRAW if that changed anything on screen.
static menu_action_t go(menu_t *m, int r, bool stopped) {
    uint8_t hl = m->hl, top = m->top;
    m->hl = (uint8_t)r;
    show_hl(m);
    return stopped || hl != m->hl || top != m->top ? MA_REDRAW : MA_NONE;
}

// What a key or click that needs a row does: `act` if there is one; else nothing, or a redraw if it stopped the countdown.
static menu_action_t need_row(const menu_t *m, menu_action_t act, bool stopped) {
    return m->nrows ? act : (stopped ? MA_REDRAW : MA_NONE);
}

// Boot (Return, Enter, the button, a double click): the highlighted board image ends the menu; a library row starts
// its fetch; while one runs, nothing.
static menu_action_t boot(menu_t *m, bool stopped) {
    if (!m->nrows || m->fetch >= 0) return stopped ? MA_REDRAW : MA_NONE;
    if (!is_lib(m, m->hl)) return MA_BOOT;
    m->fetch = (int8_t)(m->row[m->hl] & ~MENU_ROW_LIB);
    m->fetch_pct = -1;
    return MA_REDRAW;
}

// Esc, the Cancel button: a fetch running is cancelled (the menu stays), else the menu is.
static menu_action_t cancel(menu_t *m) {
    if (m->fetch < 0) return MA_CANCEL;
    m->fetch = m->fetch_pct = -1;
    return MA_REDRAW;
}

// Set default: the ★ moves to the highlighted row and the menu stays (the caller saves it when the menu ends, however
// it ends), so one can set 3.1 as the default and then boot 3.2 once.
static menu_action_t set_default(menu_t *m, bool stopped) {
    if (!m->nrows || is_lib(m, m->hl)) return stopped ? MA_REDRAW : MA_NONE;
    int8_t idx = (int8_t)m->row[m->hl];
    if (idx == m->default_idx) return stopped ? MA_REDRAW : MA_NONE;
    m->default_idx = idx;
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
    case K_DOWN: case K_RIGHT: return m->nrows ? go(m, (m->hl + 1) % m->nrows, stopped) : need_row(m, MA_NONE, stopped);
    case K_UP: case K_LEFT: return m->nrows ? go(m, (m->hl + m->nrows - 1) % m->nrows, stopped) : need_row(m, MA_NONE, stopped);
    default:
        if (raw >= 0x01 && raw <= 0x0a) n = raw == 0x0a ? 10 : raw;   // 1-9, 0 = 10
        else for (int d = 0; d < 10; d++) if (pad[d] == raw) n = d ? d : 10;
    }
    if (n > 0 && n <= m->nrows) return go(m, n - 1, stopped);
    return stopped ? MA_REDRAW : MA_NONE;
}

menu_action_t menu_click(menu_t *m, uint16_t x, uint16_t y, uint32_t now_ms) {
    bool stopped = stop(m);
    if (MENU_IN(x, y, MENU_BTN_X, MENU_BTN_BOOT_Y, MENU_BTN_W, MENU_BTN_H)) return boot(m, stopped);
    if (MENU_IN(x, y, MENU_BTN_X, MENU_BTN_DEFAULT_Y, MENU_BTN_W, MENU_BTN_H)) return set_default(m, stopped);
    if (MENU_IN(x, y, MENU_BTN_X, MENU_BTN_CANCEL_Y, MENU_BTN_W, MENU_BTN_H)) return cancel(m);
    int scroll = MENU_IN(x, y, MENU_ARROW_X, MENU_ARROW_UP_Y, MENU_ARROW_W, MENU_ARROW_H) && menu_more_above(m) ? -1
               : MENU_IN(x, y, MENU_ARROW_X, MENU_ARROW_DOWN_Y, MENU_ARROW_W, MENU_ARROW_H) && menu_more_below(m) ? 1 : 0;
    if (scroll) {   // a row up or down; the highlight stays on screen
        m->click_row = -1;
        m->top = (uint8_t)(m->top + scroll);
        if (m->hl < m->top) m->hl = m->top;
        else if (m->hl >= m->top + MENU_ROWS_VISIBLE) m->hl = (uint8_t)(m->top + MENU_ROWS_VISIBLE - 1);
        return MA_REDRAW;
    }
    if (MENU_IN(x, y, MENU_ROW_X, MENU_ROW_Y, MENU_ROW_W, MENU_ROWS_VISIBLE * MENU_ROW_H)) {
        int r = m->top + (y - MENU_ROW_Y) / MENU_ROW_H;
        if (r < m->nrows) {
            bool dbl = m->click_row == r && now_ms - m->click_ms <= MENU_DOUBLE_MS;   // uint32 arithmetic: wraps right
            m->click_row = -1;
            if (dbl) {
                if (m->fetch >= 0) return go(m, r, stopped);   // a fetch runs: no second Boot
                m->hl = (uint8_t)r;
                return boot(m, true);
            }
            m->click_row = (int8_t)r;
            m->click_ms = now_ms;
            return go(m, r, stopped);
        }
    }
    m->click_row = -1;   // a click elsewhere breaks a double click
    return stopped ? MA_REDRAW : MA_NONE;
}

menu_action_t menu_tick(menu_t *m, uint32_t now_ms) {
    if (!m->ticking) { m->ticking = true; m->tick_ms = now_ms; return MA_NONE; }
    uint32_t dt = now_ms - m->tick_ms;
    m->tick_ms = now_ms;
    if (!m->counting || dt == 0) return MA_NONE;
    int before = menu_countdown_secs(m);
    if (dt >= m->remaining_ms) {   // run out: boots a board image; on a library row it only stops (never a fetch)
        m->remaining_ms = 0;
        m->counting = false;
        return m->nrows && !is_lib(m, m->hl) ? MA_BOOT : MA_REDRAW;
    }
    m->remaining_ms = (uint16_t)(m->remaining_ms - dt);
    return menu_countdown_secs(m) != before ? MA_REDRAW : MA_NONE;
}
