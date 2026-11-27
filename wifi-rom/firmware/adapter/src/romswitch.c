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
#include "spike_layout.h"
#include "topaz.h"

#ifdef WIFIROM_SIM   // the model: emulated time to the cycle, and a hook for chip RAM dumps (wifirom_sim.c)
uint32_t wifirom_sim_fine_us(void);
void wifirom_sim_spike_event(int ev);   // 0: the spike (or the boot menu) starts, 1: it hands back
#define fine_us() wifirom_sim_fine_us()
#else
#define fine_us() time_us_32()
#define wifirom_sim_spike_event(ev) ((void)0)
#endif

#define SPIKE_IDLE_US 15000000u   // SW_SPIKE, SW_MENU: leave after this long with no byte accepted

enum { PROG_NONE, PROG_SPIKE, PROG_MENU };   // romswitch_t.trap_prog

#define BLOCK_IDX   (BANNER_BLOCK / 2)
#define BLOCK_WORDS (BANNER_BLOCK_SIZE / 2)
#define FINAL_IDX   (BANNER_FINAL / 2)
#define FINAL_WORDS (BANNER_FINAL_SIZE / 2)
#define MAGIC_IDX   (BANNER_MAGIC / 2)
#define KEYS_IDX    (BANNER_KEYS / 2)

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

// Hidden in the boot menu's config, read in place from flash (no RAM for a copy). The listing rules are rom_listed.h's.
static bool hidden_cb(void *ctx, const rom_entry_t *e) {
    (void)ctx;
    uint32_t len;
    const uint8_t *blob = menu_config_blob(&len);
    return blob && menu_config_blob_hidden(blob, len, e->crc32, e->size);
}
static bool listed(const romswitch_t *s, int i) {
    return rom_listed(s->entries, i, rom_store_selected(s->entries, s->count), hidden_cb, NULL);
}
static int listed_count(const romswitch_t *s) {
    return rom_listed_count(s->entries, s->count, rom_store_selected(s->entries, s->count), hidden_cb, NULL);
}
static int listed_position(const romswitch_t *s, int i) {
    return rom_listed_position(s->entries, s->count, i, rom_store_selected(s->entries, s->count), hidden_cb, NULL);
}

// The current image stays steppable even if hidden (stepping round to it cancels); the rest must be listed.
static bool usable(romswitch_t *s, int i) {
    if (!rom_entry_servable(&s->entries[i])) return false;
    return i == s->current || (info_for(s, i)->crc_ok && listed(s, i));
}

// The next (dir 1) or previous (dir -1) usable image after `from`, wrapping round, possibly to `from`.
static bool usable_cb(void *s, int i) { return usable((romswitch_t *)s, i); }
static int step_servable(romswitch_t *s, int from, int dir) { return rom_step(s->count, from, dir, usable_cb, s); }
static int next_servable(romswitch_t *s, int from) { return step_servable(s, from, 1); }

bool romswitch_init(romswitch_t *s) {
    memset(s, 0, sizeof *s);
    s->pending = -1;
    s->count = rom_store_order(s->entries, rom_store_scan(s->entries, ROM_STORE_MAX));   // menu order
    s->current = rom_store_selected(s->entries, s->count);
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
    s->count = rom_store_order(s->entries, rom_store_scan(s->entries, ROM_STORE_MAX));   // menu order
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

static bool in_hold(uint32_t idx) {
    return (idx >= FINAL_IDX && idx < FINAL_IDX + FINAL_WORDS) || idx == MAGIC_IDX;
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

bool romswitch_font(romswitch_t *s, topaz_t *t) {
    if (s->current >= 0 && s->current < s->count && find_topaz(s, s->current, t)) return true;
    for (int i = 0; i < s->count; i++)
        if (find_topaz(s, i, t)) return true;
    return false;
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
    int pos = listed_position(s, next), total = listed_count(s);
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

enum { SW_IDLE, SW_ARMED, SW_SHOWING, SW_RELEASING, SW_TRAP, SW_SPIKE, SW_MENU };
typedef enum { RUN_SWITCHED, RUN_NOT_BANNER, RUN_TIMEOUT } run_result_t;

static bool banner_word(uint32_t idx) { return idx < 4 || (idx >= BLOCK_IDX && idx < BLOCK_IDX + BLOCK_WORDS); }

static void finish(romswitch_t *s, run_result_t r) {
    s->phase = SW_IDLE;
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
        if (restarting) {   // (the boot menu's Set default has saved the default already)
            bool def = rom_store_selected(s->entries, s->count) == next;
            printf("switch    now serving entry %d, restarted (%s; ran %lu ms)\n", next,
                   def ? "it is the default" : "default unchanged", (unsigned long)s->shown_ms);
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

// A key read in the banner's key window (raw Amiga key code): step, jump to a number, or keep the current.
static void on_key(romswitch_t *s, uint8_t code) {
    static const uint8_t pad[10] = {0x0f, 0x1d, 0x1e, 0x1f, 0x2d, 0x2e, 0x2f, 0x3d, 0x3e, 0x3f};   // keypad 0-9
    int to = -1, n = -1;
    if (code == 0x4e || code == 0x4d) to = step_servable(s, s->next, 1);        // right, down
    else if (code == 0x4f || code == 0x4c) to = step_servable(s, s->next, -1);  // left, up
    else if (code == 0x45) to = s->current;                                     // Esc: keep the current one
    else if (code >= 0x01 && code <= 0x0a) n = code == 0x0a ? 10 : code;        // 1-9, 0 = 10
    else for (int d = 0; d < 10; d++) if (pad[d] == code) n = d ? d : 10;
    if (n > 0) {   // the n-th image the banner lists (servable, not hidden), in menu order (rom_store_order)
        int i = rom_listed_nth(s->entries, s->count, n, rom_store_selected(s->entries, s->count), hidden_cb, NULL);
        if (i >= 0 && usable(s, i)) to = i;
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
        if (!in_hold(i)) rom_table_put(i, rom_entry_word(e, i));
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

// Words the field must not cover: the code it leads to.
static bool trap_kept(const romswitch_t *s, uint32_t i) {
    if (i < TRAP_VECTORS) return true;
    if (s->trap_banner) return i >= BLOCK_IDX;
    return in_hold(i);
}

// The CPU loops at word x (bra.s *): write the catch code beside it, then turn the loop into a branch to it.
// The 68000 fetches x and x+1 as it goes round, never the words around them.
static void trap_catch(romswitch_t *s, uint32_t x) {
    uint16_t code[8];
    int n = 0;
    code[n++] = 0x46fc; code[n++] = 0x2700;                 // move.w #$2700,sr  (from user mode: a privilege
                                                            //   violation, whose handler is in ROM: caught again)
    if (s->trap_banner) {
        code[n++] = 0x4e70;                                 // reset             (the chips, as at power-on)
        code[n++] = 0x4ef9; code[n++] = banner_head[2]; code[n++] = banner_head[3];   // jmp banner entry (the spike's too)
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
    rom_table_put(x, branch);
    s->trap_lo = at;
    s->trap_hi = at + n;
    s->trap_at = x;
    s->catches++;
}

bool romswitch_trap(romswitch_t *s, int i, bool banner) {
    if (s->phase != SW_IDLE || s->current < 0 || rom_role_is_32(rom_role())) return false;
    if (banner) {
        if (romswitch_servable_count(s) < 2) return false;
        i = next_servable(s, s->current);
    } else if (i < 0 || i >= s->count || !usable(s, i)) {
        return false;
    }
    s->trap_banner = banner;
    s->trap_prog = PROG_NONE;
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

// The trap into a program in the block (the spike, the boot menu): the same catch as the banner's (RESET, then JMP
// to the block's entry), back to the image that runs now unless the program says otherwise, default untouched.
// The caller installs the program over the field.
static void trap_prog_field(romswitch_t *s, uint8_t prog, int next) {
    s->trap_banner = true;
    s->trap_prog = prog;
    s->restarting = true;
    s->next = next;
    for (uint32_t w = 0; w < TRAP_VECTORS; w += 2) { rom_table_put(w, 0x00f8); rom_table_put(w + 1, 0x0400); }
    for (uint32_t w = TRAP_VECTORS; w < ROM_TABLE_WORDS; w++) rom_table_put(w, TRAP_LOOP);
}

static void trap_prog_go(romswitch_t *s) {
    s->trap_n = 0;
    s->trap_at = s->trap_lo = s->trap_hi = ~0u;
    s->trap_reads = rom_bus_reads();
    s->traps++;
    s->phase = SW_TRAP;
    s->phase_since = now_ms();
}

bool romswitch_spike(romswitch_t *s, bool fill) {
    if (s->phase != SW_IDLE || s->current < 0 || rom_role_is_32(rom_role())) return false;
    trap_prog_field(s, PROG_SPIKE, s->current);
    spike_install(&s->spike, fill ? SPIKE_FLAG_FILL : 0);
    trap_prog_go(s);
    printf("switch    trap: restarting into the spike (chip RAM backup test%s), then entry %d\n",
           fill ? ", FILL test: region overwritten with a pattern first" : "", s->current);
    return true;
}

bool romswitch_menu(romswitch_t *s, bool from_banner, int start_idx) {
    if (from_banner) return false;   // Task 5
    if (s->phase != SW_IDLE || s->current < 0 || rom_role_is_32(rom_role())) return false;
    if (start_idx < 0 || start_idx >= s->count || !rom_entry_servable(&s->entries[start_idx])) start_idx = s->current;
    trap_prog_field(s, PROG_MENU, start_idx);   // next = the highlight to start with, until the menu decides
    menu_run_install();
    trap_prog_go(s);
    printf("switch    trap: restarting into the boot menu (entry %d highlighted, %d running)\n", start_idx, s->current);
    return true;
}

// The menu program is in its FINAL loop (or lost): put the image it chose in place around it. Boot and the countdown
// boot once; Set default saves the default first (here, with the 68000 parked: a flash write takes a while);
// anything else goes back to the running image.
static void menu_hand_over(romswitch_t *s) {
    menu_run_t *r = menu_run_state();
    wifirom_sim_spike_event(1);
    s->shown_ms = now_ms() - s->phase_since;
    menu_run_log(r);
    int i;
    menu_action_t a = menu_run_outcome(r, &i);
    // The menu chose from its copy of the entries: the same list unless the store was rescanned meanwhile.
    bool same = i >= 0 && i < s->count && i < r->n && s->entries[i].offset == r->e[i].offset &&
                s->entries[i].crc32 == r->e[i].crc32 && rom_entry_servable(&s->entries[i]);
    s->restarting = true;
    s->next = s->current;
    if (a != MA_CANCEL && same) {
        if (a == MA_SET_DEFAULT) {
            bool ok = rom_store_select(&s->entries[i]);
            printf("switch    menu: entry %d %s\n", i, ok ? "saved as the default" : "NOT saved as the default");
        }
        s->next = i;
    }
    s->trap_prog = PROG_NONE;
    hand_over(s);
}

static void trap_read(romswitch_t *s, uint32_t idx) {
    if (!s->trap_banner && idx == MAGIC_IDX) {          // in the last loop, in supervisor mode: hand over
        s->shown_ms = now_ms() - s->phase_since;
        hand_over(s);
        return;
    }
    // At the program's entry (the spike, the menu): it runs from here. Any fetch in its code counts (on the adapter,
    // sampling may miss the single fetch of the entry word; the emulator sees it).
    if (s->trap_prog != PROG_NONE && idx >= BLOCK_IDX && idx < BANNER_PARAMS / 2) {
        wifirom_sim_spike_event(0);
        s->phase_since = now_ms();
        s->prog_in_reset = false;
        if (s->trap_prog == PROG_MENU) {
            topaz_t t;
            bool font = romswitch_font(s, &t);
            menu_run_start(menu_run_state(), s->entries, s->count, rom_store_selected(s->entries, s->count), s->current,
                           s->next, font ? &t : NULL);
            menu_run_state()->t_last = fine_us();
            s->phase = SW_MENU;
            printf("switch    menu: running (entry seen at word %05lx)%s\n", (unsigned long)idx, font ? "" : ", no Topaz");
            return;
        }
        s->phase = SW_SPIKE;
        s->spike.runs = 1;
        s->spike.t_last = fine_us();
        printf("switch    spike: running (entry seen at word %05lx)\n", (unsigned long)idx);
        return;
    }
    if (s->trap_banner && idx == BLOCK_IDX) {           // at the banner's entry: it runs from here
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

void romswitch_read(romswitch_t *s, uint32_t idx) {
    if (s->phase == SW_TRAP) { trap_read(s, idx); return; }
    if (s->phase == SW_SPIKE) {
        if (idx == MAGIC_IDX) {   // in its last loop: the image goes back in around it, as after the banner
            wifirom_sim_spike_event(1);
            s->shown_ms = now_ms() - s->phase_since;
            spike_log(&s->spike);
            hand_over(s);
        } else if (idx - SPIKE_CHAN / 2 < SPIKE_CHAN_WORDS) {   // only channel reads need the time
            spike_read(&s->spike, idx, fine_us());
        }
        return;
    }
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
            hand_over(s);
        } else if (!banner_word(idx)) {
            finish(s, RUN_NOT_BANNER);
        }
    } else if (s->phase == SW_RELEASING && !in_hold(idx)) {
        // The CPU did RESET and jumped through the new ROM's $F80002: fill in the loop's words too.
        const rom_entry_t *e = &s->entries[s->next];
        put_entry_range(e, FINAL_IDX, FINAL_WORDS);
        rom_table_put(MAGIC_IDX, rom_entry_word(e, MAGIC_IDX));
        finish(s, RUN_SWITCHED);
    }
}

// ---------------------------------------------------------------------------------------------------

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

    if (s->phase == SW_TRAP) {
        if (t - s->phase_since > 3000) {
            // Never got there. If it didn't read the ROM at all (a program running from RAM with the OS
            // off), nothing was disturbed: the image goes back and the Amiga carries on.
            bool untouched = reads == s->trap_reads;
            romswitch_load(s, s->current);
            s->phase = SW_IDLE;
            s->restarting = false;
            s->aborts++;
            printf("switch    trap: %s (%lu catches)\n", untouched ? "the Amiga isn't reading the ROM: nothing changed"
                                                            : "lost the CPU: reset the Amiga", (unsigned long)s->catches);
            s->last_reads = reads;
            s->quiet_since = t;
        }
        return;
    }
    if (s->phase == SW_SPIKE) {
        if (moved) {
            s->last_reads = reads;
            s->quiet_since = t;
            if (s->prog_in_reset) { s->prog_in_reset = false; s->spike.runs++; s->spike.t_last = fine_us(); }
        } else if (!s->prog_in_reset && quiet >= ROMSWITCH_ARM_MS) {
            s->prog_in_reset = true;   // a reset while it runs: it starts again from the spike's own vectors
            spike_reset(&s->spike);
            printf("switch    spike: reset while it ran: %s\n", s->spike.status == SPIKE_ST_CONFIRMED
                   ? "backup confirmed, it will restore from the adapter's copy" : "not confirmed, it backs up again");
        }
        // No byte for SPIKE_IDLE_US: the 68000 is in its FINAL loop and its MAGIC read went unseen, or it is lost.
        // Its sends all time out (well under this), so it never stays away longer while it runs, and once the
        // backup is confirmed it restores RAM whatever the channel does. Hand over as at MAGIC: the image goes in
        // around the FINAL loop, which the 68000 then leaves through RESET + JMP $F80002.
        if (!s->prog_in_reset && fine_us() - s->spike.t_last > SPIKE_IDLE_US) {
            printf("switch    spike: no progress for %u s at byte %lu (status %u): handing over anyway\n",
                   SPIKE_IDLE_US / 1000000u, (unsigned long)s->spike.n, s->spike.status);
            spike_log(&s->spike);
            s->shown_ms = t - s->phase_since;
            s->aborts++;
            hand_over(s);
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
            // A reset while it runs: it starts again from its own vectors (words 0-3). Task 5 decides what a reset
            // in the menu means; for now the program only restores, and the outcome is a cancel.
            s->prog_in_reset = true;
            menu_run_reset(r);
            printf("switch    menu: reset while it ran: %s\n", r->status == MR_DONE
                   ? "backup confirmed, it will restore from the adapter's copy" : "not confirmed, it backs up again");
        }
        // No byte for SPIKE_IDLE_US: the ticks stopped, so the 68000 is in FINAL with its MAGIC read unseen, or lost.
        // Hand over as at MAGIC (FINAL is kept).
        if (!s->prog_in_reset && fine_us() - r->t_last > SPIKE_IDLE_US) {
            printf("switch    menu: no progress for %u s at byte %lu (status %u): handing over anyway\n",
                   SPIKE_IDLE_US / 1000000u, (unsigned long)r->bytes, r->status);
            s->aborts++;
            menu_hand_over(s);
        }
        return;
    }
    if (s->phase == SW_SHOWING || s->phase == SW_RELEASING) {
        if (moved) {
            s->last_reads = reads;
            s->quiet_since = t;
            if (s->banner_in_reset) { s->banner_in_reset = false; s->phase_since = t; }
        } else if (s->phase == SW_SHOWING && !s->banner_in_reset && quiet >= ROMSWITCH_ARM_MS) {
            s->banner_in_reset = true;   // reset while it shows: step on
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
            finish(s, RUN_SWITCHED);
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
        } else if (!armed && s->reset_seen && t - s->recheck_at >= 1000) {
            // Still quiet (a crashed machine, or held in reset): check again, so a change made meanwhile
            // (swd.sh role/select) is in place before the CPU starts. A reset inside a silence is invisible.
            s->recheck_at = t;
            at_reset(s);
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

    if (quiet >= ROMSWITCH_RESET_MS) {   // a reset just ended: watch how the boot goes
        s->reset_end = t;
        s->probing = true;
        s->probe_at = t;
        s->probe_reads = s->last_reads;
    }
    s->last_reads = reads;
    s->quiet_since = t;
    s->reset_seen = false;
    s->gave_up = false;
    if (s->phase == SW_ARMED) {
        s->phase = SW_SHOWING;           // reads again: the banner runs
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

// Called every millisecond while romswitch_poll follows the banner (the main loop is held meanwhile).
__attribute__((weak)) void romswitch_busy_ms(const romswitch_t *s) { (void)s; }

void romswitch_poll(romswitch_t *s) {
    poll_core(s);
#ifndef WIFIROM_SIM
    // On the adapter, follow the banner closely: sample the DMA's last address in a tight loop (interrupts
    // off; the bus itself needs no CPU), keeping time every millisecond.
    if (s->phase != SW_SHOWING && s->phase != SW_RELEASING && s->phase != SW_TRAP && s->phase != SW_SPIKE &&
        s->phase != SW_MENU)
        return;
    uint32_t irq = save_and_disable_interrupts();
    uint64_t tick = time_us_64();
    while (s->phase == SW_SHOWING || s->phase == SW_RELEASING || s->phase == SW_TRAP || s->phase == SW_SPIKE ||
           s->phase == SW_MENU) {
        romswitch_read(s, rom_bus_last_word_index());
        uint64_t now = time_us_64();
        if (now - tick >= 1000) { tick = now; poll_core(s); romswitch_busy_ms(s); }
    }
    restore_interrupts(irq);
#endif
}
