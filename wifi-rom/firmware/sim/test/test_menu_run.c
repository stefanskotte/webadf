// The boot menu's adapter side (menu_run.c, wired into romswitch.c), with a C model of banner/menu.S as the 68000:
// the backup over the channel, the confirm, input events and redraws, the restore and the hand-over through
// romswitch's FINAL/MAGIC path, against a store with three images. Also: the way in from the banner (Help, the right
// button), resets and chip resets at each phase, and the link (link.c) answering while the menu shows.
// Run: make -C wifi-rom/firmware/sim/test
#include <stdlib.h>
#include <string.h>
#include "banner_layout.h"
#include "banner_rom.h"
#include "crc32.h"
#include "harness.h"
#include "link.h"
#include "linkstub/link_stub.h"
#include "menu_config.h"
#include "menu_geometry.h"
#include "menu_layout.h"
#include "menu_render.h"
#include "menu_rom.h"
#include "menu_run.h"
#include "rom_bus.h"
#include "romswitch.h"

static uint16_t table[ROM_TABLE_WORDS];
uint16_t *wifirom_sim_table = table;
int wifirom_sim_role_cache = -1;   // rom_store.c built with WIFIROM_SIM

// The bus and the clock romswitch.c sees (the model's stand-ins: wifirom_sim.c).
static uint64_t now_us;
static uint32_t reads, last_idx;
uint64_t time_us_64(void) { return now_us; }
uint32_t wifirom_sim_fine_us(void) { return (uint32_t)now_us; }
void wifirom_sim_menu_event(int ev) { (void)ev; }
uint32_t rom_bus_reads(void) { return reads; }
uint32_t rom_bus_last_word_index(void) { return last_idx; }
uint32_t rom_bus_late(void) { return 0; }

#define P_IDX      (MENU_PARAMS / 2)
#define CHAN_IDX   (MENU_CHAN / 2)
#define BUF_IDX    (MENU_BUF / 2)
#define SCREEN_IDX (MENU_SCREEN / 2)
#define MAGIC_IDX  (BANNER_MAGIC / 2)
#define KEYS_IDX   (BANNER_KEYS / 2)
#define POLLS      2000   // the 68000's ACK polls per byte (MENU_POLLS on the real one: fewer here, same logic)

static romswitch_t sw;
static uint8_t ram[MENU_LEN], orig[MENU_LEN];   // the region, as chip RAM
static unsigned miss_pct;   // the adapter's sampling misses this share of reads
static bool twice;          // ... or sees every read twice
static bool dead;           // ... or never answers
static uint32_t ram_writes_unconfirmed;   // the 68000 model's RAM writes before a confirm (must stay 0)

// CIA-A as the 68000 sees it: DDRA (3 once the program has cleared OVL; a chip reset clears it) and OVL. With OVL on,
// chip RAM reads return ROM (here: the table at the same offset) and writes are lost, as WinUAE has it.
static uint8_t ddra;
static bool ovl;
static void chip_reset(void) { ddra = 0; ovl = true; }
static void ovl_off(void) { ddra = 3; ovl = false; }
static uint8_t rd(uint32_t a) {
    if (!ovl) return ram[a];
    uint16_t w = table[(MENU_REGION + a) / 2];
    return (uint8_t)(a & 1 ? w : w >> 8);
}
static void wr(uint32_t a, uint8_t v) { if (!ovl) ram[a] = v; }
// Faults to inject, by position: a chip reset before backup byte k / before restoring word k; a reset (the 68000
// stops, 'X') before restoring word k. -1: none. One-shot.
static int chipreset_backup_at = -1, chipreset_restore_at = -1, reset_restore_at = -1;

// The adapter's menu state lives in the table, which the hand-over fills with the image: the tests look at a copy
// taken just before (snapshot), with the screen as it was.
static menu_run_t snap;
static uint16_t snap_screen[MENU_PLANES_WORDS];
static void snapshot(void) {
    snap = *menu_run_state();
    snap.m.e = snap.prev.e = snap.e;   // the model's pointers into the copy
    snap.m.c = snap.prev.c = &snap.cfg;
    memcpy(snap_screen, table + SCREEN_IDX, sizeof snap_screen);
}

static uint16_t P(uint32_t off) { return table[P_IDX + off / 2]; }
static uint32_t P32(uint32_t off) { return (uint32_t)P(off) << 16 | P(off + 2); }

static void bus(uint32_t idx) {
    now_us += 2;
    reads++;
    last_idx = idx;
    if (dead || (unsigned)(rand() % 100) < miss_pct) return;
    romswitch_read(&sw, idx);
    if (twice) romswitch_read(&sw, idx);
}

// ---- the 68000 (menu.S)

typedef struct {
    uint32_t n;      // bytes sent (d5)
    uint32_t crc;    // the region's CRC-32 (d6)
    uint16_t seq;    // V_SEQ
    bool confirmed;
} cpu_t;

// send (sendc: a control byte): true when acked, false on a timeout.
static bool send_any(cpu_t *c, uint8_t b, bool ctrl) {
    uint32_t idx = CHAN_IDX + ((ctrl ? MENU_CHAN_CTRL : 0) | (c->n & 1) << 8 | b);
    c->n++;
    for (int t = 0; t < POLLS; t++) {
        bus(idx);
        if (P(MP_ACK) == (uint16_t)c->n) return true;
    }
    return false;
}
static bool send(cpu_t *c, uint8_t b) { return send_any(c, b, false); }
static bool sendc(cpu_t *c, uint8_t b) { return send_any(c, b, true); }

static int copied_first, copied_last;   // the last redraw's lines, as the 68000 copied them

// copy: MP_FIRST..MP_LAST of both planes into RAM, when MP_SEQ moved. Returns the lines copied.
static int copy(cpu_t *c) {
    if (P(MP_SEQ) == c->seq) return 0;
    c->seq = P(MP_SEQ);
    int first = P(MP_FIRST), last = P(MP_LAST);
    if (last > 199) last = 199;
    if (first > last) return 0;
    copied_first = first;
    copied_last = last;
    for (int pl = 0; pl < 2; pl++)
        for (int y = first; y <= last; y++)
            for (int i = 0; i < MENU_LINE_WORDS; i++) {
                uint16_t w = table[SCREEN_IDX + pl * MENU_PLANE_WORDS + y * MENU_LINE_WORDS + i];
                uint32_t a = (uint32_t)(pl * (MENU_PLANE1 - MENU_PLANE0) + y * 80 + i * 2);
                wr(a, (uint8_t)(w >> 8));
                wr(a + 1, (uint8_t)w);
            }
    return last - first + 1;
}

// The 68000's planes in RAM are the adapter's screen, word for word.
static bool planes_synced(void) {
    for (uint32_t i = 0; i < MENU_PLANES_WORDS; i++) {
        uint32_t a = (i < MENU_PLANE_WORDS ? 0 : MENU_PLANE1 - MENU_PLANE0) + 2 * (i % MENU_PLANE_WORDS);
        if ((uint16_t)(ram[a] << 8 | ram[a + 1]) != table[SCREEN_IDX + i]) return false;
    }
    return true;
}

// 'K' code, 'M' x y (left button), 'T' (ticks), 'X' a reset now, 'C' a chip reset now (the 68000 runs on),
// 'Z' x y: a click whose third byte the adapter never takes (it stalls past the 68000's timeout)
typedef struct { char op; int a, b; } ev_t;
#define KEY(c) {'K', (c), 0}
#define CLICK(x, y) {'M', (x), (y)}
#define TICKS(n) {'T', (n), 0}
#define RESET {'X', 0, 0}
#define CHIPRESET {'C', 0, 0}
#define HALFCLICK(x, y) {'Z', (x), (y)}

typedef struct {
    char result;        // 'P'/'F' restored, 'H' left with RAM untouched, 'X' stopped by a reset, 'L' lost (no hand-over)
    bool synced;        // the planes matched the adapter's screen when the menu ended
    int redraws, lines; // copies of a redraw (after the first full one) and the lines they took
} run_t;

// After an event: DONE ends the menu; else copy a redraw. True when done.
static bool after(cpu_t *c, run_t *o) {
    if (P(MP_STATUS) == MENU_ST_DONE) return true;
    int n = copy(c);
    if (n) { o->redraws++; o->lines += n; }
    return false;
}

// FINAL: poll MAGIC until the adapter has put the image in, then RESET + JMP $F80002 (the image's word 1).
static bool final_loop(void) {
    for (int t = 0; t < 10 && table[MAGIC_IDX] == BANNER_MARKER; t++) bus(MAGIC_IDX);
    if (table[MAGIC_IDX] == BANNER_MARKER) return false;
    for (int t = 0; t < 10 && romswitch_banner_up(&sw); t++) bus(1);
    return true;
}

// menu.S's restore: 'R' (control), then OVL off, the copy and its CRC, again if DDRA shows a chip reset meanwhile;
// 'P'/'F' (control); FINAL. 'X': stopped by a reset (reset_restore_at).
static char restore_and_leave(cpu_t *c) {
    sendc(c, MENU_EV_RESTORE);
    uint32_t crc;
    do {
        ovl_off();
        for (uint32_t i = 0; i < MENU_LEN / 2; i++) {
            if ((int)i == reset_restore_at) { reset_restore_at = -1; return 'X'; }
            if ((int)i == chipreset_restore_at) { chipreset_restore_at = -1; chip_reset(); }
            uint16_t w = table[BUF_IDX + i];
            wr(2 * i, (uint8_t)(w >> 8));
            wr(2 * i + 1, (uint8_t)w);
        }
        crc = 0;
        for (uint32_t i = 0; i < MENU_LEN; i++) { uint8_t v = rd(i); crc = crc32_update(crc, &v, 1); }
    } while (ddra != 3);
    char res = crc == c->crc && crc == P32(MP_CRC) ? MENU_RES_PASS : MENU_RES_FAIL;
    sendc(c, (uint8_t)res);
    snapshot();
    return final_loop() ? res : 'L';
}

// menu.S from its entry, then the events, then (if they didn't end it) ticks until the countdown does.
static run_t run(const ev_t *ev, int nev) {
    run_t o = {0};
    cpu_t c = {0};
    ovl_off();   // the entry clears OVL (the RESET that brought it here turned it on)
    if (P(MP_STATUS) == MENU_ST_LEAVE) {   // started again by a reset before the confirm: leave, RAM untouched
        snapshot();
        o.result = final_loop() ? 'H' : 'L';
        return o;
    }
    // started again by a reset after the confirm (RESTORE), or by one the adapter didn't see (MP_ACK not 0) with the
    // backup confirmed: restore only. Unseen, not confirmed: leave.
    if (P(MP_STATUS) == MENU_ST_RESTORE ||
        (P(MP_ACK) && (P(MP_STATUS) == MENU_ST_OK || P(MP_STATUS) == MENU_ST_DONE))) {
        c.crc = P32(MP_CRC);
        c.n = P(MP_ACK);
        o.result = restore_and_leave(&c);
        return o;
    }
    if (P(MP_ACK)) {
        snapshot();
        o.result = final_loop() ? 'H' : 'L';
        return o;
    }
    uint32_t crc = 0;
    for (uint32_t i = 0; i < MENU_LEN; i++) {
        if ((int)i == chipreset_backup_at) { chipreset_backup_at = -1; chip_reset(); }
        uint8_t v = rd(i);
        crc = crc32_update(crc, &v, 1);
        if (!send(&c, v)) { o.result = 'H'; goto untouched; }
    }
    c.crc = crc;
    if (ddra != 3) { o.result = 'H'; goto untouched; }   // a chip reset during the backup: it may hold ROM bytes
    for (int i = 3; i >= 0; i--)
        if (!send(&c, (uint8_t)(c.crc >> (8 * i)))) { o.result = 'H'; goto untouched; }
    if (P(MP_STATUS) != MENU_ST_OK || P32(MP_CNT) != MENU_LEN || P32(MP_CRC) != c.crc) { o.result = 'H'; goto untouched; }
    c.confirmed = true;
    for (uint32_t a = MENU_COPPER - MENU_REGION; a < MENU_STACK - MENU_REGION; a++) wr(a, 0xee);   // copper, sprite, vars, stack
    copy(&c);   // the whole screen
    bool done = false, lost = false;
    for (int i = 0; i < nev && !done && !lost; i++) {
        bool ok = true;
        if (ev[i].op == 'X') { o.result = 'X'; return o; }
        if (ev[i].op == 'C') { chip_reset(); lost = true; break; }   // the loop's next frame sees DDRA cleared
        if (ev[i].op == 'Z') {
            ok = send(&c, MENU_EV_MOUSE) && send(&c, (uint8_t)(MENU_M_LEFT | ev[i].a >> 8));
            dead = true;
            ok = ok && send(&c, (uint8_t)ev[i].a);   // never taken: a timeout
            dead = false;
            if (!ok) { lost = true; break; }
            continue;
        }
        if (ev[i].op == 'K') {
            ok = send(&c, MENU_EV_KEY) && send(&c, (uint8_t)ev[i].a);
            done = after(&c, &o);
        } else if (ev[i].op == 'M') {
            ok = send(&c, MENU_EV_MOUSE) && send(&c, (uint8_t)(MENU_M_LEFT | ev[i].a >> 8)) && send(&c, (uint8_t)ev[i].a) &&
                 send(&c, (uint8_t)ev[i].b);
            done = after(&c, &o);
        } else {
            for (int t = 0; t < ev[i].a && !done && ok; t++) {
                now_us += MENU_TICK_FRAMES * 20000;   // 8 PAL frames
                ok = send(&c, MENU_EV_TICK);
                done = after(&c, &o);
            }
        }
        if (!ok) lost = true;   // lost: restore and leave
    }
    for (int t = 0; t < 1000 && !done && !lost; t++) {   // nothing left to press: the countdown (if any) ends it
        now_us += MENU_TICK_FRAMES * 20000;
        if (!send(&c, MENU_EV_TICK)) { lost = true; break; }
        done = after(&c, &o);
    }
    o.synced = planes_synced();
    if (lost) c.n = (c.n & ~0xffffu) | P(MP_ACK);   // lost: go on from the adapter's count (menu.S's lost:)
    o.result = restore_and_leave(&c);
    return o;
untouched:
    if (!c.confirmed && memcmp(ram, orig, MENU_LEN)) ram_writes_unconfirmed++;
    snapshot();
    final_loop();
    return o;
}

// ---- the rig

static uint8_t img[3][K256];

// Three images in the store, entry 0 the default and running. countdown: a config with that countdown (-1: none
// stored). The region in RAM pseudo-random from the seed.
static void setup(unsigned seed, int countdown) {
    host_reset_flash();
    memset(table, 0x5a, sizeof table);
    now_us = 1000000;
    miss_pct = 0;
    twice = dead = false;
    ovl_off();
    chipreset_backup_at = chipreset_restore_at = reset_restore_at = -1;
    static const uint16_t ver[3][2] = {{40, 63}, {34, 5}, {37, 175}};
    for (int i = 0; i < 3; i++) {
        make_payload(img[i], K256, ver[i][0], ver[i][1], seed + i);
        CHECK(host_add_image(img[i], K256) != HOST_ADD_FAIL);
    }
    if (countdown >= 0) {
        menu_config_t c;
        menu_config_defaults(&c);
        c.countdown = (uint8_t)countdown;
        uint8_t blob[MENU_BUF_SIZE];
        uint32_t len = menu_config_build(&c, blob, sizeof blob);
        CHECK(len && menu_config_save(blob, len));
    }
    CHECK(romswitch_init(&sw));
    CHECK(romswitch_load(&sw, sw.current));
    CHECK(sw.count == 3 && sw.current == 0 && rom_store_selected(sw.entries, sw.count) == 0);
    romswitch_poll(&sw);   // started: the bus reads, no reset seen yet
    srand(seed);
    for (uint32_t i = 0; i < MENU_LEN; i++) orig[i] = ram[i] = (uint8_t)rand();
    ram_writes_unconfirmed = 0;
}

// As setup, then the menu opened by a link RESTART (the running image highlighted), its program started.
static void open_menu(unsigned seed, int countdown) {
    setup(seed, countdown);
    CHECK(romswitch_menu(&sw, false, sw.current));
    bus(BANNER_BLOCK / 2);   // the catch's JMP lands on the program's entry: it runs
}

// ---- the banner (banner.S): opened by a link RESTART 0xfc (showing entry 1, the next after the running one)

static void open_banner(unsigned seed) {
    setup(seed, -1);
    CHECK(romswitch_trap(&sw, -1, true));
    bus(BANNER_BLOCK / 2);   // the trap's JMP lands on the banner's entry: it shows
    CHECK(sw.phase == ROMSWITCH_SHOWING && sw.next == 1);
}

// A key (or BANNER_KEY_RMB) on the banner: its key word read BANNER_KEY_READS times, or BANNER_MENU_READS times for
// the menu's. The adapter misses reads [miss_from, miss_from + miss_n) (away from the bus: a link frame).
static void banner_key_missing(uint8_t code, int miss_from, int miss_n) {
    int n = code == BANNER_KEY_HELP || code == BANNER_KEY_RMB ? BANNER_MENU_READS : BANNER_KEY_READS;
    for (int i = 0; i < n; i++) {
        bool away = i >= miss_from && i < miss_from + miss_n;
        dead = away;
        bus(KEYS_IDX + code);
    }
    dead = false;
}
static void banner_key(uint8_t code) { banner_key_missing(code, 0, 0); }

// The banner's last loop: it polls MAGIC until the adapter releases it, then RESET + JMP $F80002 (word 1) and on.
static void banner_final(void) {
    for (int t = 0; t < 10 && table[MAGIC_IDX] == BANNER_MARKER; t++) bus(MAGIC_IDX);
    CHECK(table[MAGIC_IDX] != BANNER_MARKER);
    bus(1); bus(2); bus(3);
}

// The table holds image i again (the hand-over), and romswitch is back to idle with it.
static bool serving(int i) {
    for (uint32_t w = 0; w < ROM_TABLE_WORDS; w++)
        if (table[w] != rom_entry_word(&sw.entries[i], w)) return false;
    return sw.current == i && !romswitch_banner_up(&sw);
}

// ---- tests

static void t_install(void) {
    open_menu(1, -1);
    for (int i = 0; i < 4; i++) CHECK(table[i] == menu_head[i]);
    CHECK(table[MAGIC_IDX] == BANNER_MARKER);   // hand_over relies on the banner's MAGIC and FINAL
    CHECK(P(MP_ACK) == 0 && P(MP_STATUS) == 0 && P(MP_SEQ) == 0);
    menu_run_t *r = menu_run_state();
    CHECK(((uintptr_t)r & 15) == 0 && (uint8_t *)r >= (uint8_t *)table + MENU_SCRATCH &&
          (uint8_t *)(r + 1) <= (uint8_t *)table + MENU_SCRATCH_END);
    CHECK(r->n == 3 && r->running_idx == 0 && r->default_idx == 0 && r->start_idx == 0 && !r->has_cfg);
}

static void t_backup_then_draw_then_restore(void) {
    open_menu(2, -1);
    ev_t ev[] = {KEY(0x45)};   // Esc
    run_t o = run(ev, 1);
    CHECK(o.result == MENU_RES_PASS);
    CHECK(!memcmp(ram, orig, MENU_LEN));   // RAM bit-exact after the round trip
    CHECK(o.synced);
    menu_run_t *r = &snap;
    CHECK(r->crc == crc32_update(0, orig, MENU_LEN) && r->cpu_crc == r->crc);
    CHECK(r->status == MR_DONE && r->result == MENU_RES_PASS && r->runs == 1);
    CHECK(serving(0));
    menu_run_log(r);
}

static void t_screen_is_the_render(void) {   // what the 68000 shows is what the renderer draws for the model
    open_menu(3, -1);
    ev_t ev[] = {KEY(0x4d), KEY(0x4d), KEY(0x45)};
    run_t o = run(ev, 3);
    CHECK(o.synced && o.result == MENU_RES_PASS);
    static uint16_t ref[MENU_PLANES_WORDS];
    menu_run_t *r = &snap;
    menu_render_full(&r->m, r->cfg.title, NULL, ref);
    CHECK(!memcmp(ref, snap_screen, sizeof ref));
    CHECK(r->m.hl == 2);
}

static void t_no_write_before_confirm(void) {   // a wrong byte: CRCs disagree, STATUS BAD, no drawing, RAM untouched
    open_menu(4, -1);
    // Corrupt byte 1234 on its way: the adapter takes the first read of it wrong.
    uint16_t before = P(MP_SEQ);
    miss_pct = 0;
    cpu_t c = {0};
    c.crc = crc32_update(0, ram, MENU_LEN);
    bool ok = true;
    for (uint32_t i = 0; i < MENU_LEN && ok; i++) ok = send(&c, i == 1234 ? (uint8_t)(ram[i] ^ 0x10) : ram[i]);
    for (int i = 3; i >= 0 && ok; i--) ok = send(&c, (uint8_t)(c.crc >> (8 * i)));
    CHECK(ok);
    CHECK(P(MP_STATUS) == MENU_ST_BAD && menu_run_state()->status == MR_BAD);
    CHECK(P(MP_SEQ) == before);   // nothing drawn
    // The program leaves through FINAL with RAM untouched; the adapter hands back to the running image.
    int i;
    CHECK(menu_run_outcome(menu_run_state(), &i) == MA_CANCEL && i == -1);
    for (int t = 0; t < 10 && table[MAGIC_IDX] == BANNER_MARKER; t++) bus(MAGIC_IDX);
    bus(1);
    CHECK(!memcmp(ram, orig, MENU_LEN));
    CHECK(serving(0));

    open_menu(5, -1);   // and the whole program: no adapter at all
    dead = true;
    run_t o = run(NULL, 0);
    CHECK(o.result == 'H' && ram_writes_unconfirmed == 0 && !memcmp(ram, orig, MENU_LEN));
}

static void t_key_event_redraws_dirty_lines(void) {
    open_menu(6, -1);
    // Down: rows 0 and 1 change (the highlight), and the status line (the countdown stops): lines 24-165 at most.
    ev_t ev[] = {KEY(0x4d), KEY(0xcd), KEY(0x45)};   // Down, its key-up (nothing), Esc
    run_t o = run(ev, 3);
    CHECK(o.result == MENU_RES_PASS && o.synced);
    CHECK(o.redraws == 1);
    CHECK(o.lines > 0 && o.lines <= MENU_STATUS_Y + MENU_STATUS_H - MENU_ROW_Y);
    CHECK(copied_first == MENU_ROW_Y && copied_last == MENU_STATUS_Y + MENU_STATUS_H - 1);
    CHECK(snap.keys == 3 && snap.redraws == 2);   // the first full one, then Down
}

static void t_boot_once_keeps_default(void) {
    open_menu(7, -1);
    ev_t ev[] = {KEY(0x4d), KEY(0x44)};   // Down, Return
    run_t o = run(ev, 2);
    CHECK(o.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN));
    CHECK(serving(1));
    CHECK(rom_store_selected(sw.entries, sw.count) == 0);   // the default didn't move

    open_menu(8, 3);   // the countdown (3 s) boots the highlighted image, once
    run_t o2 = run(NULL, 0);
    CHECK(o2.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN));
    CHECK(serving(0) && rom_store_selected(sw.entries, sw.count) == 0);
    CHECK(snap.action == MA_BOOT && snap.ticks >= 3000 / (MENU_TICK_FRAMES * 20));
    CHECK(o2.redraws >= 2);   // "Boots in 3 s", "2 s", "1 s"

    open_menu(9, -1);   // a click on the third row, then the Boot button
    ev_t ev3[] = {CLICK(MENU_ROW_X + 40, MENU_ROW_Y + 2 * MENU_ROW_H + 4), CLICK(MENU_BTN_X + 10, MENU_BTN_BOOT_Y + 5)};
    run_t o3 = run(ev3, 2);
    CHECK(o3.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN));
    CHECK(serving(2) && rom_store_selected(sw.entries, sw.count) == 0);
    CHECK(snap.clicks == 2);
}

static void t_set_default_moves_star(void) {
    open_menu(10, -1);
    ev_t ev[] = {KEY(0x4d), KEY(0x4d), KEY(0x22)};   // Down, Down, D
    run_t o = run(ev, 3);
    CHECK(o.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN));
    CHECK(serving(2));
    CHECK(rom_store_selected(sw.entries, sw.count) == 2);   // the star moved

    open_menu(11, -1);   // the Set default button on the running image (not the default): saved, booted again
    ev_t ev2[] = {CLICK(MENU_ROW_X + 40, MENU_ROW_Y + MENU_ROW_H + 4), CLICK(MENU_BTN_X + 10, MENU_BTN_DEFAULT_Y + 5)};
    run_t o2 = run(ev2, 2);
    CHECK(o2.result == MENU_RES_PASS && serving(1) && rom_store_selected(sw.entries, sw.count) == 1);
}

static void t_cancel_returns_running(void) {
    open_menu(12, -1);
    ev_t ev[] = {KEY(0x4d), KEY(0x45)};   // Down, Esc
    run_t o = run(ev, 2);
    CHECK(o.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN));
    CHECK(serving(0) && rom_store_selected(sw.entries, sw.count) == 0);

    open_menu(13, -1);   // the Cancel button
    ev_t ev2[] = {KEY(0x4d), CLICK(MENU_BTN_X + 60, MENU_BTN_CANCEL_Y + 10)};
    run_t o2 = run(ev2, 2);
    CHECK(o2.result == MENU_RES_PASS && serving(0) && rom_store_selected(sw.entries, sw.count) == 0);
}

static void t_lossy_channel(void) {   // most reads missed, or every read seen twice: slower, never wrong
    open_menu(14, -1);
    miss_pct = 60;
    ev_t ev[] = {KEY(0x4d), KEY(0x44)};
    run_t o = run(ev, 2);
    CHECK(o.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && o.synced && serving(1));
    CHECK(snap.dups == 0);

    open_menu(15, -1);
    twice = true;
    run_t o2 = run(ev, 2);
    CHECK(o2.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(1));
    CHECK(snap.dups >= snap.bytes);
}

static void t_no_progress_timeout_hands_back(void) {
    open_menu(16, 0);   // no countdown: only the ticks keep it alive
    ev_t ev[] = {KEY(0x4d)};
    // Run the backup and one key by hand, then let the 68000 "hang" (it still reads the ROM, sends nothing).
    cpu_t c = {0};
    c.crc = crc32_update(0, ram, MENU_LEN);
    bool ok = true;
    for (uint32_t i = 0; i < MENU_LEN && ok; i++) ok = send(&c, ram[i]);
    for (int i = 3; i >= 0 && ok; i--) ok = send(&c, (uint8_t)(c.crc >> (8 * i)));
    ok = ok && send(&c, MENU_EV_KEY) && send(&c, (uint8_t)ev[0].a);
    CHECK(ok && P(MP_STATUS) == MENU_ST_OK);
    for (int s = 0; s < 14; s++) {   // 14 s of reads with no byte: still showing
        for (int k = 0; k < 1000; k++) { now_us += 1000; reads++; romswitch_poll(&sw); }
    }
    CHECK(romswitch_banner_up(&sw) && P(MP_STATUS) == MENU_ST_OK);
    for (int k = 0; k < 2000 && table[MAGIC_IDX] == BANNER_MARKER; k++) { now_us += 1000; reads++; romswitch_poll(&sw); }
    CHECK(table[MAGIC_IDX] != BANNER_MARKER);   // handed over anyway, around the FINAL loop
    bus(1);   // the CPU leaves FINAL (RESET + JMP)
    CHECK(serving(0) && rom_store_selected(sw.entries, sw.count) == 0);
    CHECK(sw.aborts == 1);
}

// Held in reset for ms (no ROM reads), then the CPU starts again (from words 0-3).
static void hold_reset(int ms) {
    for (int k = 0; k < ms; k++) { now_us += 1000; romswitch_poll(&sw); }
    reads++;
    romswitch_poll(&sw);   // reads again
}

static void t_reset_during_backup_hands_back_without_restore(void) {   // not confirmed: RAM untouched, back to running
    open_menu(18, 0);
    cpu_t c = {0};
    for (uint32_t i = 0; i < 5000; i++) send(&c, ram[i]);
    for (int k = 0; k < 200; k++) { now_us += 1000; romswitch_poll(&sw); }   // held in reset
    CHECK(P(MP_STATUS) == MENU_ST_LEAVE && menu_run_state()->status == MR_LEFT);
    reads++;
    romswitch_poll(&sw);
    run_t o = run(NULL, 0);   // started again: it leaves at once
    CHECK(o.result == 'H' && !memcmp(ram, orig, MENU_LEN));
    CHECK(snap.status == MR_LEFT && snap.runs == 2 && snap.redraws == 0);
    CHECK(serving(0) && rom_store_selected(sw.entries, sw.count) == 0);

    open_menu(19, 0);   // the same after a BAD backup (nothing was drawn either)
    c = (cpu_t){0};
    for (uint32_t i = 0; i < MENU_LEN; i++) send(&c, ram[i]);
    for (int i = 0; i < 4; i++) send(&c, 0);   // a wrong CRC
    CHECK(P(MP_STATUS) == MENU_ST_BAD);
    hold_reset(200);
    CHECK(P(MP_STATUS) == MENU_ST_LEAVE);
    run_t o2 = run(NULL, 0);
    CHECK(o2.result == 'H' && !memcmp(ram, orig, MENU_LEN) && serving(0));
}

static void t_reset_while_shown_restores_then_running(void) {
    open_menu(17, 0);
    ev_t ev[] = {KEY(0x4d), RESET};   // Down (entry 1 highlighted), then a reset
    run_t o = run(ev, 2);
    CHECK(o.result == 'X' && memcmp(ram, orig, MENU_LEN) != 0);   // the menu is in RAM
    for (int k = 0; k < 200; k++) { now_us += 1000; romswitch_poll(&sw); }   // held in reset: no reads
    CHECK(P(MP_STATUS) == MENU_ST_RESTORE && P(MP_TARGET) == MENU_TG_CANCEL);
    reads++;
    romswitch_poll(&sw);   // reads again: it runs from its vectors
    run_t o2 = run(NULL, 0);
    CHECK(o2.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN));
    CHECK(serving(0) && snap.runs == 2 && snap.action == MA_CANCEL);
    CHECK(rom_store_selected(sw.entries, sw.count) == 0);

    // A boot-once image running (not the default): a reset in the menu goes back to it, not to the default.
    open_menu(20, 0);
    run_t ob = run((ev_t[]){KEY(0x4d), KEY(0x44)}, 2);   // Down, Return: entry 1 once
    CHECK(ob.result == MENU_RES_PASS && serving(1) && rom_store_selected(sw.entries, sw.count) == 0);
    CHECK(romswitch_menu(&sw, false, sw.current));
    bus(BANNER_BLOCK / 2);
    run_t o3 = run((ev_t[]){KEY(0x4c), RESET}, 2);   // Up (entry 0), reset
    CHECK(o3.result == 'X');
    hold_reset(600);
    run_t o4 = run(NULL, 0);
    CHECK(o4.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(1));
}

static void t_reset_during_restore_restores_again(void) {
    open_menu(21, 0);
    reset_restore_at = 9000;   // the restore after Return is cut short by a reset, a third of the way in
    run_t o = run((ev_t[]){KEY(0x4d), KEY(0x44)}, 2);
    CHECK(o.result == 'X' && memcmp(ram, orig, MENU_LEN) != 0);
    hold_reset(200);
    CHECK(P(MP_STATUS) == MENU_ST_RESTORE && P(MP_TARGET) == MENU_TG_BOOT);   // the choice made stands
    run_t o2 = run(NULL, 0);
    CHECK(o2.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN));
    CHECK(serving(1) && snap.runs == 2 && rom_store_selected(sw.entries, sw.count) == 0);

    open_menu(22, 0);   // a reset while it restores after a reset (in RESTORE mode): restored all the same
    run_t o3 = run((ev_t[]){RESET}, 1);
    CHECK(o3.result == 'X');
    hold_reset(200);
    reset_restore_at = 100;
    CHECK(run(NULL, 0).result == 'X');
    hold_reset(200);
    run_t o4 = run(NULL, 0);
    CHECK(o4.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(0) && snap.runs == 3);
}

static void t_long_caa_while_shown_cancels(void) {
    // A long Ctrl+Amiga+Amiga (two resets within ROMSWITCH_DOUBLE_MS) while the menu shows: a Cancel, not the banner.
    open_menu(23, 0);
    run_t o = run((ev_t[]){KEY(0x4d), RESET}, 2);
    CHECK(o.result == 'X');
    hold_reset(500);
    reset_restore_at = 4000;   // the second reset lands in the restore
    CHECK(run(NULL, 0).result == 'X');
    hold_reset(500);
    run_t o2 = run(NULL, 0);
    CHECK(o2.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(0));
    CHECK(snap.action == MA_CANCEL && snap.runs == 3);

    open_menu(24, 0);   // the second reset after the hand-over: an ordinary reset, no banner
    CHECK(run((ev_t[]){KEY(0x4d), RESET}, 2).result == 'X');
    hold_reset(500);
    run_t o3 = run(NULL, 0);
    CHECK(o3.result == MENU_RES_PASS && serving(0));
    for (int k = 0; k < 200; k++) { reads++; now_us += 1000; romswitch_poll(&sw); }   // Kickstart runs 200 ms
    for (int k = 0; k < 500; k++) { now_us += 1000; romswitch_poll(&sw); }          // the second reset
    CHECK(!romswitch_banner_up(&sw) && sw.current == 0);
    reads++;
    romswitch_poll(&sw);
    CHECK(!romswitch_banner_up(&sw) && serving(0) && !memcmp(ram, orig, MENU_LEN));
}

// ---- chip resets (the main board's /RST: the chips reset, OVL comes back on, the 68000 runs on)

static void t_chip_reset_each_phase(void) {
    open_menu(25, 0);   // in the backup: it may have backed up ROM bytes, so it leaves, RAM untouched
    chipreset_backup_at = 20000;
    run_t o = run(NULL, 0);
    CHECK(o.result == 'H' && !memcmp(ram, orig, MENU_LEN) && ram_writes_unconfirmed == 0);
    CHECK(snap.status == MR_RECEIVING && serving(0));

    open_menu(26, 0);   // while it shows: restore and leave, a Cancel
    run_t o2 = run((ev_t[]){KEY(0x4d), CHIPRESET, KEY(0x44)}, 3);
    CHECK(o2.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN));
    CHECK(snap.action == MA_CANCEL && snap.lost && serving(0));

    open_menu(27, 0);   // in the restore: OVL off again, restored again
    chipreset_restore_at = 6000;
    run_t o3 = run((ev_t[]){KEY(0x4d), KEY(0x44)}, 2);
    CHECK(o3.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(1));
}

static void t_lost_mid_event_cancels(void) {
    // The adapter stalls on a click's third byte past the 68000's timeout: the 68000 takes the way out (restore); its
    // 'R' is a control byte, so it can't finish the click (which was on Boot): a Cancel.
    open_menu(28, 0);
    run_t o = run((ev_t[]){KEY(0x4d), HALFCLICK(MENU_BTN_X + 10, MENU_BTN_BOOT_Y + 5)}, 2);
    CHECK(o.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN));
    CHECK(snap.action == MA_CANCEL && snap.lost && snap.clicks == 0 && snap.chosen == -1 && serving(0));
    CHECK(snap.stored == MENU_LEN);
}

static void t_counts_and_timings(void) {   // MP_CNT is the count stored; the log has the timings
    open_menu(29, -1);
    cpu_t c = {0};
    c.crc = crc32_update(0, ram, MENU_LEN);
    for (uint32_t i = 0; i < MENU_LEN; i++) send(&c, ram[i]);
    for (int i = 3; i >= 0; i--) send(&c, (uint8_t)(c.crc >> (8 * i)));
    CHECK(P(MP_STATUS) == MENU_ST_OK && P32(MP_CNT) == menu_run_state()->stored && menu_run_state()->stored == MENU_LEN);
    menu_run_busy(menu_run_state(), 17);
    menu_run_busy(menu_run_state(), 5);
    CHECK(menu_run_state()->busy_us_max == 17);
    menu_run_log(menu_run_state());
}

// ---- the way in from the banner

static void t_help_in_banner_opens_menu_on_banner_rom(void) {
    open_banner(30);
    banner_key(0x4d);   // Down: entry 2 shown
    CHECK(sw.next == 2);
    banner_key(BANNER_KEY_HELP);
    banner_final();     // its last loop; the adapter puts the menu in around it
    for (int i = 0; i < 4; i++) CHECK(table[i] == menu_head[i]);
    CHECK(sw.phase == ROMSWITCH_TRAP);
    bus(BANNER_BLOCK / 2);   // JMP $F80002 -> the menu's entry: it runs
    CHECK(sw.phase == ROMSWITCH_MENU && menu_run_state()->start_idx == 2 && table[MAGIC_IDX] == BANNER_MARKER);
    for (uint32_t w = BANNER_FINAL / 2; w < (BANNER_FINAL + BANNER_FINAL_SIZE) / 2; w++)
        CHECK(table[w] == menu_block[w - BANNER_BLOCK / 2]);
    run_t o = run((ev_t[]){KEY(0x45)}, 1);   // Esc
    CHECK(o.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && o.synced);
    CHECK(snap.m.hl == 2 && snap.action == MA_CANCEL);
    CHECK(serving(0) && rom_store_selected(sw.entries, sw.count) == 0);

    open_banner(31);   // Help, then Return in the menu: the banner's image once, the default kept
    banner_key(BANNER_KEY_HELP);
    banner_final();
    bus(BANNER_BLOCK / 2);
    run_t o2 = run((ev_t[]){KEY(0x44)}, 1);
    CHECK(o2.result == MENU_RES_PASS && serving(1) && rom_store_selected(sw.entries, sw.count) == 0);

    open_banner(32);   // without Help the banner is as before: Return boots the image shown and saves it
    banner_key(0x44);
    banner_final();
    bus(4);
    CHECK(serving(1) && rom_store_selected(sw.entries, sw.count) == 1);
}

static void t_right_button_opens_menu(void) {
    open_banner(33);
    banner_key(BANNER_KEY_RMB);
    banner_final();
    bus(BANNER_BLOCK / 2);
    CHECK(sw.phase == ROMSWITCH_MENU && menu_run_state()->start_idx == 1);
    run_t o = run((ev_t[]){KEY(0x4d), KEY(0x44)}, 2);   // Down, Return: entry 2 once
    CHECK(o.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(2));
    CHECK(rom_store_selected(sw.entries, sw.count) == 0);

    open_banner(34);   // the button, then a reset before the banner's hand-over: it steps on, the request forgotten
    banner_key(BANNER_KEY_RMB);
    for (int k = 0; k < 200; k++) { now_us += 1000; romswitch_poll(&sw); }
    reads++;
    romswitch_poll(&sw);
    CHECK(sw.phase == ROMSWITCH_SHOWING && sw.next == 2);
    banner_key(0x44);
    banner_final();
    bus(4);
    CHECK(serving(2));
}

static void t_banner_key_survives_a_gap_in_sampling(void) {
    // The adapter is away from the bus for a link frame (~100 us: 50 of the host's 2 us reads) while the banner reads
    // a key: it still acts on it, once.
    open_banner(37);
    uint32_t keys = sw.keys;
    banner_key_missing(0x4d, 0, 50);   // Down, the first 50 reads missed
    CHECK(sw.next == 2 && sw.keys == keys + 1);
    banner_key_missing(0x4c, 40, 60);  // Up, a gap in the middle: acted on once (not twice)
    CHECK(sw.next == 1 && sw.keys == keys + 2);
    banner_key_missing(0x45, 0, 100);  // Esc, most of it missed: still the current image, not the one shown
    banner_final();
    bus(4);
    CHECK(serving(0) && rom_store_selected(sw.entries, sw.count) == 0 && sw.cancels == 1);
    open_banner(38);
    banner_key_missing(0x03, 64, 64);  // the 3 key, its second half missed
    CHECK(sw.next == 2);
}

static void t_unseen_reset(void) {
    // A reset too short for the adapter to see: MP_STATUS is the old one, MP_ACK not 0.
    open_menu(39, 0);
    cpu_t c = {0};
    for (uint32_t i = 0; i < 5000; i++) send(&c, ram[i]);
    run_t o = run(NULL, 0);   // started again, in the backup: leaves, RAM untouched
    CHECK(o.result == 'H' && !memcmp(ram, orig, MENU_LEN) && serving(0));

    open_menu(40, 0);   // while shown: restores, and the menu ends as a Cancel
    CHECK(run((ev_t[]){KEY(0x4d), RESET}, 2).result == 'X');
    run_t o2 = run(NULL, 0);
    CHECK(o2.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(0));
    CHECK(snap.action == MA_CANCEL && snap.lost);
}

// ---- the link while the menu (or the banner) shows

static link_buf_t lb;
link_stub_dma_t link_stub_dma;
bool link_stub_ncs = true, link_stub_ready;

// One exchange as the main board makes it: the request, READY, the response read. Returns the status; the payload
// is at lb.tx + 4, *plen bytes.
static int link_call(const uint8_t *req, uint32_t n, uint32_t *plen) {
    memcpy(lb.rx, req, n);
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - n;   // the receive DMA (channel 0) took n bytes
    link_poll();
    if (!link_stub_ready) return -1;
    uint32_t len = lb.tx[0] | lb.tx[1] << 8;
    int st = lb.tx[3];
    *plen = len - 2;
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - (2 + len);   // the response read clocks bytes in too
    link_poll();   // read: idle again
    CHECK(!link_stub_ready);
    return st;
}

static void t_link_answers_while_menu_shows(void) {
    open_menu(35, 0);
    link_init(&lb, &sw);
    uint32_t cfg_len0;
    const uint8_t *cfg0 = menu_config_blob(&cfg_len0);
    uint8_t cfg_copy[64];
    CHECK(cfg0 && cfg_len0 <= sizeof cfg_copy);
    memcpy(cfg_copy, cfg0, cfg_len0);
    cpu_t c = {0};
    c.crc = crc32_update(0, ram, MENU_LEN);
    for (uint32_t i = 0; i < MENU_LEN; i++) send(&c, ram[i]);
    for (int i = 3; i >= 0; i--) send(&c, (uint8_t)(c.crc >> (8 * i)));
    CHECK(P(MP_STATUS) == MENU_ST_OK);
    uint32_t n;
    CHECK(link_call((uint8_t[]){0x01}, 1, &n) == 0 && n > 26);   // HELLO
    CHECK(lb.tx[4 + 5] == ROMSWITCH_MENU && lb.tx[4 + 2] == 3 && (int8_t)lb.tx[4 + 3] == 0);
    CHECK(link_call((uint8_t[]){0x02}, 1, &n) == 0 && n == 3 + 17 * 3);   // LIST
    CHECK(link_call((uint8_t[]){0x06}, 1, &n) == 0);                      // LOG
    CHECK(link_call((uint8_t[]){0x0B, 0, 0}, 3, &n) == 0);                // MENU_GET
    uint8_t rd_req[15] = {0x09};
    for (int i = 0; i < 4; i++) { rd_req[1 + i] = (uint8_t)(sw.entries[1].crc32 >> (8 * i)); rd_req[5 + i] = (uint8_t)(K256 >> (8 * i)); }
    rd_req[13] = 16;
    CHECK(link_call(rd_req, 15, &n) == 0 && n == 16 && !memcmp(lb.tx + 4, img[1], 16));   // READ
    // Everything that would change the store, the settings or the table: BUSY, and nothing changes.
    static const uint8_t busy_reqs[][10] = {{0x03, 1}, {0x04, 1}, {0x05, 0}, {0x07, 0xff}, {0x07, 1}, {0x08, 0, 0},
                                            {0x0A, 0, 0, 4, 0, 1, 2, 3, 4}, {0x10, 0, 0, 4, 0, 1, 2, 3, 4}, {0x11, 0},
                                            {0x12}};
    static const uint8_t busy_len[] = {2, 2, 2, 2, 2, 3, 9, 9, 2, 1};
    for (unsigned k = 0; k < sizeof busy_len; k++) CHECK(link_call(busy_reqs[k], busy_len[k], &n) == 7 && n == 0);
    CHECK(sw.count == 3 && rom_store_selected(sw.entries, sw.count) == 0 && rom_role() == ROM_ROLE_16);
    const uint8_t *cfg = menu_config_blob(&n);
    CHECK(cfg && n == cfg_len0 && !memcmp(cfg, cfg_copy, n));   // the config in force: unchanged
    CHECK(sw.phase == ROMSWITCH_MENU && P(MP_STATUS) == MENU_ST_OK);   // the menu runs on
    // ...and the 68000 carries on where it was (run() would start over: play the rest by hand): Down, Return
    CHECK(send(&c, MENU_EV_KEY) && send(&c, 0x4d) && send(&c, MENU_EV_KEY) && send(&c, 0x44));
    CHECK(P(MP_STATUS) == MENU_ST_DONE);
    CHECK(link_call((uint8_t[]){0x03, 2}, 2, &n) == 7);
    CHECK(restore_and_leave(&c) == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(1));
    // Idle again: answered as ever.
    CHECK(link_call((uint8_t[]){0x01}, 1, &n) == 0 && lb.tx[4 + 5] == ROMSWITCH_IDLE);
    CHECK(link_call((uint8_t[]){0x03, 2}, 2, &n) == 0 && rom_store_selected(sw.entries, sw.count) == 2);

    open_banner(36);   // the banner showing: the same
    link_init(&lb, &sw);
    CHECK(link_call((uint8_t[]){0x01}, 1, &n) == 0 && lb.tx[4 + 5] == ROMSWITCH_SHOWING);
    CHECK(link_call((uint8_t[]){0x03, 2}, 2, &n) == 7 && rom_store_selected(sw.entries, sw.count) == 0);
}

int main(void) {
    static const harness_test_t tests[] = {
        {"menu run: program installed, state in the table's scratch", t_install},
        {"menu run: backup, draw, restore: bit-exact", t_backup_then_draw_then_restore},
        {"menu run: the 68000's planes are the renderer's screen", t_screen_is_the_render},
        {"menu run: bad CRC or no adapter: STATUS BAD, no drawing, RAM untouched", t_no_write_before_confirm},
        {"menu run: a key redraws only the dirty lines", t_key_event_redraws_dirty_lines},
        {"menu run: Boot, countdown and click+Boot boot once, default kept", t_boot_once_keeps_default},
        {"menu run: Set default moves the star, then boots", t_set_default_moves_star},
        {"menu run: Esc and Cancel return to the running image", t_cancel_returns_running},
        {"menu run: missed or doubled samples: slower, bit-exact", t_lossy_channel},
        {"menu run: no progress for 15 s hands back", t_no_progress_timeout_hands_back},
        {"menu run: reset in the backup hands back, RAM untouched, no restore", t_reset_during_backup_hands_back_without_restore},
        {"menu run: reset while shown restores, then the running image", t_reset_while_shown_restores_then_running},
        {"menu run: reset in the restore restores again", t_reset_during_restore_restores_again},
        {"menu run: long Ctrl+Amiga+Amiga while shown cancels (no banner)", t_long_caa_while_shown_cancels},
        {"menu run: chip reset in the backup, while shown, in the restore", t_chip_reset_each_phase},
        {"menu run: lost in the middle of an event: a Cancel", t_lost_mid_event_cancels},
        {"menu run: MP_CNT is the count stored; timings logged", t_counts_and_timings},
        {"menu run: Help on the banner opens the menu on the banner's image", t_help_in_banner_opens_menu_on_banner_rom},
        {"menu run: the right button on the banner opens the menu", t_right_button_opens_menu},
        {"menu run: the link answers while the menu or the banner shows (BUSY for changes)", t_link_answers_while_menu_shows},
        {"menu run: a banner key survives a gap in the adapter's sampling, acted on once", t_banner_key_survives_a_gap_in_sampling},
        {"menu run: a reset the adapter didn't see: leave or restore", t_unseen_reset},
    };
    return run_tests(tests, sizeof tests / sizeof tests[0]);
}
