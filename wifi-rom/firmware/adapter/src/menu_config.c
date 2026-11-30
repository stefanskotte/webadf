/*
 * The boot menu's config (menu_config.h): the blob, and on the adapter its flash record.
 *
 * THE RECORD. Two sectors, ROM_MENU_A and ROM_MENU_B (rom_store.h), so a power loss while one is rewritten leaves the
 * other. Each holds, as little-endian words at its start:
 *   [0] 'WMCR'  [1] sequence  [2] blob length  [3] check = ~([0] ^ [1] ^ [2])
 * and the blob itself from byte 256 (the second page). A record is valid if its header checks and its blob parses
 * (the blob's own CRC-32 covers the text). The valid one with the higher sequence (wrap-safe) is the config.
 * A save erases the sector NOT holding that one, programs the blob pages (menu_config_stage: all at once, or piece by
 * piece as MENU_SET's frames arrive, with no RAM buffer), checks the whole blob there (menu_config_commit), and only
 * then programs the header page (one page program: a torn one never has a good check, as the check is its last word). So a cut at
 * any flash op leaves the old record in force, or the new one whole.
 *
 * Built with -mno-unaligned-access (CMakeLists.txt): parse reads the blob a byte at a time, and the blob may be the
 * link's frame in device memory.
 */
#include "menu_config.h"

#include <string.h>
#include "crc32.h"

static void defaults(menu_config_t *c) {
    memset(c, 0, sizeof *c);
    c->countdown = MENU_COUNTDOWN_DEF;
    c->trigger = MENU_TRIGGER_DEF;
    c->hold = MENU_HOLD_DEF;
    strcpy(c->title, MENU_TITLE_DEF);
}

void menu_config_defaults(menu_config_t *out) { defaults(out); }

// The characters a text may hold: printable ASCII and Latin-1 (0x20-0x7E, 0xA0-0xFF); no controls, no NUL.
static bool char_ok(uint32_t c) { return c >= 0x20 && (c < 0x7f || c >= 0xa0) && c <= 0xff; }

static bool countdown_ok(uint32_t v) { return v == 0 || (v >= MENU_COUNTDOWN_MIN && v <= MENU_COUNTDOWN_MAX); }
static bool trigger_ok(uint32_t v) { return v <= MENU_TRIGGER_ALL; }
static bool hold_ok(uint32_t v) { return v >= MENU_HOLD_MIN && v <= MENU_HOLD_MAX; }
static bool layout_ok(uint32_t v) { return v <= MENU_LAYOUT_MAX; }
static bool show_ok(uint32_t v) { return !(v & ~MENU_SHOW_ALL); }

// A look as menu_config_t holds it (menu_config.h): every field in range, colours 0 or SET | $RGB.
static bool look_ok(const menu_look_t *l) {
    if (!layout_ok(l->layout) || !show_ok(l->hide)) return false;
    for (int i = 0; i < MENU_COLOURS; i++)
        if (l->colour[i] & ~(MENU_COLOUR_SET | MENU_COLOUR_MAX)) return false;
    return true;
}

bool menu_look_is_default(const menu_look_t *l) {
    static const menu_look_t def;   // all zeros: the default look
    if (l->layout != MENU_LAYOUT_LIST || menu_look_shows(l) != MENU_SHOW_ALL) return false;
    for (int i = 0; i < MENU_COLOURS; i++)
        if (menu_look_colour(l, i) != menu_look_colour(&def, i)) return false;
    return true;
}

// The head every blob starts with: 'WMN1' to 'WMN4' (*ver 1-4), and a length field equal to len. The head's bytes
// after the length (MENU_HEAD_BYTES(ver) of them): the countdown, then the trigger (2+), then the hold (3+), then the
// look (4). The smallest blob (no title, no items) is 4 + 2 + MENU_HEAD_BYTES(ver) + 1 + 1 + 4 bytes; the largest
// MENU_BLOB_MAX ('WMN4'), less the head bytes a version before it lacks.
static bool head_ok(const volatile uint8_t *b, uint32_t len, int *ver) {
    if (!b || len < 4 + 2 + 1 + 1 + 1 + 4 || len > MENU_BLOB_MAX) return false;
    uint32_t m = b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24;
    *ver = m == MENU_MAGIC_V1 ? 1 : m == MENU_MAGIC ? 2 : m == MENU_MAGIC_V3 ? 3 : m == MENU_MAGIC_V4 ? 4 : 0;
    if (!*ver) return false;
    uint32_t head = MENU_HEAD_BYTES((uint32_t)*ver);
    if (len < 4 + 2 + head + 1 + 1 + 4 || len > MENU_BLOB_MAX - (MENU_HEAD_BYTES(4) - head)) return false;
    return (uint32_t)(b[4] | b[5] << 8) == len;
}

// A reader over blob[0..len): every read is bounds-checked; `ok` drops to false on the first overrun.
typedef struct { const volatile uint8_t *b; uint32_t len, pos; bool ok; } rd_t;

static uint32_t rd8(rd_t *r) {
    if (r->pos >= r->len) { r->ok = false; return 0; }
    return r->b[r->pos++];
}
static uint32_t rd16(rd_t *r) {
    uint32_t v = rd8(r);
    return v | rd8(r) << 8;
}
static uint32_t rd32(rd_t *r) {
    uint32_t v = rd8(r);
    v |= rd8(r) << 8;
    v |= rd8(r) << 16;
    return v | rd8(r) << 24;
}
// A length-prefixed string of at most max bytes, every one char_ok, into out (max + 1 bytes; NULL: skip).
static void rd_str(rd_t *r, char *out, uint32_t max) {
    uint32_t n = rd8(r);
    if (n > max) { r->ok = false; return; }
    for (uint32_t i = 0; i < n && r->ok; i++) {
        uint32_t c = rd8(r);
        if (!char_ok(c)) r->ok = false;
        if (out) out[i] = (char)c;
    }
    if (out && r->ok) out[n] = 0;
}

bool menu_config_parse(const uint8_t *blob, uint32_t len, menu_config_t *out) {
    int ver;
    if (!head_ok(blob, len, &ver)) return false;
    rd_t r = {blob, len - 4, 4 + 2, true};   // the CRC's 4 bytes are not part of the body
    uint32_t crc = 0;   // over the body, a byte at a time (blob may be in device memory)
    for (uint32_t i = 0; i < len - 4; i++) { uint8_t b = r.b[i]; crc = crc32_update(crc, &b, 1); }
    rd_t c = {blob, len, len - 4, true};
    if (rd32(&c) != crc) return false;
    if (out) memset(out, 0, sizeof *out);
    uint32_t cd = rd8(&r), tr = ver >= 2 ? rd8(&r) : MENU_TRIGGER_RMB;   // WMN1: the right button, as before WMN2
    uint32_t hd = ver >= 3 ? rd8(&r) : MENU_HOLD_DEF;
    if (!countdown_ok(cd) || !trigger_ok(tr) || !hold_ok(hd)) return false;
    menu_look_t look = {0};   // WMN1-WMN3: the default look
    if (ver >= 4) {
        uint32_t ly = rd8(&r), sh = rd8(&r);
        if (!layout_ok(ly) || !show_ok(sh)) return false;
        look.layout = (uint8_t)ly;
        menu_look_set_shows(&look, (uint8_t)sh);
        for (int i = 0; i < MENU_COLOURS; i++) {
            uint32_t col = rd16(&r);
            if (col > MENU_COLOUR_MAX) return false;
            menu_look_set_colour(&look, i, (uint16_t)col);
        }
    }
    rd_str(&r, out ? out->title : NULL, MENU_TITLE_MAX);
    uint32_t n = rd8(&r);
    if (!r.ok || n > MENU_ITEMS_MAX) return false;
    for (uint32_t i = 0; i < n && r.ok; i++) {
        menu_item_t *it = out ? &out->item[i] : NULL;
        uint32_t icrc = rd32(&r), size = rd32(&r), flags = rd8(&r);
        if (it) { it->crc = icrc; it->size = size; it->flags = (uint8_t)flags; }
        rd_str(&r, it ? it->name : NULL, MENU_NAME_MAX);
        rd_str(&r, it ? it->note : NULL, MENU_NOTE_MAX);
    }
    if (!r.ok || r.pos != r.len) return false;   // every byte accounted for
    if (out) {
        out->countdown = (uint8_t)cd; out->trigger = (uint8_t)tr; out->hold = (uint8_t)hd; out->n = (int)n;
        out->look = look;
    }
    return true;
}

// A writer into out[0..cap): `ok` drops to false when it would overrun.
typedef struct { uint8_t *b; uint32_t cap, pos; bool ok; } wr_t;

static void wr8(wr_t *w, uint32_t v) {
    if (w->pos >= w->cap) { w->ok = false; return; }
    w->b[w->pos++] = (uint8_t)v;
}
static void wr16(wr_t *w, uint32_t v) { wr8(w, v); wr8(w, v >> 8); }
static void wr32(wr_t *w, uint32_t v) { wr8(w, v); wr8(w, v >> 8); wr8(w, v >> 16); wr8(w, v >> 24); }
static bool wr_str(wr_t *w, const char *s, size_t field, uint32_t max) {
    size_t n = 0;
    while (n < field && s[n]) n++;   // bounded strlen (strnlen isn't C11)
    if (n > max) return false;
    for (size_t i = 0; i < n; i++) if (!char_ok((uint8_t)s[i])) return false;
    wr8(w, (uint32_t)n);
    for (size_t i = 0; i < n; i++) wr8(w, (uint8_t)s[i]);
    return true;
}

uint32_t menu_config_build(const menu_config_t *c, uint8_t *out, uint32_t cap) {
    if (!c || !countdown_ok(c->countdown) || !trigger_ok(c->trigger) || !hold_ok(c->hold) || c->n < 0 ||
        c->n > MENU_ITEMS_MAX || !look_ok(&c->look)) return 0;
    // The lowest version that holds it: older adapters take 'WMN2' (and 'WMN3' from the hold on), so a config that
    // needs no more is never one they refuse.
    bool v4 = !menu_look_is_default(&c->look), v3 = v4 || c->hold != MENU_HOLD_DEF;
    wr_t w = {out, cap, 0, true};
    wr32(&w, v4 ? MENU_MAGIC_V4 : v3 ? MENU_MAGIC_V3 : MENU_MAGIC);
    wr8(&w, 0); wr8(&w, 0);   // the length, filled in below
    wr8(&w, c->countdown);
    wr8(&w, c->trigger);
    if (v3) wr8(&w, c->hold);
    if (v4) {
        wr8(&w, c->look.layout);
        wr8(&w, menu_look_shows(&c->look));
        for (int i = 0; i < MENU_COLOURS; i++) wr16(&w, menu_look_colour(&c->look, i));
    }
    if (!wr_str(&w, c->title, sizeof c->title, MENU_TITLE_MAX)) return 0;
    wr8(&w, (uint32_t)c->n);
    for (int i = 0; i < c->n; i++) {
        const menu_item_t *it = &c->item[i];
        wr32(&w, it->crc);
        wr32(&w, it->size);
        wr8(&w, it->flags);
        if (!wr_str(&w, it->name, sizeof it->name, MENU_NAME_MAX) || !wr_str(&w, it->note, sizeof it->note, MENU_NOTE_MAX))
            return 0;
    }
    if (!w.ok || w.pos + 4 > cap) return 0;
    uint32_t len = w.pos + 4;
    out[4] = (uint8_t)len;
    out[5] = (uint8_t)(len >> 8);
    wr32(&w, crc32_update(0, out, len - 4));
    return len;
}

const menu_item_t *menu_config_find(const menu_config_t *c, uint32_t crc, uint32_t size) {
    for (int i = 0; i < c->n; i++)
        if (c->item[i].crc == crc && c->item[i].size == size) return &c->item[i];
    return NULL;
}

bool menu_config_blob_hidden(const uint8_t *blob, uint32_t len, uint32_t crc, uint32_t size) {
    int ver;
    if (!head_ok(blob, len, &ver)) return false;
    rd_t r = {blob, len - 4, 4 + 2 + MENU_HEAD_BYTES((uint32_t)ver), true};   // past the magic, the length, the head
    rd_str(&r, NULL, MENU_TITLE_MAX);
    uint32_t n = rd8(&r);
    if (n > MENU_ITEMS_MAX) return false;
    bool found = false, hidden = false;
    for (uint32_t i = 0; i < n && r.ok; i++) {
        uint32_t icrc = rd32(&r), isize = rd32(&r), flags = rd8(&r);
        rd_str(&r, NULL, MENU_NAME_MAX);
        rd_str(&r, NULL, MENU_NOTE_MAX);
        if (r.ok && !found && icrc == crc && isize == size) { found = true; hidden = flags & MENU_FLAG_HIDDEN; }
    }
    return r.ok && r.pos == r.len && hidden;   // the whole body walked: a cut-short blob says nothing
}

bool menu_config_blob_key(const uint8_t *blob, uint32_t len, int key, bool (*on)(void *ctx, uint32_t crc, uint32_t size),
                          void *ctx, uint32_t *crc, uint32_t *size) {
    int ver;
    if (key < 1 || key > MENU_KEY_MAX || !head_ok(blob, len, &ver)) return false;
    rd_t r = {blob, len - 4, 4 + 2 + MENU_HEAD_BYTES((uint32_t)ver), true};
    rd_str(&r, NULL, MENU_TITLE_MAX);
    uint32_t n = rd8(&r);
    if (n > MENU_ITEMS_MAX) return false;
    bool found = false;
    for (uint32_t i = 0; i < n && r.ok; i++) {
        uint32_t icrc = rd32(&r), isize = rd32(&r), flags = rd8(&r);
        rd_str(&r, NULL, MENU_NAME_MAX);
        rd_str(&r, NULL, MENU_NOTE_MAX);
        if (r.ok && !found && menu_item_key((uint8_t)flags) == key && !(flags & MENU_FLAG_LIBRARY) &&
            (!on || on(ctx, icrc, isize))) {
            found = true;
            *crc = icrc;
            *size = isize;
        }
    }
    return r.ok && r.pos == r.len && found;
}

uint8_t menu_config_blob_trigger(const uint8_t *blob, uint32_t len) {
    int ver;
    if (!head_ok(blob, len, &ver) || ver < 2) return MENU_TRIGGER_DEF;
    uint8_t t = ((const volatile uint8_t *)blob)[7];
    return trigger_ok(t) ? t : MENU_TRIGGER_DEF;
}

uint8_t menu_config_blob_hold(const uint8_t *blob, uint32_t len) {
    int ver;
    if (!head_ok(blob, len, &ver) || ver < 3) return MENU_HOLD_DEF;
    uint8_t h = ((const volatile uint8_t *)blob)[8];
    return hold_ok(h) ? h : MENU_HOLD_DEF;
}

void menu_config_blob_look(const uint8_t *blob, uint32_t len, menu_look_t *out) {
    memset(out, 0, sizeof *out);   // the default look
    int ver;
    if (!head_ok(blob, len, &ver) || ver < 4) return;
    rd_t r = {blob, len, 4 + 2 + 3, true};   // past the magic, the length, the countdown, the trigger and the hold
    uint32_t ly = rd8(&r), sh = rd8(&r), col[MENU_COLOURS];
    for (int i = 0; i < MENU_COLOURS; i++) col[i] = rd16(&r);
    if (!r.ok || !layout_ok(ly) || !show_ok(sh)) return;
    for (int i = 0; i < MENU_COLOURS; i++) if (col[i] > MENU_COLOUR_MAX) return;
    out->layout = (uint8_t)ly;
    menu_look_set_shows(out, (uint8_t)sh);
    for (int i = 0; i < MENU_COLOURS; i++) menu_look_set_colour(out, i, (uint16_t)col[i]);
}

#ifndef MENU_CONFIG_NO_FLASH
// ---- the flash record (design at the top)

#include "hardware/flash.h"
#include "hardware/sync.h"
#include "hardware/xip_cache.h"
#include "pico/platform.h"
#include "rom_store.h"

#define REC_MAGIC 0x52434d57u   // 'WMCR'
#define REC_BODY  FLASH_PAGE_SIZE   // the blob starts on the second page
_Static_assert(REC_BODY + MENU_BUF_SIZE <= FLASH_SECTOR_SIZE, "a record must fit in one sector");

typedef struct { int where; uint32_t off, seq, len; } rec_t;   // where: 0 A, 1 B, -1 none

static bool rec_read(uint32_t off, int where, rec_t *r) {
    const volatile uint32_t *w = (const volatile uint32_t *)(ROM_FLASH_RAW + off);
    if (w[0] != REC_MAGIC || w[3] != ~(w[0] ^ w[1] ^ w[2]) || w[2] > MENU_BUF_SIZE) return false;
    if (!menu_config_parse((const uint8_t *)(ROM_FLASH_RAW + off + REC_BODY), w[2], NULL)) return false;
    r->where = where; r->off = off; r->seq = w[1]; r->len = w[2];
    return true;
}

static rec_t rec_now(void) {
    rec_t a, b, none = {-1, 0, 0, 0};
    xip_cache_invalidate_all();   // the sectors may have been rewritten behind the cache (over SWD)
    bool va = rec_read(ROM_MENU_A, 0, &a), vb = rec_read(ROM_MENU_B, 1, &b);
    if (va && vb) return a.seq - b.seq < 0x80000000u ? a : b;   // newer by sequence (wrap-safe)
    if (va) return a;
    if (vb) return b;
    return none;
}

const uint8_t *menu_config_blob(uint32_t *len) {
    rec_t r = rec_now();
    *len = r.where < 0 ? 0 : r.len;
    return r.where < 0 ? NULL : (const uint8_t *)(ROM_FLASH_RAW + r.off + REC_BODY);
}

_Static_assert(MENU_BUF_SIZE < 0x1000, "a ref keeps the length in 12 bits");

uint16_t menu_config_ref(void) {
    rec_t r = rec_now();
    return r.where < 0 ? MENU_REF_NONE : (uint16_t)(0x8000u | (uint32_t)r.where << 14 | r.len);
}

const uint8_t *menu_config_ref_blob(uint16_t ref, uint32_t *len) {
    if (!(ref & 0x8000u)) { *len = 0; return NULL; }
    *len = ref & 0xfffu;
    return (const uint8_t *)(ROM_FLASH_RAW + (ref & 0x4000u ? ROM_MENU_B : ROM_MENU_A) + REC_BODY);
}

bool menu_config_load(menu_config_t *out) {
    uint32_t len;
    const uint8_t *b = menu_config_blob(&len);
    if (b && menu_config_parse(b, len, out)) return true;
    defaults(out);
    return false;
}

static void program_page(uint32_t a, const uint8_t *page) {
    uint32_t irq = save_and_disable_interrupts();
    flash_range_program(a, page, FLASH_PAGE_SIZE);
    restore_interrupts(irq);
    xip_cache_invalidate_all();
}

// The sector a save writes: the one not holding the config in force (A if neither does). A staged blob has no
// header, so it never changes which one that is.
static uint32_t stage_sector(void) { return rec_now().where == 0 ? ROM_MENU_B : ROM_MENU_A; }

bool menu_config_stage(uint32_t pos, const uint8_t *data, uint32_t len) {
    if (pos > MENU_BUF_SIZE || len > MENU_BUF_SIZE - pos) return false;
    uint32_t off = stage_sector();
    if (pos == 0) {
        uint32_t irq = save_and_disable_interrupts();
        flash_range_erase(off, FLASH_SECTOR_SIZE);
        restore_interrupts(irq);
        xip_cache_invalidate_all();
    }
    // Page by page; bytes outside [pos, pos + len) are programmed as 0xff, which leaves them as they are (NOR
    // programming only clears bits), so a page shared by two pieces takes both.
    uint8_t page[FLASH_PAGE_SIZE];
    const volatile uint8_t *src = data;
    uint32_t end = pos + len;
    for (uint32_t pg = pos & ~(FLASH_PAGE_SIZE - 1); pg < end; pg += FLASH_PAGE_SIZE) {
        for (uint32_t i = 0; i < FLASH_PAGE_SIZE; i++) {
            uint32_t at = pg + i;
            page[i] = at >= pos && at < end ? src[at - pos] : 0xff;
        }
        program_page(off + REC_BODY + pg, page);
    }
    const volatile uint8_t *got = (const volatile uint8_t *)(ROM_FLASH_RAW + off + REC_BODY + pos);
    for (uint32_t i = 0; i < len; i++) if (got[i] != src[i]) return false;
    return true;
}

bool menu_config_commit(uint32_t len) {
    rec_t cur = rec_now();
    uint32_t off = cur.where == 0 ? ROM_MENU_B : ROM_MENU_A, seq = cur.where < 0 ? 1 : cur.seq + 1;
    if (len > MENU_BUF_SIZE || !menu_config_parse((const uint8_t *)(ROM_FLASH_RAW + off + REC_BODY), len, NULL)) return false;
    const volatile uint32_t *h = (const volatile uint32_t *)(ROM_FLASH_RAW + off);
    for (int i = 0; i < 4; i++) if (h[i] != 0xffffffffu) return false;   // the header's page must still be erased
    uint32_t hdr[FLASH_PAGE_SIZE / 4];
    memset(hdr, 0xff, sizeof hdr);
    hdr[0] = REC_MAGIC; hdr[1] = seq; hdr[2] = len; hdr[3] = ~(hdr[0] ^ hdr[1] ^ hdr[2]);
    program_page(off, (const uint8_t *)hdr);   // the header last: from here on the new config is in force
    rec_t now = rec_now();
    return now.off == off && now.seq == seq && now.len == len;
}

bool menu_config_save(const uint8_t *blob, uint32_t len) {
    return menu_config_parse(blob, len, NULL) && menu_config_stage(0, blob, len) && menu_config_commit(len);
}
#endif
