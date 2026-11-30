#include "menu_run.h"

#include <stdio.h>
#include <string.h>
#include "crc32.h"
#include "menu_geometry.h"
#include "menu_layout.h"
#include "menu_render.h"
#include "menu_rom.h"
#include "pico/time.h"
#include "rom_bus.h"

#define P_IDX    (MENU_PARAMS / 2)
#define BUF_IDX  (MENU_BUF / 2)
#define CHAN_IDX (MENU_CHAN / 2)
#define CONFIRM_AT(r) ((uint32_t)(r)->len + 4)   // bytes: the region and its CRC

_Static_assert(sizeof(menu_run_t) + 16 <= MENU_SCRATCH_END - MENU_SCRATCH, "menu_run_t must fit the table's scratch area");
// The folder's cache after it (menu_run_lib: aligned to 4): MENU_LIB_CAP entries, 2800 x 44 bytes = 123,200 of the
// 131,072 (menu_run_t is 3,196 bytes on the adapter: 2,900 would fit; 2,800 leaves it room to grow).
_Static_assert(sizeof(menu_lib_entry_t) == 44, "a cache entry is 44 bytes");
_Static_assert(16 + sizeof(menu_run_t) + 4 + MENU_LIB_CAP * sizeof(menu_lib_entry_t) <= MENU_SCRATCH_END - MENU_SCRATCH,
               "the ROM: folder's cache must fit the table's scratch area beside menu_run_t");
_Static_assert(MENU_SCREEN + 2 * MENU_PLANES_WORDS <= MENU_BUF, "the screen must end before the backup");
_Static_assert(2 * MENU_PLANES_WORDS == MENU_SCREEN_BYTES, "screen size");
_Static_assert(MENU_PLANE1 - MENU_PLANE0 == 2 * MENU_PLANE_WORDS && MENU_PLANE1 + 2 * MENU_PLANE_WORDS <= MENU_COPPER,
               "the planes must end before the copper list");
_Static_assert(MENU_STACK - MENU_REGION == MENU_LEN, "everything the 68000 writes is in the backed-up region");
// Banner mode: the plane, the copper list, the variables and the stack inside its region; the strip on screen.
_Static_assert(BANNER_HR_PLANE == MENU_PLANE0 && BANNER_HR_PLANE == MENU_REGION, "the banner's plane is plane 0");
_Static_assert(BANNER_HR_COPPER >= BANNER_HR_PLANE + BANNER_HR_LINES * 80 && BANNER_HR_COPPER + 64 <= BANNER_HR_VARS &&
               BANNER_HR_VARS + 8 <= BANNER_HR_STACK - 0x100 && BANNER_HR_STACK - MENU_REGION == BANNER_HR_LEN,
               "everything the banner's 68000 writes is in its backed-up region");
_Static_assert(BANNER_HR_LEN % 4 == 0 && BANNER_HR_LEN <= MENU_LEN, "the restore copies longwords, into MENU_BUF");
_Static_assert(BANNER_HR_LINES == MENU_BANNER_LINES && BANNER_HR_Y1 == BANNER_HR_Y0 + BANNER_HR_LINES &&
               BANNER_HR_Y1 >= 0x80 && BANNER_HR_Y1 < 0x100, "the banner's strip, as menu_render.h draws it");
_Static_assert(2 * MENU_BANNER_WORDS <= MENU_SCREEN_BYTES, "the strip fits MENU_SCREEN");

static void put16(uint32_t off, uint16_t v) { rom_table_put(P_IDX + off / 2, v); }
static void put32(uint32_t off, uint32_t v) { put16(off, (uint16_t)(v >> 16)); put16(off + 2, (uint16_t)v); }

static uint16_t block_word(uint32_t w) { return menu_block[w - BANNER_BLOCK / 2]; }

// The clock, only to time the renders (the adapter's us timer; on the host and in the model their stand-ins).
static uint32_t clock_us(void) { return (uint32_t)time_us_64(); }

menu_run_t *menu_run_state(void) {
    uintptr_t p = ((uintptr_t)ROM_TABLE + MENU_SCRATCH + 15) & ~(uintptr_t)15;
    return (menu_run_t *)p;
}

menu_lib_entry_t *menu_run_lib(const menu_run_t *r) {
    return (menu_lib_entry_t *)(((uintptr_t)(r + 1) + 3) & ~(uintptr_t)3);
}

// The screen inside the table, as the renderer wants it (the table is plain SRAM: the cast drops volatile only).
static uint16_t *screen(void) { return (uint16_t *)(uintptr_t)ROM_TABLE + MENU_SCREEN / 2; }

// The menu's colours (MP_COL0-3) from a look: what menu.S loads into COLOR00-03 as the display goes on.
static void colours(const menu_look_t *l) {
    for (int i = 0; i < MENU_COLOURS; i++) put16(MP_COL0 + 2 * (uint32_t)i, menu_look_colour(l, i));
}

// The parameters as at a fresh start: all 0 but the region's length, the mode and the default colours (start puts
// the config's in; the program loads them only after the confirm, long after that).
static void params(int mode) {
    static const menu_look_t def;   // all zeros: the default look
    for (uint32_t i = 0; i < MP_WORDS; i++) put16(2 * i, 0);
    put16(MP_LEN, mode == MENU_MODE_BANNER ? BANNER_HR_LEN : MENU_LEN);
    put16(MP_MODE, (uint16_t)mode);
    colours(&def);
}

void menu_run_install(bool around_final, int mode) {
    for (uint32_t i = 0; i < 4; i++) rom_table_put(i, menu_head[i]);
    for (uint32_t w = BANNER_BLOCK / 2; w < (BANNER_BLOCK + BANNER_BLOCK_SIZE) / 2; w++)
        if (!around_final || !banner_in_hold(w)) rom_table_put(w, block_word(w));
    params(mode);
}

void menu_run_rearm(void) { params(MENU_MODE_BANNER); }

// The state at a program start, in mode.
static void start(menu_run_t *r, const rom_entry_t *e, int n, int mode) {
    memset(r, 0, sizeof *r);
    if (n > ROM_STORE_MAX) n = ROM_STORE_MAX;
    if (n < 0) n = 0;
    for (int i = 0; i < n; i++) r->e[i] = e[i];   // a struct copy: aligned word accesses, also from the USB RAM
    r->n = n;
    r->mode = (uint8_t)mode;
    r->len = mode == MENU_MODE_BANNER ? BANNER_HR_LEN : MENU_LEN;
    r->has_cfg = menu_config_load(&r->cfg);   // false: the defaults are in it
    r->chosen = -1;
    r->f_idx = -1;
    r->runs = 1;
    params(mode);
    colours(&r->cfg.look);   // the config's (the defaults' without one)
    // The program runs, so it isn't in a FINAL loop: its own FINAL and MAGIC go in (unless they are in already: it
    // came in around a 68000's last loop, menu_run_install(true), or the banner's 68000 left its own: menu_run_rearm).
    for (uint32_t w = BANNER_FINAL / 2; w < (BANNER_FINAL + BANNER_FINAL_SIZE) / 2; w++) rom_table_put(w, block_word(w));
    rom_table_put(BANNER_MAGIC / 2, block_word(BANNER_MAGIC / 2));
}

void menu_run_start(menu_run_t *r, const rom_entry_t *e, int n, int default_idx, int running_idx, int start_idx,
                    const topaz_t *font) {
    start(r, e, n, MENU_MODE_MENU);
    r->default_idx = default_idx;
    r->running_idx = running_idx;
    r->start_idx = start_idx;
    if ((r->has_font = font != NULL)) r->font = *font;
}

void menu_run_start_banner(menu_run_t *r, const rom_entry_t *e, int n, int current, int next, uint32_t listed,
                           uint32_t usable) {
    start(r, e, n, MENU_MODE_BANNER);
    r->running_idx = current;
    r->start_idx = next;
    r->default_idx = -1;
    menu_banner_init(&r->b, r->e, r->n, &r->cfg, listed, usable, current, next);
}

void menu_run_busy(menu_run_t *r, uint32_t us) {
    if (us > r->busy_us_max) r->busy_us_max = us;
}

static void redraw(menu_run_t *r, int first, int last) {
    uint32_t t0 = clock_us();
    if (r->mode == MENU_MODE_BANNER) menu_render_banner(&r->b, NULL, screen());
    else menu_render_full(&r->m, r->cfg.title, r->has_font ? &r->font : NULL, screen());
    uint32_t dt = clock_us() - t0;
    if (dt > r->render_us_max) r->render_us_max = dt;
    r->seq++;
    r->redraws++;
    put16(MP_FIRST, (uint16_t)first);
    put16(MP_LAST, (uint16_t)last);
    put16(MP_SEQ, r->seq);   // after the range: the 68000 reads SEQ after the ACK, but keep the order anyway
}

// The 68000's last checksum byte is in: confirm (or not), and with a good backup draw the whole screen.
static void confirm(menu_run_t *r, uint32_t us) {
    bool ok = r->stored == r->len && r->crc == r->cpu_crc;
    if (ok && r->mode == MENU_MODE_BANNER) {
        r->b.e = r->e;   // (the model's pointers: into this state, wherever it is)
        r->b.c = &r->cfg;
        menu_banner_tick(&r->b, r->ms);   // the countdown starts now
        redraw(r, 0, BANNER_HR_LINES - 1);
    } else if (ok) {
        menu_init(&r->m, r->e, r->n, &r->cfg, r->default_idx, r->running_idx, r->start_idx);
        if (rom_role() == ROM_ROLE_16) menu_folder(&r->m, menu_run_lib(r), MENU_LIB_CAP);   // the library is 16-bit only
        menu_tick(&r->m, r->ms);   // the countdown starts now
        redraw(r, 0, MENU_SCREEN_H - 1);
    }
    put32(MP_CNT, r->stored);   // the bytes really stored: the 68000 checks it is the whole region
    put32(MP_CRC, r->crc);
    put16(MP_STATUS, ok ? MENU_ST_OK : MENU_ST_BAD);   // before the ACK: the 68000 reads it next
    r->status = ok ? MR_SHOWN : MR_BAD;
    r->t_confirm = us;
}

// The menu ends with action a on entry `chosen` (-1 for a Cancel).
static void end(menu_run_t *r, menu_action_t a, int chosen, uint32_t us) {
    r->action = (uint8_t)a;
    r->chosen = (int8_t)(a == MA_CANCEL ? -1 : chosen);
    put16(MP_TARGET, a == MA_CANCEL ? MENU_TG_CANCEL : MENU_TG_BOOT);
    put16(MP_STATUS, MENU_ST_DONE);
    r->status = MR_DONE;
    r->t_done = us;
}

// The model's answer to an event: redraw what changed, or end with an action.
static void act(menu_run_t *r, menu_action_t a, uint32_t us) {
    if (a == MA_REDRAW) {
        menu_lines_t d = menu_render_dirty(&r->prev, &r->m);
        if (d.first <= d.last) redraw(r, d.first, d.last);
    } else if (a == MA_BOOT || a == MA_SET_DEFAULT || a == MA_CANCEL) {
        end(r, a, menu_chosen(&r->m), us);
    }
}

// ---- the fetch (menu_run.h)

int menu_run_want(const menu_run_t *r, uint32_t *a, uint32_t *b) {
    *a = *b = 0;
    if (r->status != MR_SHOWN || r->mode != MENU_MODE_MENU) return MENU_WANT_NONE;
    if (r->m.fetch >= 0 && r->f_size && r->f_idx < 0 && !r->f_failed) {
        *a = r->f_crc;
        *b = r->f_size;
        return MENU_WANT_FETCH;
    }
    if (r->lp_on) {
        *a = r->lp_off;
        *b = menu_run_lib_limit(r);
        return MENU_WANT_PAGE;
    }
    return MENU_WANT_NONE;
}

void menu_run_fetch_bytes(menu_run_t *r, uint32_t bytes) {
    if (bytes > r->f_bytes || bytes == 0) r->f_ms = r->ms;   // progress (or a new start): the timeout starts over
    r->f_bytes = bytes;
}

void menu_run_fetch_failed(menu_run_t *r) { r->f_failed = true; }

// The entry at old index i, found in e[0..n) by where it is and its CRC: its new index, or -1.
static int carry(const menu_run_t *r, int i, const rom_entry_t *e, int n) {
    if (i < 0 || i >= r->n) return -1;
    for (int j = 0; j < n; j++)
        if (e[j].offset == r->e[i].offset && e[j].crc32 == r->e[i].crc32) return j;
    return -1;
}

void menu_run_fetched(menu_run_t *r, const rom_entry_t *e, int n, int idx) {
    if (n > ROM_STORE_MAX) n = ROM_STORE_MAX;
    if (idx < 0 || idx >= n) { r->f_failed = true; return; }
    // The menu's indices follow their images into the new list (Set default's star is saved at the hand-over).
    int def = carry(r, r->default_idx, e, n), run = carry(r, r->running_idx, e, n), start = carry(r, r->start_idx, e, n);
    int mdef = carry(r, r->m.default_idx, e, n), mrun = carry(r, r->m.running_idx, e, n);
    for (int i = 0; i < n; i++) r->e[i] = e[i];   // a struct copy: aligned word accesses, also from the USB RAM
    r->n = n;
    r->m.ne = (uint8_t)n;
    r->default_idx = def; r->running_idx = run; r->start_idx = start;
    r->m.default_idx = (int8_t)mdef; r->m.running_idx = (int8_t)mrun;
    r->f_idx = (int8_t)idx;
}

// Before an event: what the link reported, into the model. MA_BOOT: the image is in, the menu ends; MA_REDRAW: the
// status line changes (progress, or failed: no progress for MENU_FETCH_IDLE_MS, or a WRITE failed).
static menu_action_t fetch_step(menu_run_t *r) {
    if (r->m.fetch < 0) return MA_NONE;
    if (r->f_idx >= 0) return MA_BOOT;
    if (r->f_failed || r->ms - r->f_ms > MENU_FETCH_IDLE_MS) {
        printf("switch    menu: fetch of %08lx FAILED (%s, %lu of %lu bytes)\n", (unsigned long)r->f_crc,
               r->f_failed ? "the upload failed" : "no progress for 60 s", (unsigned long)r->f_bytes,
               (unsigned long)r->f_size);
        menu_fetch_failed(&r->m);
        // As if the fetch had never run in this event: a Return now starts a clean one (fetch_follow sees a start),
        // an Esc now is still meant for the fetch (event_byte keeps it from ending the menu).
        r->prev.fetch = r->prev.fetch_pct = -1;
        return MA_REDRAW;
    }
    if (r->f_bytes) menu_fetch_progress(&r->m, (int)((uint64_t)r->f_bytes * 100u / r->f_size));
    return r->m.fetch_pct != r->prev.fetch_pct ? MA_REDRAW : MA_NONE;
}

// After an event: the model started a fetch (want it) or dropped one (Esc, or failed: want nothing).
static void fetch_follow(menu_run_t *r) {
    if (r->m.fetch == r->prev.fetch) return;
    if (r->m.fetch >= 0) {
        const menu_lib_entry_t *it = &menu_run_lib(r)[r->m.fetch];
        r->f_crc = it->crc;
        r->f_size = it->size;
        r->f_bytes = 0;
        r->f_ms = r->ms;
        r->f_idx = -1;
        r->f_failed = false;
        r->fetches++;
        printf("switch    menu: fetching %08lx (%lu bytes) over Wi-Fi\n", (unsigned long)it->crc, (unsigned long)it->size);
    } else {
        if (!r->m.fetch_failed)
            printf("switch    menu: fetch of %08lx cancelled (%lu of %lu bytes)\n", (unsigned long)r->f_crc,
                   (unsigned long)r->f_bytes, (unsigned long)r->f_size);
        r->f_crc = r->f_size = r->f_bytes = 0;
    }
}

// ---- the ROM: folder's pages (menu_run.h)

uint32_t menu_run_lib_limit(const menu_run_t *r) {
    uint32_t room = MENU_LIB_CAP - r->l_n;
    return room < MENU_LIB_PAGE ? room : MENU_LIB_PAGE;
}

bool menu_run_lib_waits(const menu_run_t *r, uint32_t off) {
    return r->status == MR_SHOWN && r->mode == MENU_MODE_MENU && r->lp_on && r->lp_off == off;
}

void menu_run_lib_put(menu_run_t *r, uint32_t crc, uint32_t size, const char *name, int len) {
    rom_entry_t probe = {.size = size};
    if (!rom_entry_servable(&probe)) { r->l_skipped++; return; }   // as the board's own rows: only what it can serve
    if (r->l_n >= MENU_LIB_CAP) return;
    menu_lib_entry_t *l = &menu_run_lib(r)[r->l_n++];
    l->crc = crc;
    l->size = size;
    if (len < 0) len = 0;
    if (len > MENU_LIB_NAME_MAX) len = MENU_LIB_NAME_MAX;
    for (int i = 0; i < len; i++) l->name[i] = name[i];
    l->name[len] = 0;
}

void menu_run_lib_end(menu_run_t *r, uint32_t total, uint32_t n) {
    r->l_next = r->lp_off + n;
    // An empty page short of the total: the library has shrunk; it ends here (no asking for the same offset forever).
    r->l_total = n == 0 && r->l_next < total ? r->l_next : total;
    r->l_known = true;
    r->lp_on = false;
    r->pages++;
}

static bool lib_more(const menu_run_t *r) { return !r->l_known || r->l_next < r->l_total; }

// Before an event: the pages that came in, into the model; a request out too long fails ("Couldn't load ROM:").
// MA_REDRAW if the folder's rows change.
static menu_action_t lib_step(menu_run_t *r) {
    if (!r->m.lib) return MA_NONE;
    if (r->lp_on && r->m.fetch >= 0) r->lp_ms = r->ms;   // a fetch has the want: the request waits, its clock too
    bool failed = false;
    if (r->lp_on && r->ms - r->lp_ms > MENU_FETCH_IDLE_MS) {
        printf("switch    menu: ROM: page at %lu not answered in 60 s\n", (unsigned long)r->lp_off);
        r->lp_on = false;
        menu_lib_failed(&r->m);
        failed = true;
    }
    bool more = lib_more(r);
    int total = r->l_known ? (int)(r->l_total > 0xffffu ? 0xffffu : r->l_total) : 0;
    if (r->l_n == r->m.lib_n && more == r->m.lib_more && total == r->m.lib_total && !failed) return MA_NONE;
    menu_lib_total(&r->m, total);
    menu_lib_update(&r->m, r->l_n, more);
    return MA_REDRAW;
}

// After an event: a page wanted (in the folder, the highlight near the last loaded entry, more to come, none out)?
static void lib_follow(menu_run_t *r) {
    const menu_t *m = &r->m;
    if (r->status != MR_SHOWN || !m->lib || !m->in_folder || m->lib_failed || m->fetch >= 0 || r->lp_on) return;
    if (!lib_more(r) || r->l_n >= MENU_LIB_CAP || (int)r->l_n - (int)m->hl > MENU_LIB_NEAR) return;
    r->lp_on = true;
    r->lp_off = r->l_next;
    r->lp_ms = r->ms;
}

static uint8_t ev_len(uint8_t op) { return op == MENU_EV_KEY ? 1 : op == MENU_EV_MOUSE ? 3 : 0; }

// Banner mode: an event's last byte is in. The countdown first (on the adapter's clock: whatever the event, the time
// has passed), then the key or the right button; a left button does nothing (the banner has no pointer).
static void banner_event(menu_run_t *r, uint8_t op, uint32_t us) {
    menu_action_t a = menu_banner_tick(&r->b, r->ms), k = MA_NONE;
    if (op == MENU_EV_KEY) {
        r->keys++;
        k = menu_banner_key(&r->b, r->ev_arg[0]);
    } else if (op == MENU_EV_MOUSE) {
        if (r->ev_arg[0] & MENU_M_RIGHT) { r->clicks++; k = menu_banner_right(&r->b); }
    } else {
        r->ticks++;
    }
    if (k != MA_NONE) a = k;   // a key in the same event as the countdown's end: the key's (it restarted it)
    if (a == MA_REDRAW) redraw(r, 0, BANNER_HR_LINES - 1);
    else if (a == MA_BOOT || a == MA_MENU) end(r, a, r->b.next, us);
}

// An event's byte. The event is acted on with its last byte (before the ACK).
static void event_byte(menu_run_t *r, uint8_t b, uint32_t us) {
    if (r->ev == 0) {
        if (b != MENU_EV_KEY && b != MENU_EV_MOUSE && b != MENU_EV_TICK) return;   // unknown: skipped
        r->ev = b;
        r->ev_got = 0;
    } else {
        r->ev_arg[r->ev_got++] = b;
    }
    if (r->ev_got < ev_len(r->ev)) return;
    uint8_t op = r->ev;
    r->ev = 0;
    if (r->mode == MENU_MODE_BANNER) { banner_event(r, op, us); return; }
    r->prev = r->m;
    // The fetch's news first (the image in: the menu ends, booting it), then the countdown, on the adapter's clock:
    // whatever the event, the time has passed.
    menu_action_t f = fetch_step(r);
    if (f == MA_BOOT) {
        printf("switch    menu: fetched %08lx: entry %d, booting it %s\n", (unsigned long)r->f_crc, r->f_idx,
               r->m.fetch_keep ? "(kept on the board)" : "once");
        end(r, MA_BOOT, r->f_idx, us);
        return;
    }
    bool just_failed = f == MA_REDRAW && r->m.fetch < 0;   // the fetch failed at this event (fetch_step)
    if (lib_step(r) == MA_REDRAW) f = MA_REDRAW;
    menu_action_t a = menu_tick(&r->m, r->ms);
    if (a == MA_BOOT) { act(r, a, us); return; }
    menu_action_t b2 = MA_NONE;
    uint16_t x = (uint16_t)((r->ev_arg[0] & 3) << 8 | r->ev_arg[1]), y = r->ev_arg[2];
    // Esc / Cancel in the event a fetch failed was meant for the fetch: it is gone already; nothing else happens
    // (the folder stays, the menu stays).
    bool for_fetch = just_failed && ((op == MENU_EV_KEY && r->ev_arg[0] == 0x45) ||
                                     (op == MENU_EV_MOUSE && (r->ev_arg[0] & MENU_M_LEFT) &&
                                      MENU_IN(x, y, MENU_BTN_X, MENU_BTN_CANCEL_Y, MENU_BTN_W, MENU_BTN_H)));
    if (op == MENU_EV_KEY) {
        r->keys++;
        if (!for_fetch) b2 = menu_key(&r->m, r->ev_arg[0]);
    } else if (op == MENU_EV_MOUSE) {
        if (r->ev_arg[0] & MENU_M_LEFT) {
            r->clicks++;
            if (!for_fetch) b2 = menu_click(&r->m, x, y, r->ms);
        }
    } else {
        r->ticks++;
    }
    act(r, b2 != MA_NONE ? b2 : a != MA_NONE ? a : f, us);
    fetch_follow(r);
    lib_follow(r);
}

// A control byte (R, P, F: the restore) after the confirm. While the menu shows it means the 68000 took the way out
// on its own (it lost the adapter, or saw a chip reset), perhaps in the middle of an event: that event is dropped and
// the menu ends as a Cancel, so half an event can never turn into another action.
static void control(menu_run_t *r, uint8_t b, uint32_t us) {
    if (r->status == MR_SHOWN) {
        r->ev = 0;
        r->lost = true;
        act(r, MA_CANCEL, us);
    }
    if (b == MENU_RES_PASS || b == MENU_RES_FAIL) r->result = (char)b;
}

void menu_run_read(menu_run_t *r, uint32_t idx, uint32_t us) {
    if (idx < CHAN_IDX || idx >= CHAN_IDX + MENU_CHAN_WORDS) return;
    uint32_t off = idx - CHAN_IDX, b = off & 0xff, n = r->bytes;
    bool ctrl = (off & MENU_CHAN_CTRL) != 0;
    // The other parity: the byte before, seen again. Nothing is taken after a BAD backup or a reset before the
    // confirm, and a control byte only after the confirm (the 68000 never sends one before).
    if (((off >> 8) & 1) != (n & 1) || r->status == MR_BAD || r->status == MR_LEFT || (ctrl && n < CONFIRM_AT(r))) {
        r->dups++;
        return;
    }
    if (n == 0) { r->t_start = us; r->last_us = us; }
    r->ms += (us - r->last_us) / 1000;   // whole ms only: the rest carries into the next step
    r->last_us += (us - r->last_us) / 1000 * 1000;
    if (ctrl) {
        control(r, (uint8_t)b, us);
    } else if (n < r->len) {
        uint8_t c = (uint8_t)b;
        r->crc = crc32_update(r->crc, &c, 1);
        if (!(n & 1)) {
            r->hold = (uint16_t)(b << 8);
        } else {
            rom_table_put(BUF_IDX + n / 2, (uint16_t)(r->hold | b));
            r->stored += 2;
        }
    } else if (n < CONFIRM_AT(r)) {
        r->cpu_crc = r->cpu_crc << 8 | b;
        if (n == CONFIRM_AT(r) - 1) confirm(r, us);
    } else if (r->status == MR_SHOWN) {
        event_byte(r, (uint8_t)b, us);
    }   // (a data byte after DONE: none is sent; ignored)
    r->bytes = n + 1;
    r->t_last = us;
    put16(MP_ACK, (uint16_t)r->bytes);
    if (r->bytes == r->len / 2u && r->mode == MENU_MODE_MENU) printf("switch    menu: backup half way\n");
    else if (r->bytes == CONFIRM_AT(r))
        printf("switch    %s: %s\n", r->mode == MENU_MODE_BANNER ? "banner" : "menu",
               r->status == MR_SHOWN ? "backup confirmed, screen drawn" : "backup CRC MISMATCH: not confirmed, RAM untouched");
}

// Confirmed: RAM may hold the screen. The program restores (from the copy it still finds here) before anything else:
// a Cancel, unless an action had been chosen already.
static void to_restore(menu_run_t *r) {
    if (r->status == MR_SHOWN) { r->action = MA_CANCEL; r->chosen = -1; }
    r->status = MR_DONE;
    r->ev = 0;
    r->result = 0;
    put16(MP_TARGET, r->action == MA_CANCEL ? MENU_TG_CANCEL : MENU_TG_BOOT);
    put16(MP_STATUS, MENU_ST_RESTORE);
    put16(MP_ACK, (uint16_t)r->bytes);
}

bool menu_run_restore_again(menu_run_t *r) {
    if (r->retries >= MENU_RESTORE_TRIES || (r->status != MR_DONE && r->status != MR_SHOWN)) return false;
    r->retries++;
    r->runs++;
    to_restore(r);
    return true;
}

bool menu_run_stalled(menu_run_t *r) {
    if (r->status != MR_SHOWN && r->status != MR_DONE) return false;
    if (!r->stalled) to_restore(r);   // (once: a restore already under way keeps its result)
    r->stalled = true;
    return true;
}

void menu_run_reset(menu_run_t *r) {
    r->runs++;
    if (r->status == MR_SHOWN || r->status == MR_DONE) {
        to_restore(r);   // started again, the program restores from the copy it still finds here
    } else {
        // Not confirmed (backing up, or BAD): RAM was never written. Started again, the program leaves: a Cancel.
        r->status = MR_LEFT;
        put16(MP_STATUS, MENU_ST_LEAVE);
    }
}

menu_action_t menu_run_banner_outcome(const menu_run_t *r, int *idx) {
    *idx = -1;
    if (r->mode != MENU_MODE_BANNER || r->cancel || r->status != MR_DONE || r->chosen < 0 ||
        (r->action != MA_BOOT && r->action != MA_MENU))
        return MA_CANCEL;
    *idx = r->chosen;
    return (menu_action_t)r->action;
}

menu_action_t menu_run_outcome(const menu_run_t *r, int *chosen) {
    *chosen = -1;
    if (r->status != MR_DONE || r->action == MA_CANCEL || r->chosen < 0) return MA_CANCEL;
    *chosen = r->chosen;
    return (menu_action_t)r->action;
}

int menu_run_keep(const menu_run_t *r) {
    return r->mode == MENU_MODE_MENU && r->status == MR_DONE && r->action == MA_BOOT && r->m.fetch_keep && r->f_idx >= 0 && r->chosen == r->f_idx
               ? r->f_idx : -1;
}

int menu_run_new_default(const menu_run_t *r) {
    if (r->mode != MENU_MODE_MENU || !r->t_confirm || r->m.default_idx < 0 || r->m.default_idx == r->default_idx) return -1;   // (m: from the confirm)
    return r->m.default_idx;
}

void menu_run_log(const menu_run_t *r) {
    static const char *const names[] = {"none", "redraw", "boot", "set default", "cancel", "boot menu"};
    const char *who = r->mode == MENU_MODE_BANNER ? "banner" : "menu";
    printf("switch    %s: %lu of %u bytes, crc %08lx (68000 %08lx), %s\n", who, (unsigned long)r->stored, r->len,
           (unsigned long)r->crc, (unsigned long)r->cpu_crc,
           r->status == MR_BAD ? "MISMATCH: not confirmed, RAM untouched"
           : r->status == MR_LEFT ? "not confirmed, a reset: left, RAM untouched"
           : r->status == MR_RECEIVING ? "NOT CONFIRMED (channel gave up, or a chip reset), RAM untouched" : "confirmed");
    if (r->t_confirm)
        printf("switch    %s: backup %lu ms; %lu keys, %lu clicks, %lu ticks, %lu redraws; shown %lu ms\n", who,
               (unsigned long)((r->t_confirm - r->t_start) / 1000), (unsigned long)r->keys, (unsigned long)r->clicks,
               (unsigned long)r->ticks, (unsigned long)r->redraws,
               (unsigned long)(((r->t_done ? r->t_done : r->t_last) - r->t_confirm) / 1000));
    printf("switch    %s: longest render %lu us, longest time off the bus (LED, link) %lu us\n", who,
           (unsigned long)r->render_us_max, (unsigned long)r->busy_us_max);
    if (r->fetches && r->f_size)   // the last one arrived, failed or still running: how far it got
        printf("switch    menu: %lu fetch%s, the last %s (%lu of %lu bytes)\n", (unsigned long)r->fetches,
               r->fetches == 1 ? "" : "es", r->f_idx >= 0 ? "arrived" : r->m.fetch_failed ? "failed" : "dropped",
               (unsigned long)r->f_bytes, (unsigned long)r->f_size);
    else if (r->fetches)           // cancelled: its line said how far it got
        printf("switch    menu: %lu fetch%s, the last cancelled\n", (unsigned long)r->fetches, r->fetches == 1 ? "" : "es");
    if (r->pages || r->lp_on)
        printf("switch    menu: ROM: %lu page%s, %u entries cached (%lu skipped), library %lu%s\n", (unsigned long)r->pages,
               r->pages == 1 ? "" : "s", r->l_n, (unsigned long)r->l_skipped, (unsigned long)r->l_total,
               r->lp_on ? ", a request out" : "");
    if (r->status == MR_DONE)
        printf("switch    %s: %s%s%s%s, restore %s, %u run%s\n", who, names[r->action < 6 ? r->action : 0],
               r->chosen >= 0 ? " (entry chosen)" : "", r->lost ? " (the 68000 took the way out: lost or a chip reset)" : "",
               r->stalled ? " (after a stall: no progress for 15 s)" : "",
               r->result == MENU_RES_PASS ? "PASS" : r->result == MENU_RES_FAIL ? "FAIL" : "not reported", r->runs,
               r->runs == 1 ? "" : "s (a reset while it ran)");
}
