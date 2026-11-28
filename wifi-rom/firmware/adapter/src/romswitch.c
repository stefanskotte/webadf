#include "romswitch.h"

#include <stdio.h>
#include <string.h>
#include "banner_layout.h"
#include "banner_rom.h"
#include "hardware/sync.h"
#include "pico/time.h"
#include "rom_bus.h"
#include "rom_listed.h"
#include "rom_step.h"
#include "menu_config.h"
#include "menu_layout.h"
#include "menu_run.h"
#include "peek_rom.h"
#include "topaz.h"

#ifdef WIFIROM_SIM   // the model: emulated time to the cycle, and a hook for chip RAM dumps (wifirom_sim.c)
uint32_t wifirom_sim_fine_us(void);
void wifirom_sim_menu_event(int ev);   // 0: the boot menu starts, 1: it hands back, 2: the start-up check starts,
                                       // 3: it hands over to the image (the model dumps chip RAM)
#define fine_us() wifirom_sim_fine_us()
#else
#define fine_us() time_us_32()
#define wifirom_sim_menu_event(ev) ((void)0)
#endif

#define MENU_IDLE_US 15000000u   // SW_MENU: leave after this long with no byte accepted

enum { PROG_NONE, PROG_MENU = 2 };   // romswitch_t.trap_prog (1 was the spike's)

#define BLOCK_IDX   (BANNER_BLOCK / 2)
#define BLOCK_WORDS (BANNER_BLOCK_SIZE / 2)
#define FINAL_IDX   (BANNER_FINAL / 2)
#define FINAL_WORDS (BANNER_FINAL_SIZE / 2)
#define MAGIC_IDX   (BANNER_MAGIC / 2)
#define KEYS_IDX    (BANNER_KEYS / 2)
#define SAY_IDX     (PEEK_SAY / 2)
#define PK_IDX      (PEEK_PARAMS / 2)
_Static_assert(PEEK_TRIG_RMB == MENU_TRIGGER_RMB && PEEK_TRIG_HELP == MENU_TRIGGER_HELP && PEEK_TRIG_LMB == MENU_TRIGGER_LMB &&
               PEEK_TRIG_DEL == MENU_TRIGGER_DEL && PEEK_TRIG_KEYS == MENU_TRIGGER_KEYS && PEEK_KEY_COUNT == MENU_KEY_MAX,
               "peek.S's trigger bits and keys are menu_config.h's");

#define TEXT_COLS   16   // 8 sprites x 16 pixels, 8-pixel glyphs
#define TEXT_LINES  4   // position, name, version, key hint
#define LINE_ROWS   16   // 8 glyph rows, each shown twice
#define GAP_ROWS    6
#define BITMAP_ROWS (TEXT_LINES * LINE_ROWS + (TEXT_LINES - 1) * GAP_ROWS)
#define TEXT_X      (0x81 + (320 - TEXT_COLS * 8) / 2)   // first sprite's horizontal position
#define TEXT_Y      (0x90 - BITMAP_ROWS / 2)

static inline uint32_t now_ms(void) { return to_ms_since_boot(get_absolute_time()); }
static rom_info_t *info_for(romswitch_t *s, int i);

bool romswitch_banner_up(const romswitch_t *s) { return s->phase != 0; }

int romswitch_servable_count(const romswitch_t *s) {
    int n = 0;
    for (int i = 0; i < s->count; i++) n += rom_entry_servable(&s->entries[i]);
    return n;
}

int romswitch_position(const romswitch_t *s, int i) {
    int n = 0;
    for (int j = 0; j <= i && j < s->count; j++) n += rom_entry_servable(&s->entries[j]);
    return n;
}

// The listing rules are rom_listed.h's: hidden in the boot menu's config (read in place from flash: no RAM for a copy),
// unless it is the default or the running image. The config is the blob s->menu_ref names (validated when it was
// taken: romswitch_menu_changed), so a lookup here touches no record header, flushes no cache and runs no CRC: the
// banner acts on keys with interrupts off, and reads a key for only ~0.4 ms.
typedef struct { const uint8_t *blob; uint32_t len; int def, run; } listing_t;

static listing_t listing(const romswitch_t *s) {
    listing_t l;
    l.blob = menu_config_ref_blob(s->menu_ref, &l.len);
    l.def = rom_store_selected(s->entries, s->count);
    l.run = s->current;
    return l;
}
static bool hidden_cb(void *ctx, const rom_entry_t *e) {
    const listing_t *l = ctx;
    return l->blob && menu_config_blob_hidden(l->blob, l->len, e->crc32, e->size);
}
static bool listed(const romswitch_t *s, listing_t *l, int i) { return rom_listed(s->entries, i, l->def, l->run, hidden_cb, l); }

void romswitch_menu_changed(romswitch_t *s) { s->menu_ref = menu_config_ref(); }

// The current image stays steppable (stepping round to it cancels; it is listed anyway); the rest must be listed.
static bool usable(romswitch_t *s, listing_t *l, int i) {
    if (!rom_entry_servable(&s->entries[i])) return false;
    return i == s->current || (info_for(s, i)->crc_ok && listed(s, l, i));
}

// The next (dir 1) or previous (dir -1) usable image after `from`, wrapping round, possibly to `from`.
typedef struct { romswitch_t *s; listing_t l; } step_ctx_t;
static bool usable_cb(void *c, int i) { step_ctx_t *x = c; return usable(x->s, &x->l, i); }
static int step_servable(romswitch_t *s, int from, int dir) {
    step_ctx_t x = {s, listing(s)};
    return rom_step(s->count, from, dir, usable_cb, &x);
}
static int next_servable(romswitch_t *s, int from) { return step_servable(s, from, 1); }

/*
 * Boot once: at every reset and at power-on the once images go (rom_store_delete: one program each, no erase: this runs
 * while the Amiga is held in reset, before the start-up check is armed), and the list is read again. Kept: the image
 * that is about to boot, `keep` (an index into entries[] as they are now, or -1), and, if no kept image could be
 * served, the one rom_store_selected falls back to (so a store holding only once images still boots something). The
 * running once image stays while the Amiga runs: a RESTART is not a reset. Returns where `keep` is after the rescan.
 */
static int drop_once(romswitch_t *s, int keep) {
    bool kept_servable = false;
    for (int i = 0; i < s->count; i++) kept_servable |= !s->entries[i].once && rom_entry_servable(&s->entries[i]);
    if (keep < 0 && !kept_servable) keep = rom_store_selected(s->entries, s->count);
    rom_entry_t was = {0};
    if (keep >= 0) was = s->entries[keep];
    int dropped = 0;
    for (int i = 0; i < s->count; i++)
        if (s->entries[i].once && i != keep) dropped += rom_store_delete(&s->entries[i]);
    if (!dropped) return keep;
    printf("switch    boot once: %d once image%s deleted\n", dropped, dropped == 1 ? "" : "s");
    s->count = rom_store_order(s->entries, rom_store_scan(s->entries, ROM_STORE_MAX));   // menu order
    if (keep < 0) return -1;
    for (int i = 0; i < s->count; i++)
        if (s->entries[i].offset == was.offset && s->entries[i].crc32 == was.crc32) return i;
    return -1;
}

bool romswitch_init(romswitch_t *s) {
    memset(s, 0, sizeof *s);
    s->pending = -1;
    s->count = rom_store_order(s->entries, rom_store_scan(s->entries, ROM_STORE_MAX));   // menu order
    drop_once(s, -1);   // power-on: the once images go
    s->current = rom_store_selected(s->entries, s->count);
    romswitch_menu_changed(s);
    return s->current >= 0;
}

static bool load_one(romswitch_t *s, int i) {
    rom_image_t img;
    rom_image_load(&img, &s->entries[i]);
    s->current = i;
    s->serving_offset = s->entries[i].offset;
    s->serving_crc = s->entries[i].crc32;
    return img.status == ROM_OK;
}

// Loads entry i; if it fails its CRC (a damaged image), the next one that loads cleanly instead, so the
// adapter serves something whenever any good image is left.
bool romswitch_load(romswitch_t *s, int i) {
    for (int k = 0; k < s->count; k++) {
        int j = (i + k) % s->count;
        if (!rom_entry_servable(&s->entries[j])) continue;
        if (load_one(s, j)) {
            if (j != i) printf("switch    entry %d fails its CRC: serving entry %d instead\n", i, j);
            return true;
        }
    }
    return false;
}

// At a reset: read the store again (it may have changed over SWD), then put the image that should
// boot in place if it isn't already.
static void at_reset(romswitch_t *s) {
    rom_entry_t pend = {0};
    bool had_pending = s->pending >= 0 && s->pending < s->count;
    if (had_pending) pend = s->entries[s->pending];
    s->count = rom_store_order(s->entries, rom_store_scan(s->entries, ROM_STORE_MAX));   // menu order
    s->pending = -1;   // (found again by offset + CRC: the list may have changed)
    for (int i = 0; had_pending && i < s->count; i++)
        if (s->entries[i].offset == pend.offset && s->entries[i].crc32 == pend.crc32) s->pending = i;
    s->pending = drop_once(s, s->pending);   // the once images go, unless one is about to boot
    romswitch_menu_changed(s);   // (the machine is quiet: time for the record's checks)
    s->current = -1;
    for (int i = 0; i < s->count; i++)
        if (s->entries[i].offset == s->serving_offset && s->entries[i].crc32 == s->serving_crc) s->current = i;
    bool role_changed = rom_role_reread();   // swd.sh role/swap, applied here like any other change
    int want = s->pending >= 0 && s->pending < s->count ? s->pending : rom_store_selected(s->entries, s->count);
    s->pending = -1;
    if (role_changed) printf("switch    reset: role is now %s\n", rom_role_name(rom_role()));
    if (want < 0 || (want == s->current && !role_changed)) return;
    bool ok = romswitch_load(s, want);   // falls back to another image if this one is damaged
    printf("switch    reset: now serving entry %d%s\n", s->current, ok ? "" : " (NO GOOD IMAGE)");
    if (ok && s->current == want) rom_store_select(&s->entries[want]);
}

void romswitch_request(romswitch_t *s, int i) {
    if (i >= 0 && i < s->count && rom_entry_servable(&s->entries[i])) s->pending = i;
}

// ---------------------------------------------------------------------------------------------------
// Table writes. Word idx of entry e, mirrored for 256 KB images, as the loader does.

static void put_entry_range(const rom_entry_t *e, uint32_t from, uint32_t n) {
    for (uint32_t i = from; i < from + n; i++) rom_table_put(i, rom_entry_word(e, i));
}


// ---------------------------------------------------------------------------------------------------
// Banner text, in Topaz 8 taken from a Kickstart image in the store (never shipped with the firmware).

static bool scan_topaz(const rom_entry_t *e, topaz_t *t) {
    return e->kick && topaz_scan(rom_entry_data(e), e->size, t);
}

// The cached facts about entry i (CRC, font), computing them now if the background hasn't yet.
static rom_info_t *info_for(romswitch_t *s, int i) {
    const rom_entry_t *e = &s->entries[i];
    rom_info_t *free_slot = NULL;
    for (int k = 0; k < ROM_STORE_MAX; k++) {
        rom_info_t *f = &s->info[k];
        if (f->offset == e->offset && f->crc32 == e->crc32 && f->offset) return f;
        if (!free_slot && !f->offset) free_slot = f;
    }
    rom_info_t *f = free_slot ? free_slot : &s->info[i % ROM_STORE_MAX];
    memset(f, 0, sizeof *f);
    topaz_t t;
    f->crc_ok = rom_entry_crc_ok(e);
    if ((f->has_font = scan_topaz(e, &t))) {
        f->font_data = t.data;
        f->font_loc = t.loc;
        f->font_modulo = t.modulo;
    }
    f->offset = e->offset;
    f->crc32 = e->crc32;
    return f;
}

static bool cached(const romswitch_t *s, int i) {
    for (int k = 0; k < ROM_STORE_MAX; k++)
        if (s->info[k].offset && s->info[k].offset == s->entries[i].offset && s->info[k].crc32 == s->entries[i].crc32)
            return true;
    return false;
}

static bool find_topaz(romswitch_t *s, int i, topaz_t *t) {
    rom_info_t *f = info_for(s, i);
    if (!f->has_font) return false;
    *t = (topaz_t){rom_entry_data(&s->entries[i]), f->font_data, f->font_loc, f->font_modulo, 0x20, 0xff};
    return true;
}

// A fallback for images without Topaz: digits, '.', '/', space; 5x7 in an 8x8 cell.
static uint8_t tiny_row(uint8_t c, int y) {
    static const uint8_t digits[10][7] = {
        {0x70, 0x88, 0x98, 0xa8, 0xc8, 0x88, 0x70}, {0x20, 0x60, 0x20, 0x20, 0x20, 0x20, 0x70},
        {0x70, 0x88, 0x08, 0x30, 0x40, 0x80, 0xf8}, {0xf8, 0x10, 0x20, 0x10, 0x08, 0x88, 0x70},
        {0x10, 0x30, 0x50, 0x90, 0xf8, 0x10, 0x10}, {0xf8, 0x80, 0xf0, 0x08, 0x08, 0x88, 0x70},
        {0x30, 0x40, 0x80, 0xf0, 0x88, 0x88, 0x70}, {0xf8, 0x08, 0x10, 0x20, 0x40, 0x40, 0x40},
        {0x70, 0x88, 0x88, 0x70, 0x88, 0x88, 0x70}, {0x70, 0x88, 0x88, 0x78, 0x08, 0x10, 0x60}};
    if (y >= 7) return 0;
    if (c >= '0' && c <= '9') return digits[c - '0'][y];
    if (c == '.') return y == 6 ? 0x20 : 0;
    static const uint8_t slash[7] = {0x08, 0x08, 0x10, 0x20, 0x40, 0x80, 0x80};
    if (c == '/') return slash[y];
    return 0;
}

// Draws straight into the banner's bitmap in the table (program RAM is too small for a copy).
static void render(const char lines[TEXT_LINES][TEXT_COLS + 1], const topaz_t *t) {
    const uint32_t b = BANNER_BITMAP / 2;
    for (uint32_t i = 0; i < BITMAP_ROWS * 16; i++) rom_table_put(b + i, 0);
    for (int l = 0; l < TEXT_LINES; l++) {
        int len = (int)strlen(lines[l]), x0 = (TEXT_COLS - len) * 4;
        for (int y = 0; y < 8; y++) {
            for (int c = 0; c < len; c++) {
                uint8_t g = t ? topaz_row(t, (uint8_t)lines[l][c], y) : tiny_row((uint8_t)lines[l][c], y);
                for (int x = 0; x < 8; x++) {
                    if (!(g & (0x80 >> x))) continue;
                    int px = x0 + c * 8 + x;
                    for (int dy = 0; dy < 2; dy++) {
                        int row = l * (LINE_ROWS + GAP_ROWS) + y * 2 + dy;
                        uint32_t w = b + row * 16 + (px / 16) * 2;   // SPRxDATA; SPRxDATB stays 0
                        rom_table_put(w, rom_table_get(w) | (uint16_t)(0x8000 >> (px % 16)));
                    }
                }
            }
        }
    }
}

// Writes the banner, announcing entry `next`, over words 0-3 and the banner block.
static void install_banner(romswitch_t *s, int next) {
    const rom_entry_t *e = &s->entries[next];
    char lines[TEXT_LINES][TEXT_COLS + 1];
    topaz_t t;
    bool font = find_topaz(s, next, &t) || (s->current >= 0 && find_topaz(s, s->current, &t));
    const char *name = e->kick ? rom_kickstart_name(e->ver, e->rev) : NULL;
    listing_t l = listing(s);
    int pos = rom_listed_position(s->entries, s->count, next, l.def, l.run, hidden_cb, &l);
    int total = rom_listed_count(s->entries, s->count, l.def, l.run, hidden_cb, &l);
    if (font) {
        snprintf(lines[0], sizeof lines[0], "ROM %d of %d", pos, total);
        snprintf(lines[1], sizeof lines[1], "%s", name ? name : (e->kick ? "Kickstart" : "ROM image"));
        if (e->kick) snprintf(lines[2], sizeof lines[2], "%u.%u%s", e->ver, e->rev, next == s->current ? " (now)" : "");
        else snprintf(lines[2], sizeof lines[2], "%08lx", (unsigned long)e->crc32);
        if (total <= 9) snprintf(lines[3], sizeof lines[3], "<- -> 1-%d Return", total);
        else snprintf(lines[3], sizeof lines[3], "<- ->   Return");
    } else {
        snprintf(lines[0], sizeof lines[0], "%d/%d", pos, total);
        lines[1][0] = 0;
        if (e->kick) snprintf(lines[2], sizeof lines[2], "%u.%u", e->ver, e->rev);
        else lines[2][0] = 0;
        lines[3][0] = 0;
    }

    for (int i = 0; i < 4; i++) rom_table_put(i, banner_head[i]);
    for (uint32_t i = 0; i < BLOCK_WORDS; i++) rom_table_put(BLOCK_IDX + i, banner_block[i]);
    render(lines, font ? &t : NULL);
    uint32_t p = BANNER_PARAMS / 2;
    rom_table_put(p + BP_COLOR_BG / 2, 0x0036);
    rom_table_put(p + BP_COLOR_TEXT / 2, 0x0fff);
    rom_table_put(p + BP_FRAMES / 2, 400 - 1);   // 8 s on PAL, 6.7 s on NTSC: time to read it, or reset again to step on
    rom_table_put(p + BP_YSTART / 2, TEXT_Y);
    rom_table_put(p + BP_ROWS / 2, BITMAP_ROWS - 1);
    for (int i = 0; i < 8; i++) {
        uint32_t h = TEXT_X + 16 * i;
        rom_table_put(p + BP_SPRPOS / 2 + i, (uint16_t)((TEXT_Y & 0xff) << 8 | (h >> 1)));
        rom_table_put(p + BP_SPRCTL / 2 + i, (uint16_t)(((TEXT_Y + BITMAP_ROWS) & 0xff) << 8 | (h & 1)));
    }
    printf("switch    banner: \"%s\" / \"%s\" / \"%s\"%s\n", lines[0], lines[1], lines[2], font ? "" : " (no Topaz)");
    (void)lines[3];
}

// Puts the current image back over what the banner used.
static void remove_banner(const romswitch_t *s) {
    const rom_entry_t *e = &s->entries[s->current];
    put_entry_range(e, 0, 4);
    put_entry_range(e, BLOCK_IDX, BLOCK_WORDS);
}

// ---------------------------------------------------------------------------------------------------
// The banner run, as a state machine: romswitch_read() sees ROM reads (every read in the emulator; on
// the adapter, the DMA's last address sampled in a tight loop: a 68000 read lasts over 500 ns), and
// romswitch_poll() keeps time.
//
//   IDLE -> ARMED       banner in the table, machine still quiet (held in reset, or between two resets)
//   ARMED -> SHOWING    ROM reads again: the banner runs. A reset while it shows steps to the next image.
//   SHOWING -> RELEASING  it read MAGIC from its last loop: the new image goes in around that loop
//   RELEASING -> IDLE   the CPU reset and left the loop: its words are filled in too. Switched.

enum { SW_IDLE = ROMSWITCH_IDLE, SW_ARMED = ROMSWITCH_ARMED, SW_SHOWING = ROMSWITCH_SHOWING,
       SW_RELEASING = ROMSWITCH_RELEASING, SW_TRAP = ROMSWITCH_TRAP, SW_PEEK = ROMSWITCH_PEEK, SW_MENU = ROMSWITCH_MENU };
typedef enum { RUN_SWITCHED, RUN_NOT_BANNER, RUN_TIMEOUT } run_result_t;

static bool banner_word(uint32_t idx) { return idx < 4 || (idx >= BLOCK_IDX && idx < BLOCK_IDX + BLOCK_WORDS); }

static void finish(romswitch_t *s, run_result_t r) {
    s->phase = SW_IDLE;
    s->trap_prog = PROG_NONE;
    int next = s->next;
    bool restarting = s->restarting;
    s->restarting = false;
    if (r == RUN_SWITCHED && next == s->current && restarting) {
        printf("switch    restarted entry %d\n", next);
    } else if (r == RUN_SWITCHED && next == s->current) {
        s->cancels++;
        printf("switch    stepped round to entry %d: no change\n", next);
    } else if (r == RUN_SWITCHED) {
        s->current = next;
        s->serving_offset = s->entries[next].offset;
        s->serving_crc = s->entries[next].crc32;
        s->pending = -1;
        s->switches++;
        // A RESTART (the link, or the web) only changes what runs now: the default is left alone, so the next
        // power-on or reset boots what it did before. The banner's hand-over is the Amiga's own choice: saved.
        if (restarting) {   // (a default set in the boot menu was saved at its hand-over)
            bool def = rom_store_selected(s->entries, s->count) == next;
            printf("switch    now serving entry %d, restarted (%s; ran %lu ms)\n", next,
                   def ? "it is the default" : "just this time, the default stays", (unsigned long)s->shown_ms);
        } else {
            bool saved = rom_store_select(&s->entries[next]);
            printf("switch    now serving entry %d%s (banner ran %lu ms)\n", next, saved ? ", saved as the default" : ", NOT saved",
                   (unsigned long)s->shown_ms);
        }
    } else {
        remove_banner(s);   // not a reset after all (or the banner never finished): back to the image it had
        s->aborts++;
        printf("switch    %s: kept entry %d\n", r == RUN_NOT_BANNER ? "reads outside the banner" : "banner timed out",
               s->current);
    }
    s->last_reads = rom_bus_reads();
    s->quiet_since = now_ms();
}

// A key read in the banner's key window (raw Amiga key code): step, jump to a number, or keep the current; Help or
// the right button: the boot menu, at the banner's hand-over (it goes to its last loop now).
static void on_key(romswitch_t *s, uint8_t code) {
    static const uint8_t pad[10] = {0x0f, 0x1d, 0x1e, 0x1f, 0x2d, 0x2e, 0x2f, 0x3d, 0x3e, 0x3f};   // keypad 0-9
    int to = -1, n = -1;
    if (code == BANNER_KEY_HELP || code == BANNER_KEY_RMB) {
        if (s->trap_prog != PROG_MENU) printf("switch    banner: %s: the boot menu\n", code == BANNER_KEY_HELP ? "Help" : "right button");
        s->trap_prog = PROG_MENU;   // romswitch_read, at MAGIC: romswitch_menu(s, true, s->next)
        return;
    }
    if (code == 0x4e || code == 0x4d) to = step_servable(s, s->next, 1);        // right, down
    else if (code == 0x4f || code == 0x4c) to = step_servable(s, s->next, -1);  // left, up
    else if (code == 0x45) to = s->current;                                     // Esc: keep the current one
    else if (code >= 0x01 && code <= 0x0a) n = code == 0x0a ? 10 : code;        // 1-9, 0 = 10
    else for (int d = 0; d < 10; d++) if (pad[d] == code) n = d ? d : 10;
    if (n > 0) {   // the n-th image the banner lists (servable, not hidden), in menu order (rom_store_order)
        listing_t l = listing(s);
        int i = rom_listed_nth(s->entries, s->count, n, l.def, l.run, hidden_cb, &l);
        if (i >= 0 && usable(s, &l, i)) to = i;
    }
    if (to < 0 || to == s->next) return;
    s->next = to;
    install_banner(s, to);
    s->keys++;
}

// The CPU sits in the last loop (FINAL), polling MAGIC: load image `next` everywhere except that loop and
// the word it polls, then release it: MAGIC no longer reads as the marker. It does RESET + JMP (a0).
static void hand_over(romswitch_t *s) {
    const rom_entry_t *e = &s->entries[s->next];
    for (uint32_t i = 0; i < ROM_TABLE_WORDS; i++)
        if (!banner_in_hold(i)) rom_table_put(i, rom_entry_word(e, i));
    uint16_t m = rom_entry_word(e, MAGIC_IDX);
    rom_table_put(MAGIC_IDX, m == BANNER_MARKER ? (uint16_t)~BANNER_MARKER : m);
    s->phase = SW_RELEASING;
    s->phase_since = now_ms();
}

// ---------------------------------------------------------------------------------------------------
// Trap: see romswitch_trap in romswitch.h.

#define TRAP_LOOP     0x60fe   // bra.s * : the same word everywhere, so any fetch in the field loops there
#define TRAP_VECTORS  512      // words 0-511 (the vector table, seen at $0 while OVL is set) point into the field
#ifdef WIFIROM_SIM
#define TRAP_STEADY   64       // reads (every one, in the emulator) all at x or x+1: a CPU looping at x
#else
#define TRAP_STEADY   400      // samples of the DMA's last address (~20 us: a dozen turns of the loop)
#endif

// The boot menu's catch code parks the CPU after its move.w #$2700,sr, in a loop of its own (the code's word
// TRAP_MENU_WAIT): reaching it proves the move ran in supervisor mode, interrupts masked. Only then does the menu
// go into the block, and the loop become a nop, the way on to the reset and the jmp. Until then the block is the
// field: a CPU caught in user mode (the move a privilege violation) or taken by an interrupt meanwhile finds no
// menu code, wherever its handler lies, and loops in the field again. trap_at is then TRAP_MENU_IN: the menu is
// in, and the CPU on its way there (also set when the banner hands over into the menu: romswitch_menu).
#define TRAP_MENU_WAIT 2
#define TRAP_MENU_IN   0   // (a catch is never at word 0: the vectors are kept)
#define NOP            0x4e71

// Words the field must not cover: the code it leads to.
static bool trap_kept(const romswitch_t *s, uint32_t i) {
    if (i < TRAP_VECTORS) return true;
    if (s->trap_banner) return i >= BLOCK_IDX;
    return banner_in_hold(i);
}

// The CPU loops at word x (bra.s *): write the catch code beside it, then turn the loop into a branch to it.
// The 68000 fetches x and x+1 as it goes round, never the words around them.
static void trap_catch(romswitch_t *s, uint32_t x) {
    uint16_t code[8];
    int n = 0;
    code[n++] = 0x46fc; code[n++] = 0x2700;                 // move.w #$2700,sr  (from user mode: a privilege
                                                            //   violation, whose handler is in ROM: caught again)
    if (s->trap_prog == PROG_MENU) code[n++] = TRAP_LOOP;   // bra.s *: parked, see TRAP_MENU_WAIT
    if (s->trap_banner) {
        code[n++] = 0x4e70;                                 // reset             (the chips, as at power-on)
        code[n++] = 0x4ef9; code[n++] = banner_head[2]; code[n++] = banner_head[3];   // jmp banner entry (the menu's too)
    } else {
        uint32_t final = BANNER_ROM_BASE + BANNER_FINAL;
        code[n++] = 0x41f9; code[n++] = 0x00f8; code[n++] = 0x0002;                       // lea $F80002,a0
        code[n++] = 0x4ef9; code[n++] = (uint16_t)(final >> 16); code[n++] = (uint16_t)final;  // jmp FINAL
    }
    uint32_t at;
    uint16_t branch;
    bool fwd = x + 2 + n <= ROM_TABLE_WORDS, back = x >= (uint32_t)n + TRAP_VECTORS;
    for (int k = 0; k < n && fwd; k++) fwd = !trap_kept(s, x + 2 + k);
    for (int k = 0; k < n && back; k++) back = !trap_kept(s, x - n + k);
    if (fwd) { at = x + 2; branch = 0x6002; }                                  // bra.s x+4 bytes
    else if (back) { at = x - n; branch = (uint16_t)(0x6000 | (uint8_t)(-2 * n - 2)); }
    else return;
    for (int k = 0; k < n; k++) rom_table_put(at + k, code[k]);
    // (The boot menu isn't in the block yet: trap_read puts it in once the CPU is parked in the code's own loop.)
    rom_table_put(x, branch);
    s->trap_lo = at;
    s->trap_hi = at + n;
    s->trap_at = x;
    s->catches++;
}

bool romswitch_trap(romswitch_t *s, int i, bool banner) {
    if (s->phase != SW_IDLE || s->current < 0 || rom_role_is_32(rom_role())) return false;
    romswitch_menu_changed(s);   // (the Amiga runs on meanwhile: time for the record's checks)
    listing_t l = listing(s);
    if (banner) {
        if (romswitch_servable_count(s) < 2) return false;
        i = next_servable(s, s->current);
    } else if (i < 0 || i >= s->count || !usable(s, &l, i)) {
        return false;
    }
    s->trap_banner = banner;
    s->trap_prog = PROG_NONE;
    s->peek = PEEK_NONE;   // (a watch for the start-up check: nothing of it is in the table)
    s->restarting = !banner;
    s->next = i;
    // The field. The vector table points into it too: once the chips are reset (OVL set) the vectors are
    // read from here, and an odd or wild one would end in a double bus fault, which only /HALT undoes.
    for (uint32_t w = 0; w < TRAP_VECTORS; w += 2) { rom_table_put(w, 0x00f8); rom_table_put(w + 1, 0x0400); }
    for (uint32_t w = TRAP_VECTORS; w < ROM_TABLE_WORDS; w++) rom_table_put(w, TRAP_LOOP);
    if (banner) {
        install_banner(s, i);
    } else {
        for (uint32_t w = 0; w < FINAL_WORDS; w++) rom_table_put(FINAL_IDX + w, banner_block[FINAL_IDX - BLOCK_IDX + w]);
        rom_table_put(MAGIC_IDX, BANNER_MARKER);
    }
    s->trap_n = 0;
    s->trap_at = s->trap_lo = s->trap_hi = ~0u;
    s->trap_reads = rom_bus_reads();
    s->traps++;
    s->phase = SW_TRAP;
    s->phase_since = now_ms();
    printf("switch    trap: restarting into %s %d\n", banner ? "the banner, showing entry" : "entry", i);
    return true;
}

bool romswitch_menu(romswitch_t *s, bool from_banner, int start_idx) {
    if (s->current < 0 || rom_role_is_32(rom_role())) return false;
    // from_banner: a program in its FINAL loop asked for it, the banner or the start-up check
    bool in_final = (s->phase == SW_SHOWING && !s->banner_in_reset) || s->phase == SW_PEEK;
    if (from_banner ? !in_final : s->phase != SW_IDLE) return false;
    bool peek = s->phase == SW_PEEK;
    if (start_idx < 0 || start_idx >= s->count || !rom_entry_servable(&s->entries[start_idx])) start_idx = s->current;
    // As the banner's trap (RESET, then JMP to the block's entry), back to the running image unless the menu says
    // otherwise, default untouched. next = the highlight to start with, until the menu decides.
    s->trap_banner = true;
    s->trap_prog = PROG_MENU;
    s->restarting = true;
    s->next = start_idx;
    if (from_banner) {
        // The banner sits in its last loop, polling MAGIC: put the menu program in around that loop (the rest of the
        // table keeps the running image, which the banner had put back around itself), then release it. It does
        // RESET + JMP $F80002, which is now the menu's word 1: jmp entry. menu_run_start puts the menu's own FINAL
        // and MAGIC in once it runs.
        menu_run_install(true);
        rom_table_put(MAGIC_IDX, (uint16_t)~BANNER_MARKER);
        if (peek)
            printf("switch    start-up check: into the boot menu (entry %d highlighted, entry %d on a Cancel; check ran %lu us)\n",
                   start_idx, s->current, (unsigned long)(fine_us() - s->peek_t0));
        else
            printf("switch    banner: into the boot menu (entry %d highlighted, %d running; banner ran %lu ms)\n", start_idx,
                   s->current, (unsigned long)s->shown_ms);
    } else {
        // The field: see romswitch_trap. The whole table, the block too: the menu program goes in at the catch
        // (trap_catch), never under the running OS.
        for (uint32_t w = 0; w < TRAP_VECTORS; w += 2) { rom_table_put(w, 0x00f8); rom_table_put(w + 1, 0x0400); }
        for (uint32_t w = TRAP_VECTORS; w < ROM_TABLE_WORDS; w++) rom_table_put(w, TRAP_LOOP);
        s->traps++;
        printf("switch    trap: restarting into the boot menu (entry %d highlighted, %d running)\n", start_idx, s->current);
    }
    s->peek = PEEK_NONE;
    s->trap_n = 0;
    s->trap_at = s->trap_lo = s->trap_hi = ~0u;
    // From the banner the menu is in place already, and the CPU comes to it from FINAL, uncaught: as if caught and
    // released (TRAP_MENU_IN: trap_read takes the block's fetches as the menu from now on).
    if (from_banner) s->trap_at = TRAP_MENU_IN;
    s->trap_reads = rom_bus_reads();
    s->phase = SW_TRAP;
    s->phase_since = now_ms();
    return true;
}

// Where the menu's entry i (an index into its copy) is in the list now, if it is still there and servable; else -1.
static int menu_entry_now(const romswitch_t *s, const menu_run_t *r, int i) {
    if (i < 0 || i >= r->n) return -1;
    for (int j = 0; j < s->count; j++)
        if (s->entries[j].offset == r->e[i].offset && s->entries[j].crc32 == r->e[i].crc32)
            return rom_entry_servable(&s->entries[j]) ? j : -1;
    return -1;
}

// The menu program is in its FINAL loop (or lost): put the image it chose in place around it. Boot and the countdown
// boot once; anything else goes back to the running image. A default set in the menu (Set default) is saved first,
// whatever the outcome (here, with the 68000 parked: a flash write takes a while).
static void menu_hand_over(romswitch_t *s) {
    menu_run_t *r = menu_run_state();
    wifirom_sim_menu_event(1);
    s->shown_ms = now_ms() - s->phase_since;
    menu_run_log(r);
    // The menu chose from its copy of the entries (refreshed when a fetched image came in); the store may have been
    // rescanned meanwhile (a fetch: once images deleted, one added), so its choices are found again by where they are.
    int d = menu_run_new_default(r);
    if (d >= 0) {
        int j = menu_entry_now(s, r, d);
        bool ok = j >= 0 && rom_store_select(&s->entries[j]);
        printf("switch    menu: entry %d %s\n", j, ok ? "saved as the default" : "NOT saved as the default");
    }
    int k = menu_run_keep(r);
    if (k >= 0) {   // fetched with K: kept on the board (no erase), not deleted at the next reset
        int j = menu_entry_now(s, r, k);
        bool ok = j >= 0 && rom_store_keep(&s->entries[j]);
        if (ok) s->entries[j].once = false;
        printf("switch    menu: entry %d %s\n", j, ok ? "kept on the board" : "NOT kept (stays a once image)");
    }
    int i;
    menu_action_t a = menu_run_outcome(r, &i);
    s->restarting = true;
    s->next = s->current;
    if (a != MA_CANCEL && (i = menu_entry_now(s, r, i)) >= 0) s->next = i;
    s->trap_prog = PROG_NONE;
    hand_over(s);
}

static void trap_read(romswitch_t *s, uint32_t idx) {
    if (!s->trap_banner && idx == MAGIC_IDX) {          // in the last loop, in supervisor mode: hand over
        s->shown_ms = now_ms() - s->phase_since;
        hand_over(s);
        return;
    }
    // At the menu program's entry: it runs from here. Only once the menu is in (TRAP_MENU_IN: since then the parked
    // CPU, released, is the only way into it); then any fetch in its code counts (on the adapter,
    // sampling may miss the single fetch of the entry word; the emulator sees it). Before the catch the block is the
    // field: a fetch there is the OS's own, looping harmlessly, never the menu.
    if (s->trap_prog == PROG_MENU && s->trap_at == TRAP_MENU_IN && idx >= BLOCK_IDX && idx < BANNER_PARAMS / 2) {
        wifirom_sim_menu_event(0);
        s->phase_since = now_ms();
        s->prog_in_reset = false;
        // Always the built-in font (menu_font8.h), never a Topaz read out of a stored image: the menu must look the
        // same whatever is on the board, a faulty or unusual Kickstart included (bench 2026-11-28).
        menu_run_start(menu_run_state(), s->entries, s->count, rom_store_selected(s->entries, s->count), s->current,
                       s->next, NULL);
        menu_run_state()->t_last = fine_us();
        s->phase = SW_MENU;
        printf("switch    menu: running (entry seen at word %05lx)\n", (unsigned long)idx);
        return;
    }
    if (s->trap_banner && s->trap_prog != PROG_MENU && s->trap_at != ~0u && idx >= BLOCK_IDX && idx < BANNER_PARAMS / 2) {
        // In the banner's code, once the CPU is caught (before, a fetch there is the OS's own; after, the catch's jmp
        // is the way in): it runs from here. Any of its words, not only the entry: on the adapter, sampling may miss
        // the entry's single fetch, and the banner would then run unseen until the trap's timeout pulled it away.
        // Put the current image back around the banner (it reads only its own words), so the banner ends
        // as any other: switched, or back to the current image.
        const rom_entry_t *e = &s->entries[s->current];
        for (uint32_t w = 4; w < BLOCK_IDX; w++) rom_table_put(w, rom_entry_word(e, w));
        s->phase = SW_SHOWING;
        s->phase_since = now_ms();
        s->banner_in_reset = false;
        s->reset_end = 0x80000000u;
        s->probing = false;
        return;
    }
    if (s->trap_prog == PROG_MENU && s->trap_at != ~0u && s->trap_at != TRAP_MENU_IN && idx >= s->trap_lo &&
        idx < s->trap_hi) {
        // In the menu's catch code: parked in its loop (the word and its prefetch) long enough, put the menu in.
        uint32_t w = s->trap_lo + TRAP_MENU_WAIT;
        if (idx != w && idx != w + 1) { s->trap_n = 0; return; }
        if (++s->trap_n < TRAP_STEADY) return;
        menu_run_install(false);
        rom_table_put(w, NOP);
        s->trap_at = TRAP_MENU_IN;
        s->trap_n = 0;
        return;
    }
    if (trap_kept(s, idx) || (idx >= s->trap_lo && idx < s->trap_hi)) { s->trap_n = 0; return; }
    if (s->trap_n && (idx == s->trap_x || idx == s->trap_x + 1)) {
        s->trap_n++;
    } else if (s->trap_n && idx + 1 == s->trap_x) {
        s->trap_x = idx;
        s->trap_n++;
    } else {
        s->trap_x = idx;
        s->trap_n = 1;
    }
    if (s->trap_n >= TRAP_STEADY && s->trap_x != s->trap_at) {
        trap_catch(s, s->trap_x);
        s->trap_n = 0;
    }
}

// ---------------------------------------------------------------------------------------------------
// The start-up check (banner_layout.h, banner/peek.S): at a power-on or reset, a trigger held (the right or left
// button, Help, Del: menu_config.h) opens the boot menu; a ROM's start-up key (F1-F10) boots that ROM once.
//
//   (quiet)  WATCH     the table is the image, untouched; the next read decides
//   vector fetch -> PARKED   bra.s * at the reset PC (the CPU fetches it some 1.5 us after word 0)
//   it loops there -> RUNNING   the check in the block, a jmp to it beside the loop, the loop a branch to the jmp
//   PEEK_SAY RMB/HELP/LMB/DEL -> MENU   acked; at MAGIC the menu goes in (romswitch_menu), the default highlighted
//   PEEK_SAY ROMKEY + n -> ROMKEY   acked; at MAGIC that ROM goes in around FINAL (hand_over, restarting: boot once,
//                       the default stays). Acked too when it has no ROM on the board (removed meanwhile): ignored,
//                       the image boots
//   MAGIC (no menu) -> RELEASING   the image back around FINAL; the CPU leaves it: done, it boots
// Any other first read, or the CPU not at its reset PC next: nothing done (the loop's word put back). A reset while it
// runs: dropped, the image whole again. No answer in PEEK_TIMEOUT_MS: handed over regardless, and no more checks.
//
// WATCH holds romswitch_poll in its follow loop (interrupts off) for as long as the bus stays quiet after 300 ms of
// quiet: a reset held, the Amiga switched off with the adapter powered, or a program running from RAM with the OS
// off, for minutes or hours. The link and the LED are served from the loop every ms (romswitch_busy_ms), so the link
// answers everything as ever (phase 0); only romserve's own main loop (its 2 s status report) waits meanwhile. The
// boot menu and the banner have held it the same way.

#define PEEK_TIMEOUT_MS (PEEK_KEY_WAIT_MS + PEEK_HELP_GRACE_LINES * 64 / 1000 + 1000)   // the check's longest run (the key wait, the grace, the ack), with room
#define PEEK_TURNS      3   // turns of the loop to see (pc again after pc+1) before the CPU counts as parked
#define PC_WORDS        5   // at the reset PC: the loop / bra.s, its prefetched word, the jmp (3 words)

// The entry start-up key `key` (1-10) boots: the first config item with that key whose image is on the board and
// servable; else -1. Reads the blob in place (XIP): not for the follow loop's quick paths.
static int key_find(const romswitch_t *s, uint32_t crc, uint32_t size) {
    int j = rom_entry_find(s->entries, s->count, crc, size, NULL, 0);
    return j >= 0 && rom_entry_servable(&s->entries[j]) ? j : -1;
}
static bool key_on(void *ctx, uint32_t crc, uint32_t size) { return key_find(ctx, crc, size) >= 0; }
static int key_entry(const romswitch_t *s, int key) {
    uint32_t len, crc, size;
    const uint8_t *blob = menu_config_ref_blob(s->menu_ref, &len);
    if (!blob || !menu_config_blob_key(blob, len, key, key_on, (void *)s, &crc, &size)) return -1;
    return key_find(s, crc, size);
}

// While the machine is quiet (after at_reset, or at power-on): watch for the reset's vector fetch, if the config asks
// for the check (a trigger, or a ROM key whose ROM is on the board) and it can run here (a 16-bit role; a reset PC in
// the ROM, clear of words 0-3 and of the block).
static void peek_watch(romswitch_t *s) {
    s->peek = PEEK_NONE;
    if (s->peek_off || s->current < 0 || rom_role_is_32(rom_role())) return;
    uint32_t len;
    const uint8_t *blob = menu_config_ref_blob(s->menu_ref, &len);   // (at_reset, just before, took it)
    uint32_t trig = menu_config_blob_trigger(blob, len), keys = 0;
    for (int k = 1; blob && k <= MENU_KEY_MAX; k++) {   // (PK_KEYS: bit n, F(n+1))
        int j = key_entry(s, k);
        if (j >= 0 && j != s->current) keys |= 1u << (k - 1);   // (the running image's key would change nothing)
    }
    if (trig == MENU_TRIGGER_OFF && !keys) return;
    uint32_t pc = ((uint32_t)rom_table_get(2) << 16 | rom_table_get(3)) & 0xffffffu;   // what the CPU will fetch
    uint32_t at = (pc - BANNER_ROM_BASE) / 2;
    if ((pc & 1) || pc < BANNER_ROM_BASE || at < 4 || at + PC_WORDS > BLOCK_IDX) return;
    s->peek_pc = at;
    s->peek_trigger = trig | keys << 16;
    s->peek_said = 0;
    s->peek_idx = rom_bus_last_word_index();
    s->peek = PEEK_WATCH;
}

void romswitch_power_on(romswitch_t *s) { peek_watch(s); }

// The image's words back over what the check changed: those at the reset PC, and (block) the block, but FINAL and
// MAGIC if keep_hold (the CPU sits in that loop).
static void peek_restore(romswitch_t *s, bool block, bool keep_hold) {
    const rom_entry_t *e = &s->entries[s->current];
    put_entry_range(e, s->peek_pc, PC_WORDS);
    if (block)
        for (uint32_t w = BLOCK_IDX; w < BLOCK_IDX + BLOCK_WORDS; w++)
            if (!keep_hold || !banner_in_hold(w)) rom_table_put(w, rom_entry_word(e, w));
}

// The first read after the quiet. The reset's vector fetch (words 0-3): park the CPU at its reset PC, first thing.
// Anything else: a program carrying on after a quiet (the OS off, running from RAM), and nothing was touched.
static void peek_first(romswitch_t *s, uint32_t idx) {
    s->peek = PEEK_NONE;
    if (idx >= 4 || s->current < 0) return;
    rom_table_put(s->peek_pc, TRAP_LOOP);
    wifirom_sim_menu_event(2);
    s->peek = PEEK_PARKED;
    s->peek_idx = idx;
    s->peek_said = idx << 8;   // (while PARKED: the loop's turns seen, bits 0-7; the first read seen, bits 8+)
    s->peek_t0 = fine_us();
    s->peek_reads = rom_bus_reads();
    s->phase = SW_PEEK;
    s->phase_since = now_ms();
    s->next = s->current;
    s->trap_prog = PROG_NONE;
}

// The CPU loops at its reset PC: the check into the block, a jmp to it beside the loop, then the loop made a branch to
// that jmp (going round, the 68000 fetches only the loop's word and the one after it).
static void peek_start(romswitch_t *s) {
    for (uint32_t i = 0; i < BLOCK_WORDS; i++) rom_table_put(BLOCK_IDX + i, peek_block[i]);
    rom_table_put(PK_IDX + PK_TRIGGER / 2, (uint16_t)(s->peek_trigger & 0xff));
    rom_table_put(PK_IDX + PK_KEYS / 2, (uint16_t)(s->peek_trigger >> 16));
    rom_table_put(PK_IDX + PK_LINES / 2, (PEEK_KEY_WAIT_MS * 1000u + 63) / 64);
    rom_table_put(PK_IDX + PK_ACK / 2, 0);
    rom_table_put(s->peek_pc + 2, 0x4ef9);   // jmp entry
    rom_table_put(s->peek_pc + 3, peek_head[2]);
    rom_table_put(s->peek_pc + 4, peek_head[3]);
    rom_table_put(s->peek_pc, 0x6002);       // bra.s *+4: to the jmp
    s->peek = PEEK_RUNNING;
    s->peek_said = 0;
}

// The check sits in its FINAL loop: the image back around it, MAGIC released. It does RESET + JMP $F80002: the image
// boots as from the reset.
static void peek_release(romswitch_t *s) {
    peek_restore(s, true, true);
    uint16_t m = rom_entry_word(&s->entries[s->current], MAGIC_IDX);
    rom_table_put(MAGIC_IDX, m == BANNER_MARKER ? (uint16_t)~BANNER_MARKER : m);
    s->next = s->current;
    s->peek = PEEK_RELEASING;
    s->phase = SW_RELEASING;
    s->phase_since = now_ms();
}

// The CPU has left FINAL into the image (FINAL and MAGIC are its own again).
static void peek_finish(romswitch_t *s) {
    wifirom_sim_menu_event(3);
    s->phase = SW_IDLE;
    s->peek = PEEK_NONE;
    printf("switch    start-up check: nothing held, entry %d boots (%lu us, %lu ROM reads after the reset's vector fetch)\n",
           s->current, (unsigned long)(fine_us() - s->peek_t0), (unsigned long)(rom_bus_reads() - s->peek_reads));
}

static void peek_read(romswitch_t *s, uint32_t idx) {
    if (s->peek == PEEK_PARKED) {
        // Reads at pc and pc+1 alone prove nothing: a CPU that fetched the image's own word before the loop went in
        // reads them too (the instruction, the prefetch), then runs on. Only a loop comes back: pc again after pc+1,
        // PEEK_TURNS times (a few us), with nothing else read meanwhile. A CPU running the original code reads pc+2
        // within about 1.2 us. Until then nothing but the loop's word has been touched.
        if (idx < 4) { s->peek_idx = idx; return; }   // still the vectors (or a stale sample of them)
        if (idx == s->peek_pc || idx == s->peek_pc + 1) {
            if (idx == s->peek_pc && s->peek_idx == s->peek_pc + 1 && (++s->peek_said & 0xff) >= PEEK_TURNS) peek_start(s);
            else s->peek_idx = idx;
            return;
        }
        // Anywhere else: no reset after all (a program read the ROM's first words), or the loop went in too late and the
        // CPU runs the image's own code. Its word goes back; nothing else was touched.
        peek_restore(s, false, false);
        s->peek = PEEK_NONE;
        s->phase = SW_IDLE;
        printf("switch    start-up check: the CPU went on to word %05lx, not its reset PC %05lx: left alone (first read "
               "word %lu, then %lu us, %lu reads; loop word now %04x)\n", (unsigned long)idx, (unsigned long)s->peek_pc,
               (unsigned long)(s->peek_said >> 8), (unsigned long)(fine_us() - s->peek_t0),
               (unsigned long)(rom_bus_reads() - s->peek_reads), rom_table_get(s->peek_pc));
        return;
    }
    if (idx == MAGIC_IDX) {   // in FINAL: the menu, a ROM key's image, or the image
        if (s->peek == PEEK_MENU) {
            put_entry_range(&s->entries[s->current], s->peek_pc, PC_WORDS);   // (the menu's hand-over reloads all anyway)
            int def = rom_store_selected(s->entries, s->count);
            if (romswitch_menu(s, true, def >= 0 ? def : s->current)) return;
        }
        if (s->peek == PEEK_ROMKEY && s->next >= 0 && s->next < s->count) {
            // As the boot menu's Boot: that image in around FINAL (the reset PC's words too), released; once (restarting:
            // finish leaves the default alone, and the next reset boots it again).
            printf("switch    start-up check: into entry %d, once (check ran %lu us)\n", s->next,
                   (unsigned long)(fine_us() - s->peek_t0));
            s->peek = PEEK_NONE;
            s->restarting = true;
            s->trap_prog = PROG_NONE;
            s->shown_ms = now_ms() - s->phase_since;
            hand_over(s);
            return;
        }
        peek_release(s);
        return;
    }
    uint32_t say = idx - SAY_IDX;
    if (say == PEEK_SAY_RMB || say == PEEK_SAY_HELP || say == PEEK_SAY_LMB || say == PEEK_SAY_DEL) {
        static const char *const what[] = {[PEEK_SAY_RMB] = "the right mouse button", [PEEK_SAY_HELP] = "Help",
                                           [PEEK_SAY_LMB] = "the left mouse button", [PEEK_SAY_DEL] = "Del"};
        if (s->peek != PEEK_MENU) printf("switch    start-up check: %s held: the boot menu\n", what[say]);
        s->peek = PEEK_MENU;
        rom_table_put(PK_IDX + PK_ACK / 2, 1);
    } else if (say > PEEK_SAY_ROMKEY && say <= PEEK_SAY_ROMKEY + MENU_KEY_MAX) {
        // A ROM key: the check reads this until acked, so the blob's walk here costs it a few turns, nothing more.
        if (s->peek == PEEK_RUNNING && !(s->peek_said & 1u << say)) {
            s->peek_said |= 1u << say;
            int key = (int)(say - PEEK_SAY_ROMKEY), j = key_entry(s, key);
            if (j >= 0 && j == s->current) {
                printf("switch    start-up check: F%d held: entry %d, which boots anyway\n", key, j);
            } else if (j >= 0) {
                s->next = j;
                s->peek = PEEK_ROMKEY;
                printf("switch    start-up check: F%d held: entry %d boots once (the default stays)\n", key, j);
            } else {
                printf("switch    start-up check: F%d held, but its ROM isn't on the board: ignored\n", key);
            }
        }
        rom_table_put(PK_IDX + PK_ACK / 2, 1);
    } else if ((say == PEEK_SAY_KEYS_END || say == PEEK_SAY_KEYS_TIMEOUT) && !(s->peek_said & 1u << say)) {
        s->peek_said |= 1u << say;
        printf("switch    start-up check: keyboard: %s %lu ms\n",
               say == PEEK_SAY_KEYS_END ? "end of its power-up stream (no Help) after" : "no end of its power-up stream in",
               (unsigned long)((fine_us() - s->peek_t0) / 1000));
    }
}

void romswitch_read(romswitch_t *s, uint32_t idx) {
    if (s->peek == PEEK_WATCH) { peek_first(s, idx); return; }
    if (s->phase == SW_PEEK) { peek_read(s, idx); return; }
    if (s->phase == SW_TRAP) { trap_read(s, idx); return; }
    if (s->phase == SW_MENU) {
        if (idx == MAGIC_IDX) menu_hand_over(s);   // in its last loop
        else if (idx - MENU_CHAN / 2 < MENU_CHAN_WORDS) menu_run_read(menu_run_state(), idx, fine_us());
        return;
    }
    if (s->phase == SW_SHOWING && !s->banner_in_reset && idx >= KEYS_IDX && idx < KEYS_IDX + 128) {
        // The banner reads the key's word twice, with instruction fetches between: act once per press.
        uint32_t t = now_ms();
        if (idx - KEYS_IDX != s->last_key || t - s->key_at > 50) on_key(s, (uint8_t)(idx - KEYS_IDX));
        s->last_key = idx - KEYS_IDX;
        s->key_at = t;
        return;
    }
    if (s->phase == SW_SHOWING && !s->banner_in_reset) {
        if (idx == MAGIC_IDX) {
            s->shown_ms = now_ms() - s->phase_since;
            // Help or the right button asked for the boot menu: it goes in instead of the image.
            if (s->trap_prog == PROG_MENU && romswitch_menu(s, true, s->next)) return;
            s->trap_prog = PROG_NONE;
            hand_over(s);
        } else if (!banner_word(idx)) {
            finish(s, RUN_NOT_BANNER);
        }
    } else if (s->phase == SW_RELEASING && !banner_in_hold(idx)) {
        // The CPU did RESET and jumped through the new ROM's $F80002: fill in the loop's words too.
        const rom_entry_t *e = &s->entries[s->next];
        put_entry_range(e, FINAL_IDX, FINAL_WORDS);
        rom_table_put(MAGIC_IDX, rom_entry_word(e, MAGIC_IDX));
        if (s->peek == PEEK_RELEASING) peek_finish(s);
        else finish(s, RUN_SWITCHED);
    }
}

// ---------------------------------------------------------------------------------------------------

// Reads again after a quiet: if it was as long as a reset, one just ended (watch how the boot goes; the first of a
// double reset).
static void reads_again(romswitch_t *s, uint32_t reads, uint32_t t, uint32_t quiet) {
    if (quiet >= ROMSWITCH_RESET_MS) {
        s->reset_end = t;
        s->probing = true;
        s->probe_at = t;
        s->probe_reads = s->last_reads;
    }
    s->last_reads = reads;
    s->quiet_since = t;
    s->reset_seen = false;
    s->gave_up = false;
}

static void poll_core(romswitch_t *s) {
    uint32_t reads = rom_bus_reads(), t = now_ms();
    if (!s->started) {
        // Power-on is checked like a reset (a 32-bit pair fitted the other way round already fails its first
        // boot), but doesn't count as the first of a double reset.
        s->started = true;
        s->last_reads = reads;
        s->quiet_since = t;
        s->reset_end = 0x80000000u;
        s->probing = true;
        s->probe_at = t;
        s->probe_reads = reads;
    }
    bool moved = reads != s->last_reads;
    uint32_t quiet = t - s->quiet_since;

    // Auto-repair for a 32-bit pair fitted the other way round: each adapter serves the wrong half, so the
    // 68020 gets scrambled reset vectors and dies after a handful of reads. Both adapters see that and both
    // swap halves, which puts the pair right for the next reset.
    if (s->probing && t - s->probe_at >= ROMSWITCH_PROBE_MS) {
        s->probing = false;
        uint32_t n = reads - s->probe_reads;
        // ...and the last read was a reset vector: a boot that died there stops on them, while a machine
        // that only reads ROM now and then (caches, Kickstart copied to fast RAM) stops anywhere.
        if (rom_role_is_32(rom_role()) && n < ROMSWITCH_DEAD_READS && rom_bus_last_word_index() < 4 &&
            s->current >= 0 && s->phase == SW_IDLE) {
            rom_role_t r = rom_role() == ROM_ROLE_32_HI ? ROM_ROLE_32_LO : ROM_ROLE_32_HI;
            rom_role_set(r);
            romswitch_load(s, s->current);   // the CPU is stuck, so nothing is reading: safe to reload
            s->role_flips++;
            printf("switch    only %lu ROM reads after the reset: halves swapped, now %s (reset the Amiga)\n",
                   (unsigned long)n, rom_role_name(r));
        }
    }

    if (s->phase == SW_PEEK) {
        if (moved) {
            reads_again(s, reads, t, quiet);   // (the check began at the reset's first read, before this saw it)
        } else if (quiet >= ROMSWITCH_ARM_MS) {
            // A reset while it runs (the second of a pair; a long Ctrl+Amiga+Amiga while it waits for the keyboard):
            // dropped, the image whole again, and the reset handled as any other, below (the banner, or a check).
            bool parked = s->peek == PEEK_PARKED;
            peek_restore(s, !parked, false);
            s->peek = PEEK_NONE;
            s->phase = SW_IDLE;
            // PARKED: words 0-3 were read, then nothing: a reset in the vector fetch, or a program (the OS off) that
            // read the ROM's first words and went quiet again. Either way only the loop's word was touched.
            printf(parked ? "switch    start-up check: the bus went quiet before the CPU reached its reset PC: left alone\n"
                          : "switch    start-up check: a reset while it ran: dropped\n");
        }
        if (s->phase == SW_PEEK && t - s->phase_since > PEEK_TIMEOUT_MS) {
            // Never got to FINAL (or its MAGIC read was never seen): hand over regardless. A check that can't finish
            // isn't tried again until the adapter restarts, so the next reset boots the image plainly.
            s->peek_off = true;
            s->aborts++;
            printf("switch    start-up check: no answer in %u ms: entry %d boots; no more checks until the adapter restarts\n",
                   PEEK_TIMEOUT_MS, s->current);
            if (s->peek == PEEK_PARKED) {
                peek_restore(s, false, false);
                s->peek = PEEK_NONE;
                s->phase = SW_IDLE;
            } else {
                peek_release(s);
            }
        }
        if (s->phase != SW_IDLE) return;
    }
    if (s->phase == SW_TRAP) {
        if (t - s->phase_since > 3000) {
            // Never got there. If it didn't read the ROM at all (a program running from RAM with the OS
            // off), nothing was disturbed: the image goes back and the Amiga carries on.
            bool untouched = reads == s->trap_reads;
            romswitch_load(s, s->current);
            s->phase = SW_IDLE;
            s->restarting = false;
            s->trap_prog = PROG_NONE;
            s->aborts++;
            printf("switch    trap: %s (%lu catches)\n", untouched ? "the Amiga isn't reading the ROM: nothing changed"
                                                            : "lost the CPU: reset the Amiga", (unsigned long)s->catches);
            s->last_reads = reads;
            s->quiet_since = t;
        }
        return;
    }
    if (s->phase == SW_MENU) {
        menu_run_t *r = menu_run_state();
        if (moved) {
            s->last_reads = reads;
            s->quiet_since = t;
            if (s->prog_in_reset) { s->prog_in_reset = false; r->t_last = fine_us(); }
        } else if (!s->prog_in_reset && quiet >= ROMSWITCH_ARM_MS) {
            // A reset while it runs (however long, however many: a long Ctrl+Amiga+Amiga too) is a Cancel. The program
            // starts again from its own vectors (words 0-3) and finds what to do in MP_STATUS: restore only (the
            // backup was confirmed, so RAM may hold the menu), or leave (RAM never written). Then its FINAL loop: back
            // to the running image (or the one already chosen, if the restore was under way). menu_layout.h.
            s->prog_in_reset = true;
            menu_run_reset(r);
            printf("switch    menu: reset while it ran: %s\n", r->status == MR_DONE
                   ? "backup confirmed, it will restore from the adapter's copy"
                   : "not confirmed (RAM untouched): it goes back to the running image");
        }
        // No byte for MENU_IDLE_US: the ticks stopped, so the 68000 is lost (crashed, halted), or in FINAL with its
        // MAGIC read unseen. Before the confirm RAM was never written: hand over as at MAGIC (FINAL is kept). After
        // it, never: loading the image would overwrite the backup (MENU_BUF) a live 68000 still restores from. The
        // menu stays in the table with STATUS RESTORE, so the program restores first whatever it does next (its own
        // way out, or started again by a reset), and the hand-over comes at its MAGIC read as ever (menu_run_stalled).
        if (!s->prog_in_reset && fine_us() - r->t_last > MENU_IDLE_US) {
            bool first = !r->stalled;
            if (menu_run_stalled(r)) {
                if (first) {
                    s->aborts++;
                    printf("switch    menu: NO PROGRESS for %u s at byte %lu after the confirm: the Amiga's RAM may hold the "
                           "menu; NOT handing over (that would overwrite the backup). Waiting for it to restore: "
                           "reset the Amiga\n", MENU_IDLE_US / 1000000u, (unsigned long)r->bytes);
                }
                r->t_last = fine_us();
            } else {
                printf("switch    menu: no progress for %u s at byte %lu (status %u, RAM untouched): handing over anyway\n",
                       MENU_IDLE_US / 1000000u, (unsigned long)r->bytes, r->status);
                s->aborts++;
                menu_hand_over(s);
            }
        }
        return;
    }
    if (s->phase == SW_SHOWING || s->phase == SW_RELEASING) {
        if (moved && s->peek == PEEK_RELEASING) {
            reads_again(s, reads, t, quiet);   // the start-up check's hand-over: the reset that began it counts
        } else if (moved) {
            s->last_reads = reads;
            s->quiet_since = t;
            if (s->banner_in_reset) { s->banner_in_reset = false; s->phase_since = t; }
        } else if (s->phase == SW_SHOWING && !s->banner_in_reset && quiet >= ROMSWITCH_ARM_MS) {
            s->banner_in_reset = true;   // reset while it shows: step on
            s->trap_prog = PROG_NONE;    // (a Help just before the reset is forgotten)
            s->next = next_servable(s, s->next);
            install_banner(s, s->next);
            s->steps++;
        } else if (s->banner_in_reset && quiet >= ROMSWITCH_CANCEL_MS) {
            finish(s, RUN_TIMEOUT);
            return;
        }
        if (s->phase == SW_SHOWING && !s->banner_in_reset && t - s->phase_since > 12000) finish(s, RUN_TIMEOUT);
        else if (s->phase == SW_RELEASING && t - s->phase_since > 1000) {
            const rom_entry_t *e = &s->entries[s->next];
            put_entry_range(e, FINAL_IDX, FINAL_WORDS);
            rom_table_put(MAGIC_IDX, rom_entry_word(e, MAGIC_IDX));
            if (s->peek == PEEK_RELEASING) peek_finish(s);
            else finish(s, RUN_SWITCHED);
        }
        return;
    }

    if (!moved) {
        bool double_reset = t - quiet >= s->reset_end && (t - quiet) - s->reset_end < ROMSWITCH_DOUBLE_MS;
        bool armed = s->phase == SW_ARMED;
        if (!armed && !s->reset_seen && quiet >= (double_reset ? ROMSWITCH_ARM_MS : ROMSWITCH_RESET_MS)) {
            s->reset_seen = true;
            s->recheck_at = t;
            at_reset(s);
            peek_watch(s);   // the start-up check, at the reset's end (unless the banner goes in, below)
        } else if (!armed && s->reset_seen && t - s->recheck_at >= 1000) {
            // Still quiet (a crashed machine, or held in reset): check again, so a change made meanwhile
            // (swd.sh role/select) is in place before the CPU starts. A reset inside a silence is invisible.
            s->recheck_at = t;
            at_reset(s);
            peek_watch(s);
        }
        // The banner is a 16-bit ROM for now: a 32-bit pair switches only by selection (swd.sh select).
        // Only a second reset opens it. A long hold isn't used: a crashed machine (CPU halted) is just as
        // quiet, and the reset that follows a crash must not switch ROMs.
        if (!armed && !s->gave_up && s->current >= 0 && romswitch_servable_count(s) > 1 && !rom_role_is_32(rom_role()) &&
            double_reset && quiet >= ROMSWITCH_ARM_MS) {
            s->next = next_servable(s, s->current);
            if (s->next != s->current) {
                install_banner(s, s->next);
                s->phase = SW_ARMED;
                s->peek = PEEK_NONE;   // the banner, not the start-up check
                printf("switch    second reset: banner in place\n");
            }
        }
        if (s->phase == SW_ARMED && quiet >= ROMSWITCH_CANCEL_MS) {
            remove_banner(s);
            s->phase = SW_IDLE;
            s->gave_up = true;   // not again until the Amiga reads ROM (a crashed or switched-off machine stays quiet)
            s->cancels++;
            printf("switch    held past %u s: cancelled, keeping entry %d\n", ROMSWITCH_CANCEL_MS / 1000, s->current);
        }
        return;
    }

    reads_again(s, reads, t, quiet);
    s->peek = PEEK_NONE;   // (a watch that saw no vector fetch: the table was never touched)
    if (s->phase == SW_ARMED) {
        s->phase = SW_SHOWING;           // reads again: the banner runs
        s->trap_prog = PROG_NONE;
        s->phase_since = t;
        s->banner_in_reset = false;
        s->reset_end = 0x80000000u;      // the banner's own resets don't count towards another pair
        s->probing = false;
        return;
    }
    // Meanwhile, get ready: CRC and font of one image per call, so a banner can go in quickly.
    for (int i = 0; i < s->count; i++)
        if (rom_entry_servable(&s->entries[i]) && !cached(s, i)) { info_for(s, i); break; }
}

// Called every millisecond while romswitch_poll follows the banner or the menu (the main loop is held meanwhile):
// romserve.c keeps the LED going and serves the link here (link_poll), so the main board's calls are answered.
__attribute__((weak)) void romswitch_busy_ms(const romswitch_t *s) { (void)s; }

#ifndef WIFIROM_SIM
static bool followed(const romswitch_t *s) {
    return s->phase == SW_SHOWING || s->phase == SW_RELEASING || s->phase == SW_TRAP || s->phase == SW_PEEK ||
           s->phase == SW_MENU || s->peek == PEEK_WATCH;
}
#endif

void romswitch_poll(romswitch_t *s) {
    poll_core(s);
#ifndef WIFIROM_SIM
    // On the adapter, follow the banner closely: sample the DMA's last address in a tight loop (interrupts
    // off; the bus itself needs no CPU), keeping time every millisecond.
    if (!followed(s)) return;
    uint32_t irq = save_and_disable_interrupts();
    uint64_t tick = time_us_64();
    while (followed(s)) {
        // While the start-up check watches a quiet bus, the DMA's last address is the last read before the quiet: the
        // first that differs is the first read after it (the reset's vector fetch, or not). Some 1.5 us to answer it.
        uint32_t idx = rom_bus_last_word_index();
        if (s->peek == PEEK_WATCH && idx != s->peek_idx && idx < 4) {
            // The reset's vector fetch: the loop goes in at the reset PC here, at once. The CPU fetches it some 1.5 us
            // on, and romswitch_read's code (peek_first), not run during the quiet, comes from flash (XIP cache
            // misses): measured 16 us on the A500+, too late. peek_first writes it again, and does the rest.
            rom_table_put(s->peek_pc, TRAP_LOOP);
        }
        if (s->peek != PEEK_WATCH || idx != s->peek_idx) romswitch_read(s, idx);
        uint64_t now = time_us_64();
        if (now - tick >= 1000) {
            tick = now;
            poll_core(s);
            // The time away from the bus (the LED, the link: usually well under a microsecond, a link frame some
            // tens of us) is recorded while the menu runs, for menu_run_log: a 68000 read lasts over 500 ns, and the
            // 68000 re-reads a channel word until it is acked, so a gap costs turns, never a byte.
            uint64_t t0 = time_us_64();
            romswitch_busy_ms(s);
            if (s->phase == SW_MENU) menu_run_busy(menu_run_state(), (uint32_t)(time_us_64() - t0));
        }
    }
    restore_interrupts(irq);
#endif
}
