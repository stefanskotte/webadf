// The adapter rescue over SWD: see adapter_rescue.h.
#include "adapter_rescue.h"

#include <string.h>

#define BLOCK_START 0xFFFFDED3u
#define BLOCK_END   0xAB123579u
#define ITEM_TYPE   0x42u
#define ITEM_LAST   0xFFu

static uint32_t rd32(const uint8_t *b, uint32_t off) {
    uint32_t w;
    memcpy(&w, b + off, 4);
    return w;
}

bool adapter_image_type(const uint8_t *img, uint32_t n, uint32_t *word_off, uint16_t *flags) {
    if (n > 4096u) n = 4096u;
    for (uint32_t p = 0; p + 4u <= n; p += 4u) {
        if (rd32(img, p) != BLOCK_START) continue;
        int32_t fl = -1;
        uint32_t item = 0, q = p + 4u;
        while (q + 4u <= n) {   // the items: [type][size in words (16 bits for a 2-byte-size type)][...]
            const uint32_t w = rd32(img, q), t = w & 0xFFu, size = (w >> 8) & (t & 0x80u ? 0xFFFFu : 0xFFu);
            if (t == ITEM_LAST) {   // LAST, the link word, then the end marker
                if (q + 12u <= n && rd32(img, q + 8u) == BLOCK_END && fl >= 0) {
                    *word_off = item;
                    *flags = (uint16_t)fl;
                    return true;
                }
                break;
            }
            if (size == 0) break;
            if (t == ITEM_TYPE && fl < 0) { fl = (int32_t)(w >> 16); item = q; }
            q += size * 4u;
        }
    }
    return false;
}

const char *adapter_rescue_plan_check(uint32_t img_len, uint32_t pt_len) {
    if (pt_len == 0 || pt_len > RP_FLASH_SECTOR) return "the partition table does not fit its sector";
    if (img_len == 0 || img_len > ADAPTER_IMAGE_MAX) return "the adapter image does not fit slot A";
    // (constants, but checked here so a layout change cannot walk a write into the store)
    if (ADAPTER_PT2_OFF + RP_FLASH_SECTOR > ADAPTER_SLOT_A) return "the layout overlaps";
    if (ADAPTER_SLOT_A + ADAPTER_IMAGE_MAX > ADAPTER_SLOT_B) return "the layout overlaps";
    if (ADAPTER_SLOT_B + RP_FLASH_SECTOR > ADAPTER_PROTECT) return "the layout reaches the store";
    return NULL;
}

static uint32_t round_sector(uint32_t n) { return (n + RP_FLASH_SECTOR - 1u) & ~(RP_FLASH_SECTOR - 1u); }

// ---------------------------------------------------------------- the step machine

enum {
    P_ATTACH, P_HALT, P_HALT_WAIT, P_REGS, P_RUN_WAIT, P_LOOKUP, P_CALLS, P_PREPARED, P_BLANK, P_ERASE, P_LOAD, P_VERIFY,
    P_OVER,
};

static void over(rescue_run_t *s, const char *err) {
    s->err = err;
    s->over = true;
    s->phase = P_OVER;
}

static void fail_why(rescue_run_t *s, const char *dflt) {
    if (!s->rp->why) s->rp->why = dflt;
    over(s, s->rp->why);
}

static void pct(rescue_run_t *s, int p) {
    if (s->progress) s->progress(s->ctx, p);
}

static void enter(rescue_run_t *s, uint8_t phase) {
    s->phase = phase;
    s->range = 0;
    s->pos = 0;
    s->loaded = 0;
}

// A list of ROM calls, one at a time (each let go, then polled), then `then`.
static void calls(rescue_run_t *s, uint8_t then) {
    s->call_i = 0;
    s->then = then;
    s->phase = P_CALLS;
}
static void add_call(rescue_run_t *s, uint16_t fn, uint32_t a0, const char *why) {
    s->calls[s->ncalls].fn = fn;
    s->calls[s->ncalls].a[0] = a0;
    s->calls[s->ncalls].a[1] = s->calls[s->ncalls].a[2] = s->calls[s->ncalls].a[3] = 0;
    s->calls[s->ncalls].why = why;
    s->ncalls++;
}

// flash_flush_cache, then flash_reset_address_trans: reads at RP_XIP_RAW see the flash as it is now.
static void flash_done_calls(rescue_run_t *s, uint8_t then) {
    s->ncalls = 0;
    add_call(s, s->rp->f_fc, 0, "flash_flush_cache failed");
    if (s->rp->f_ra) add_call(s, s->rp->f_ra, 0, "flash_flush_cache failed");
    calls(s, then);
}

static void begin_run(rescue_run_t *s, swd_status_t st, uint8_t after, const char *why) {
    if (st) { fail_why(s, why); return; }
    s->run_why = why;
    s->after = after;
    s->phase = P_RUN_WAIT;
}

// The ranges (adapter_rescue.h's layout): what is erased, written and read back.
typedef struct { uint32_t off, len; const uint8_t *src; uint32_t patch; } range_t;
static int erase_ranges(const rescue_run_t *s, range_t r[3]) {
    r[0] = (range_t){ADAPTER_PT_OFF, 2u * RP_FLASH_SECTOR, NULL, UINT32_MAX};   // the table's two sectors
    r[1] = (range_t){ADAPTER_SLOT_A, round_sector(s->img_len), NULL, UINT32_MAX};
    r[2] = (range_t){ADAPTER_SLOT_B, RP_FLASH_SECTOR, NULL, UINT32_MAX};          // slot B's first
    return 3;
}
// Slot A first, the table last: a cut before the table leaves the table's sector blank (erased first: erase_ranges),
// which the blank check reads as needing the install (adapter_rescue_needed), so the rescue runs again at the next
// power-on; a cut inside the table's own write leaves a table cut short, read the same way.
static int program_ranges(const rescue_run_t *s, range_t r[2]) {
    r[0] = (range_t){ADAPTER_SLOT_A, s->img_len, s->img, s->tbyb_word};
    r[1] = (range_t){ADAPTER_PT_OFF, s->pt_len, s->pt, UINT32_MAX};
    return 2;
}
static int verify_ranges(const rescue_run_t *s, range_t r[4]) {
    r[0] = (range_t){ADAPTER_PT_OFF, s->pt_len, s->pt, UINT32_MAX};
    r[1] = (range_t){ADAPTER_PT2_OFF, RP_FLASH_SECTOR, NULL, UINT32_MAX};
    r[2] = (range_t){ADAPTER_SLOT_A, s->img_len, s->img, s->tbyb_word};
    r[3] = (range_t){ADAPTER_SLOT_B, RP_FLASH_SECTOR, NULL, UINT32_MAX};
    return 4;
}
static int blank_ranges(range_t r[3]) {
    r[0] = (range_t){ADAPTER_PT_OFF, RP_FLASH_SECTOR, NULL, UINT32_MAX};
    r[1] = (range_t){ADAPTER_SLOT_A, RP_FLASH_SECTOR, NULL, UINT32_MAX};
    r[2] = (range_t){ADAPTER_SLOT_B, RP_FLASH_SECTOR, NULL, UINT32_MAX};
    return 3;
}

// The patch word's offset from a slice at src offset at (UINT32_MAX: not in [at, at + n)).
static uint32_t patch_in(uint32_t patch, uint32_t at, uint32_t n) {
    return patch != UINT32_MAX && patch >= at && patch < at + n ? patch - at : UINT32_MAX;
}

// The flash is the debugger's (connect_internal_flash, flash_exit_xip): the blank check's look, or the writes.
static void prepared(rescue_run_t *s) {
    s->rp->prepared = true;
    if (!s->installing) {
        flash_done_calls(s, P_BLANK);   // reads at RP_XIP_RAW: the flash as it is
        return;
    }
    pct(s, 5);
    enter(s, P_ERASE);
}

bool adapter_rescue_needed(bool t_any, bool t_start0, bool t_whole, bool a_image, bool b_image) {
    if (!t_any) return true;                  // no table: never installed, or an install cut before its table
    if (t_start0 && !t_whole) return true;    // a table cut short (its write cut)
    if (t_start0) return !a_image && !b_image;   // a whole table: an image in a slot is a working install
    return false;   // something else at flash 0 (an unpartitioned image, or unknown): never overwritten by itself
}

static void step_blank(rescue_run_t *s) {
    range_t r[3];
    const int n = blank_ranges(r);
    uint32_t w[64];   // (256 bytes: RESCUE_SLICE in four reads)
    for (uint32_t done = 0; done < RESCUE_SLICE && s->range < n;) {
        if (rp_read(s->rp, RP_XIP_RAW + r[s->range].off + s->pos, w, 64)) { fail_why(s, "the flash read failed"); return; }
        for (int k = 0; k < 64; k++) {
            if (w[k] == 0xFFFFFFFFu) continue;
            s->look[s->range].any = true;
            if (w[k] == ADAPTER_BLOCK_START) {
                if (s->pos == 0 && k == 0) s->look[s->range].start0 = true;
                s->look[s->range].start = true;
            } else if (w[k] == ADAPTER_BLOCK_END && s->look[s->range].start) {
                s->look[s->range].end = true;
            }
        }
        done += sizeof w;
        s->pos += sizeof w;
        if (s->pos >= r[s->range].len) { s->range++; s->pos = 0; }
    }
    if (s->range < n) return;
    const bool needed = adapter_rescue_needed(s->look[0].any, s->look[0].start0, s->look[0].end,
                                              s->look[1].start && s->look[1].end, s->look[2].start && s->look[2].end);
    if (s->mode == RESCUE_BLANK) { s->blank = needed; over(s, NULL); return; }
    if (!needed) { over(s, RESCUE_ERR_NOT_BLANK); return; }
    // AUTO: blank. The install, from the flash's setup again (as a rescue job does).
    s->installing = true;
    s->phase = P_REGS;
}

static void step_erase(rescue_run_t *s) {
    range_t r[3];
    const int n = erase_ranges(s, r);
    if (s->range >= n) {
        pct(s, 20);
        enter(s, P_LOAD);
        return;
    }
    const uint32_t off = r[s->range].off + s->pos;
    uint32_t k = RP_ERASE_CHUNK - off % RP_ERASE_CHUNK;   // aligned chunks after the first
    if (k > r[s->range].len - s->pos) k = r[s->range].len - s->pos;
    if (off + k > ADAPTER_PROTECT) { over(s, "the layout reaches the store"); return; }   // (never: plan_check)
    s->pos += k;
    if (s->pos >= r[s->range].len) { s->range++; s->pos = 0; }
    // the ROM mixes 4 KB 20h and 64 KB D8h erases
    begin_run(s, rp_call_begin(s->rp, s->rp->f_re, off, k, 65536u, 0xD8u), P_ERASE, "flash_range_erase failed");
}

// A chunk of the range (RP_BOUNCE_BYTES at most) into the page buffer, RESCUE_SLICE bytes a step, then its tail padded
// with 0xFF to a page, then flash_range_program; the next chunk after the call.
static void step_load(rescue_run_t *s) {
    range_t r[2];
    const int n = program_ranges(s, r);
    if (s->range >= n) {
        flash_done_calls(s, P_VERIFY);
        return;
    }
    const range_t *g = &r[s->range];
    const uint32_t k = g->len - s->pos < RP_BOUNCE_BYTES ? g->len - s->pos : RP_BOUNCE_BYTES;
    const uint32_t whole = k & ~3u;
    const uint32_t padded = (k + RP_FLASH_PAGE - 1u) & ~(RP_FLASH_PAGE - 1u);
    if (s->loaded < whole) {
        const uint32_t m = whole - s->loaded < RESCUE_SLICE ? whole - s->loaded : RESCUE_SLICE;
        const uint32_t at = s->pos + s->loaded;
        if (swd_mem_write_bytes(&s->rp->swd, RP_BOUNCE + s->loaded, g->src + at, m, patch_in(g->patch, at, m),
                                ADAPTER_TYPE_TBYB)) {
            fail_why(s, "flash_range_program failed");
            return;
        }
        s->loaded += m;
        return;
    }
    if (s->loaded < padded) {   // the tail: its last bytes, then 0xFF to the page's end
        uint8_t tail[RP_FLASH_PAGE];
        memset(tail, 0xFF, sizeof tail);
        memcpy(tail, g->src + s->pos + whole, k - whole);
        if (swd_mem_write_bytes(&s->rp->swd, RP_BOUNCE + whole, tail, padded - whole, UINT32_MAX, 0)) {
            fail_why(s, "flash_range_program failed");
            return;
        }
        s->loaded = padded;
        return;
    }
    const uint32_t off = g->off + s->pos;
    if (off + padded > ADAPTER_PROTECT) { over(s, "the layout reaches the store"); return; }   // (never: plan_check)
    s->pos += k;
    s->loaded = 0;
    if (s->pos >= g->len) {
        if (s->range == 0) pct(s, 70);   // slot A's image (the table's next)
        s->range++;
        s->pos = 0;
    }
    begin_run(s, rp_call_begin(s->rp, s->rp->f_rp, off, RP_BOUNCE, padded, 0), P_LOAD, "flash_range_program failed");
}

static void step_verify(rescue_run_t *s) {
    range_t r[4];
    const int n = verify_ranges(s, r);
    if (s->range == 0 && s->pos == 0) pct(s, 75);
    const range_t *g = &r[s->range];
    const uint32_t m = g->len - s->pos < RESCUE_SLICE ? g->len - s->pos : RESCUE_SLICE;
    if (rp_flash_verify(s->rp, g->off + s->pos, g->src ? g->src + s->pos : NULL, m, patch_in(g->patch, s->pos, m),
                        ADAPTER_TYPE_TBYB)) {
        fail_why(s, "the read-back failed");
        return;
    }
    s->pos += m;
    if (s->pos < g->len) return;
    s->range++;
    s->pos = 0;
    if (s->range < n) return;
    pct(s, 100);
    over(s, NULL);
}

void adapter_rescue_begin(rescue_run_t *s, rp_t *rp, const swd_io_t *io, void (*tick)(void *), uint32_t (*now_ms)(void *),
                          void *tctx, rescue_mode_t mode, const uint8_t *img, uint32_t img_len, uint32_t tbyb_word,
                          const uint8_t *pt, uint32_t pt_len, void (*progress)(void *ctx, int pct), void *ctx) {
    memset(s, 0, sizeof *s);
    s->rp = rp;
    s->io = io;
    s->tick = tick;
    s->now_ms = now_ms;
    s->tctx = tctx;
    s->mode = mode;
    s->img = img;
    s->img_len = img_len;
    s->tbyb_word = tbyb_word;
    s->pt = pt;
    s->pt_len = pt_len;
    s->progress = progress;
    s->ctx = ctx;
    s->installing = mode == RESCUE_INSTALL;
    s->phase = io ? P_ATTACH : P_HALT;
    if (mode != RESCUE_BLANK) {
        const char *bad = adapter_rescue_plan_check(img_len, pt_len);
        if (bad) { over(s, bad); return; }
        // The word to clear must be the image's IMAGE_TYPE item, and it must say TBYB (the carried update image).
        uint32_t off;
        uint16_t flags;
        if (!adapter_image_type(img, img_len, &off, &flags) || off != tbyb_word || !(flags & 0x8000u))
            over(s, "the carried adapter image is not the TBYB update build");
    }
}

bool adapter_rescue_step(rescue_run_t *s, uint32_t *wait_ms) {
    *wait_ms = 0;
    if (s->over) return true;
    s->steps++;
    rp_t *r = s->rp;
    bool done = false;
    switch (s->phase) {
    case P_ATTACH:
        if (rp_attach(r, s->io, s->tick, s->now_ms, s->tctx)) { fail_why(s, "no SWD answer from the adapter"); break; }
        s->phase = P_HALT;
        break;
    case P_HALT:
        if (r->halted) { s->phase = P_REGS; break; }
        if (rp_halt_begin(r)) { fail_why(s, "halt failed"); break; }
        s->phase = P_HALT_WAIT;
        *wait_ms = RESCUE_POLL_MS;
        break;
    case P_HALT_WAIT:
        if (rp_halt_poll(r, &done)) { fail_why(s, "halt failed"); break; }
        if (done) s->phase = P_REGS;
        else *wait_ms = RESCUE_POLL_MS;
        break;
    case P_REGS:
        if (rp_prepare_regs(r)) { fail_why(s, "flash setup failed"); break; }
        s->run_why = "the RCP init stub did not run";
        s->after = P_LOOKUP;
        s->phase = P_RUN_WAIT;
        *wait_ms = RESCUE_POLL_MS;
        break;
    case P_RUN_WAIT: {
        const swd_status_t st = rp_run_poll(r, &done);
        if (st) { fail_why(s, s->run_why); break; }
        if (!done) { *wait_ms = RESCUE_POLL_MS; break; }
        s->phase = s->after;
        break;
    }
    case P_LOOKUP:
        if (rp_lookup_next(r, &done)) { fail_why(s, "flash setup failed"); break; }
        if (!done) break;
        s->ncalls = 0;
        if (r->f_sr) add_call(s, r->f_sr, RP_STATE_RESET_CURRENT_CORE, "bootrom_state_reset failed");
        add_call(s, r->f_if, 0, "connect_internal_flash / flash_exit_xip failed");
        add_call(s, r->f_ex, 0, "connect_internal_flash / flash_exit_xip failed");
        calls(s, P_PREPARED);
        break;
    case P_CALLS:
        if (s->call_i < s->ncalls) {
            const int i = s->call_i++;
            begin_run(s, rp_call_begin(r, s->calls[i].fn, s->calls[i].a[0], s->calls[i].a[1], s->calls[i].a[2],
                                       s->calls[i].a[3]),
                      P_CALLS, s->calls[i].why);
            if (s->phase == P_RUN_WAIT) *wait_ms = RESCUE_POLL_MS;
        } else {
            enter(s, s->then);
        }
        break;
    case P_PREPARED: prepared(s); break;
    case P_BLANK: step_blank(s); break;
    case P_ERASE:
        step_erase(s);
        if (s->phase == P_RUN_WAIT) *wait_ms = RESCUE_POLL_MS;
        break;
    case P_LOAD:
        step_load(s);
        if (s->phase == P_RUN_WAIT) *wait_ms = RESCUE_POLL_MS;
        break;
    case P_VERIFY: step_verify(s); break;
    default: over(s, "the rescue lost its place"); break;
    }
    s->was_halted |= r->halted || r->halt_asked;
    return s->over;
}

// A halt asked for counts as one (review 2026-12-02 item 7): a halt poll that failed (an SWD error, its time out) may
// still have left the core halted, and a halted core never resumes: the end must reset it.
bool adapter_rescue_halted(const rescue_run_t *s) { return s->was_halted || s->rp->halted || s->rp->halt_asked; }

bool adapter_rescue_power_gone(bool (*powered)(void *ctx), void (*wait_us)(void *ctx, uint32_t us), void *ctx) {
    for (int i = 0; i < RESCUE_POWER_SAMPLES; i++) {
        if (i) wait_us(ctx, RESCUE_POWER_GAP_US);
        if (powered(ctx)) return false;
    }
    return true;
}

const char *adapter_rescue_install(rp_t *r, const uint8_t *img, uint32_t img_len, uint32_t tbyb_word,
                                   const uint8_t *pt, uint32_t pt_len, void (*progress)(void *ctx, int pct),
                                   void *ctx) {
    rescue_run_t s;
    adapter_rescue_begin(&s, r, NULL, NULL, NULL, NULL, RESCUE_INSTALL, img, img_len, tbyb_word, pt, pt_len, progress,
                         ctx);
    uint32_t wait;
    while (!adapter_rescue_step(&s, &wait)) {
        if (r->tick) r->tick(r->ctx);
    }
    return s.err;
}

const char *adapter_rescue_blank(rp_t *r, bool *blank) {
    rescue_run_t s;
    adapter_rescue_begin(&s, r, NULL, NULL, NULL, NULL, RESCUE_BLANK, NULL, 0, 0, NULL, 0, NULL, NULL);
    uint32_t wait;
    while (!adapter_rescue_step(&s, &wait)) {
        if (r->tick) r->tick(r->ctx);
    }
    *blank = s.blank;
    return s.err;
}

void rescue_gate_init(rescue_gate_t *g) { memset(g, 0, sizeof *g); }

bool rescue_gate_step(rescue_gate_t *g, bool powered, bool hello_ok, uint32_t now_ms) {
    if (!powered) {   // gone: everything starts again when it comes back
        rescue_gate_init(g);
        return false;
    }
    if (!g->powered) {
        g->powered = true;
        g->since_ms = now_ms;
    }
    if (hello_ok) g->answered = true;
    if (g->answered || g->tried) return false;
    if (now_ms - g->since_ms < ADAPTER_RESCUE_SILENT_MS) return false;
    g->tried = true;
    return true;
}
