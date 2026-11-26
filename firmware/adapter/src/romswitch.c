#include "romswitch.h"

#include <stdio.h>
#include <string.h>
#include "banner_layout.h"
#include "banner_rom.h"
#include "hardware/sync.h"
#include "pico/time.h"
#include "rom_bus.h"

#define BLOCK_IDX   (BANNER_BLOCK / 2)
#define BLOCK_WORDS (BANNER_BLOCK_SIZE / 2)
#define FINAL_IDX   (BANNER_FINAL / 2)
#define FINAL_WORDS (BANNER_FINAL_SIZE / 2)
#define MAGIC_IDX   (BANNER_MAGIC / 2)

#define TEXT_COLS   16   // 8 sprites x 16 pixels, 8-pixel glyphs
#define TEXT_LINES  3
#define LINE_ROWS   16   // 8 glyph rows, each shown twice
#define GAP_ROWS    6
#define BITMAP_ROWS (TEXT_LINES * LINE_ROWS + (TEXT_LINES - 1) * GAP_ROWS)
#define TEXT_X      (0x81 + (320 - TEXT_COLS * 8) / 2)   // first sprite's horizontal position
#define TEXT_Y      (0x90 - BITMAP_ROWS / 2)

static inline uint32_t now_ms(void) { return to_ms_since_boot(get_absolute_time()); }
static rom_info_t *info_for(romswitch_t *s, int i);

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

// The next image after `from` that can be served and passes its CRC (wrapping round, possibly to `from`).
static int next_servable(romswitch_t *s, int from) {
    for (int k = 1; k <= s->count; k++) {
        int i = (from + k) % s->count;
        if (rom_entry_servable(&s->entries[i]) && (i == s->current || info_for(s, i)->crc_ok)) return i;
    }
    return from;
}

bool romswitch_init(romswitch_t *s) {
    memset(s, 0, sizeof *s);
    s->pending = -1;
    s->count = rom_store_scan(s->entries, ROM_STORE_MAX);
    s->current = rom_store_selected(s->entries, s->count);
    return s->current >= 0;
}

bool romswitch_load(romswitch_t *s, int i) {
    rom_image_t img;
    rom_image_load(&img, &s->entries[i]);
    s->current = i;
    s->serving_offset = s->entries[i].offset;
    s->serving_crc = s->entries[i].crc32;
    return img.status == ROM_OK;
}

// At a reset: read the store again (it may have changed over SWD), then put the image that should
// boot in place if it isn't already.
static void at_reset(romswitch_t *s) {
    s->count = rom_store_scan(s->entries, ROM_STORE_MAX);
    s->current = -1;
    for (int i = 0; i < s->count; i++)
        if (s->entries[i].offset == s->serving_offset && s->entries[i].crc32 == s->serving_crc) s->current = i;
    int want = s->pending >= 0 && s->pending < s->count ? s->pending : rom_store_selected(s->entries, s->count);
    s->pending = -1;
    if (want < 0 || want == s->current) return;
    bool ok = romswitch_load(s, want);
    printf("switch    reset: now serving entry %d%s\n", want, ok ? "" : " (CRC MISMATCH)");
    if (ok) rom_store_select(&s->entries[want]);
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

typedef struct {
    const uint8_t *rom;
    uint32_t data, loc;   // offsets of tf_CharData and tf_CharLoc in the image
    uint16_t modulo;
    uint8_t lo, hi;
} topaz_t;

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }

// Finds the 8x8 ROM font by its TextFont fields: tf_YSize 8, tf_XSize 8, tf_LoChar 32, tf_HiChar 255.
static bool scan_topaz(const rom_entry_t *e, topaz_t *t) {
    if (!e->kick) return false;
    const uint8_t *r = rom_entry_data(e);
    uint32_t size = e->size, base = be32(r + 4) & ~(size - 1);   // from the reset PC: $F80000 or $FC0000
    for (uint32_t k = 12; k + 12 < size; k++) {
        if (r[k] != 0x20 || r[k + 1] != 0xff) continue;
        if (be16(r + k - 12) != 8 || be16(r + k - 8) != 8) continue;
        uint32_t cd = be32(r + k + 2) - base, cl = be32(r + k + 8) - base;
        uint16_t mod = be16(r + k + 6);
        if (cd >= size || cl >= size || mod < 100 || mod > 256) continue;
        *t = (topaz_t){r, cd, cl, mod, 0x20, 0xff};
        return true;
    }
    return false;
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

static uint8_t topaz_row(const topaz_t *t, uint8_t c, int y) {
    if (c < t->lo || c > t->hi) c = '?';
    const uint8_t *loc = t->rom + t->loc + 4 * (c - t->lo);
    uint32_t off = be16(loc), w = be16(loc + 2), bits = 0;
    for (uint32_t x = 0; x < w && x < 8; x++) {
        uint32_t b = off + x;
        if (t->rom[t->data + y * t->modulo + b / 8] & (0x80 >> (b % 8))) bits |= 0x80u >> x;
    }
    return (uint8_t)bits;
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
    int pos = romswitch_position(s, next), total = romswitch_servable_count(s);
    if (font) {
        snprintf(lines[0], sizeof lines[0], "ROM %d of %d", pos, total);
        snprintf(lines[1], sizeof lines[1], "%s", name ? name : (e->kick ? "Kickstart" : "ROM image"));
        if (e->kick) snprintf(lines[2], sizeof lines[2], "%u.%u%s", e->ver, e->rev, next == s->current ? " (now)" : "");
        else snprintf(lines[2], sizeof lines[2], "%08lx", (unsigned long)e->crc32);
    } else {
        snprintf(lines[0], sizeof lines[0], "%d/%d", pos, total);
        lines[1][0] = 0;
        if (e->kick) snprintf(lines[2], sizeof lines[2], "%u.%u", e->ver, e->rev);
        else lines[2][0] = 0;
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
}

// Puts the current image back over what the banner used.
static void remove_banner(const romswitch_t *s) {
    const rom_entry_t *e = &s->entries[s->current];
    put_entry_range(e, 0, 4);
    put_entry_range(e, BLOCK_IDX, BLOCK_WORDS);
}

// ---------------------------------------------------------------------------------------------------
// The banner run. Blocks with interrupts off; the bus doesn't need the CPU. Runs from flash (XIP):
// polling one DMA register is quick enough to catch a 68000 read, which lasts over 500 ns.

typedef enum { RUN_SWITCHED, RUN_NOT_BANNER, RUN_TIMEOUT } run_result_t;

static bool banner_word(uint32_t idx) { return idx < 4 || (idx >= BLOCK_IDX && idx < BLOCK_IDX + BLOCK_WORDS); }

static run_result_t run_banner(romswitch_t *s, int *nextp) {
    uint64_t t0 = time_us_64(), quiet_since = t0, peek_at = t0;
    uint32_t reads = rom_bus_reads();
    bool in_reset = false;
    // 1. Wait for the banner's last loop to read MAGIC. Anything outside the banner means this wasn't a
    //    reset. A reset while it shows steps to the next image.
    for (;;) {
        uint32_t idx = rom_bus_last_word_index();
        if (idx == MAGIC_IDX && !in_reset) break;
        if (!banner_word(idx)) return RUN_NOT_BANNER;
        uint64_t now = time_us_64();
        if (now - peek_at < 1000) continue;
        peek_at = now;
        uint32_t r = rom_bus_reads();
        if (r != reads) {
            reads = r;
            quiet_since = now;
            if (in_reset) { in_reset = false; t0 = now; }
        } else if (!in_reset && now - quiet_since >= ROMSWITCH_ARM_MS * 1000u) {
            in_reset = true;
            *nextp = next_servable(s, *nextp);
            install_banner(s, *nextp);
            s->steps++;
        } else if (in_reset && now - quiet_since >= ROMSWITCH_CANCEL_MS * 1000u) {
            return RUN_TIMEOUT;
        }
        if (!in_reset && now - t0 > 8000000) return RUN_TIMEOUT;
    }
    const rom_entry_t *e = &s->entries[*nextp];
    s->shown_ms = (uint32_t)((time_us_64() - t0) / 1000);
    // 2. Load the new image everywhere except the loop the CPU is sitting in and the word it polls.
    for (uint32_t i = 0; i < ROM_TABLE_WORDS; i++)
        if (!in_hold(i)) rom_table_put(i, rom_entry_word(e, i));
    // 3. Release the loop: MAGIC no longer reads as the marker.
    uint16_t m = rom_entry_word(e, MAGIC_IDX);
    rom_table_put(MAGIC_IDX, m == BANNER_MARKER ? (uint16_t)~BANNER_MARKER : m);
    // 4. The CPU resets and jumps through the new ROM's $F80002: once it reads anything else, fill in the rest.
    uint64_t t1 = time_us_64();
    for (;;) {
        uint32_t idx = rom_bus_last_word_index();
        if (!in_hold(idx)) break;
        if (time_us_64() - t1 > 1000000) break;
    }
    put_entry_range(e, FINAL_IDX, FINAL_WORDS);
    rom_table_put(MAGIC_IDX, m);
    return RUN_SWITCHED;
}

// ---------------------------------------------------------------------------------------------------

void romswitch_poll(romswitch_t *s) {
    static uint32_t last_reads, quiet_since, reset_end = 0x80000000u;
    static bool armed, started, reset_seen;
    static int next;
    uint32_t reads = rom_bus_reads(), t = now_ms();
    if (!started) { started = true; last_reads = reads; quiet_since = t; }

    if (reads == last_reads) {
        uint32_t quiet = t - quiet_since;
        bool double_reset = t - quiet >= reset_end && (t - quiet) - reset_end < ROMSWITCH_DOUBLE_MS;
        if (!armed && !reset_seen && quiet >= (double_reset ? ROMSWITCH_ARM_MS : ROMSWITCH_RESET_MS)) {
            reset_seen = true;
            at_reset(s);
        }
        if (!armed && s->current >= 0 && romswitch_servable_count(s) > 1 &&
            (quiet >= ROMSWITCH_HOLD_MS || (double_reset && quiet >= ROMSWITCH_ARM_MS))) {
            next = next_servable(s, s->current);
            if (next != s->current) {
                install_banner(s, next);
                armed = true;
                printf("switch    %s: banner in place\n", quiet >= ROMSWITCH_HOLD_MS ? "long reset" : "second reset");
            }
        }
        if (armed && quiet >= ROMSWITCH_CANCEL_MS) {
            remove_banner(s);
            armed = false;
            s->cancels++;
            printf("switch    held past %u s: cancelled, keeping entry %d\n", ROMSWITCH_CANCEL_MS / 1000, s->current);
        }
        return;
    }

    if (t - quiet_since >= ROMSWITCH_RESET_MS) reset_end = t;   // a reset just ended
    last_reads = reads;
    quiet_since = t;
    reset_seen = false;
    if (!armed) {
        // Meanwhile, get ready: CRC and font of one image per call, so a banner can go in quickly.
        for (int i = 0; i < s->count; i++)
            if (rom_entry_servable(&s->entries[i]) && !cached(s, i)) { info_for(s, i); break; }
        return;
    }

    armed = false;
    reset_end = 0x80000000u;   // the banner's own resets don't count towards another pair
    uint32_t irq = save_and_disable_interrupts();
    run_result_t r = run_banner(s, &next);
    restore_interrupts(irq);
    if (r == RUN_SWITCHED && next == s->current) {
        s->cancels++;
        printf("switch    stepped round to entry %d: no change\n", next);
    } else if (r == RUN_SWITCHED) {
        s->current = next;
        s->serving_offset = s->entries[next].offset;
        s->serving_crc = s->entries[next].crc32;
        s->pending = -1;
        s->switches++;
        bool saved = rom_store_select(&s->entries[next]);
        printf("switch    now serving entry %d%s (banner ran %lu ms)\n", next, saved ? ", saved as the default" : ", NOT saved",
               (unsigned long)s->shown_ms);
    } else {
        remove_banner(s);   // not a reset after all (or the banner never finished): back to the image it had
        s->aborts++;
        printf("switch    %s: kept entry %d\n", r == RUN_NOT_BANNER ? "reads outside the banner" : "banner timed out",
               s->current);
    }
    last_reads = rom_bus_reads();
    quiet_since = now_ms();
}
