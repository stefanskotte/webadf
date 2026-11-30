// The boot menu's adapter side (menu_run.c, wired into romswitch.c), with a C model of banner/menu.S as the 68000:
// the backup over the channel, the confirm, input events and redraws, the restore and the hand-over through
// romswitch's FINAL/MAGIC path, against a store with three images. Also: the way in from the banner (Help, the right
// button), resets and chip resets at each phase, and the link (link.c) answering while the menu shows. The quick-switch
// banner (two resets) is the same program in banner mode (menu_layout.h): its keys, countdown, resets (each steps on,
// RAM restored first), and every way out with RAM checked. And the
// start-up check (banner/peek.S, with a C model of it): a trigger held at a reset (the right or left button, Help,
// Del) opens the menu; a ROM's start-up key (F1-F10) boots that ROM once.
// Run: make -C wifi-rom/firmware/sim/test
#include <stdlib.h>
#include <string.h>
#include "banner_layout.h"
#include "crc32.h"
#include "flash_host.h"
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
// The restore writes word 10 wrong (a bad RAM cell, a lost write): once, or every time.
static int corrupt_restores;

// COLOR00-03 as menu.S loads them when the menu's display goes on (MP_COL0-3); all 0 until then.
static uint16_t palette[4];

// The adapter's menu state lives in the table, which the hand-over fills with the image: the tests look at a copy
// taken just before (snapshot), with the screen as it was.
static menu_run_t snap;
static uint16_t snap_screen[MENU_PLANES_WORDS];
static void snapshot(void) {
    snap = *menu_run_state();
    snap.m.e = snap.prev.e = snap.b.e = snap.e;   // the models' pointers into the copy
    snap.m.c = snap.prev.c = snap.b.c = &snap.cfg;
    memcpy(snap_screen, table + SCREEN_IDX, sizeof snap_screen);
}

static uint16_t P(uint32_t off) { return table[P_IDX + off / 2]; }
static uint32_t P32(uint32_t off) { return (uint32_t)P(off) << 16 | P(off + 2); }
// The program's mode and region, as it reads them (MP_MODE, MP_LEN): the menu, or the quick-switch banner.
static bool banner_mode(void) { return P(MP_MODE) == MENU_MODE_BANNER; }
static uint32_t region_len(void) { return P(MP_LEN); }
static int screen_lines(void) { return banner_mode() ? BANNER_HR_LINES : MENU_SCREEN_H; }
static int screen_planes(void) { return banner_mode() ? 1 : 2; }

static bool auto_poll;      // romswitch_poll every ms of bus time, as the adapter's loop does (the start-up check's tests)
static uint64_t polled_ms;

static void bus(uint32_t idx) {
    now_us += 2;
    reads++;
    last_idx = idx;
    if (!dead && (unsigned)(rand() % 100) >= miss_pct) {
        romswitch_read(&sw, idx);
        if (twice) romswitch_read(&sw, idx);
    }
    if (auto_poll && now_us / 1000 != polled_ms) { polled_ms = now_us / 1000; romswitch_poll(&sw); }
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
    if (last > screen_lines() - 1) last = screen_lines() - 1;
    if (first > last) return 0;
    copied_first = first;
    copied_last = last;
    for (int pl = 0; pl < screen_planes(); pl++)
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
    uint32_t n = banner_mode() ? MENU_BANNER_WORDS : MENU_PLANES_WORDS;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t a = (i < MENU_PLANE_WORDS ? 0 : MENU_PLANE1 - MENU_PLANE0) + 2 * (i % MENU_PLANE_WORDS);
        if ((uint16_t)(ram[a] << 8 | ram[a + 1]) != table[SCREEN_IDX + i]) return false;
    }
    return true;
}

// 'K' code, 'M' x y (left button), 'T' (ticks), 'X' a reset now, 'C' a chip reset now (the 68000 runs on),
// 'Z' x y: a click whose third byte the adapter never takes (it stalls past the 68000's timeout), 'R' the right
// button pressed (banner mode: 'M' with MENU_M_RIGHT at 0, 0), 'H' the 68000 hangs (no byte, no channel reads)
typedef struct { char op; int a, b; } ev_t;
#define KEY(c) {'K', (c), 0}
#define CLICK(x, y) {'M', (x), (y)}
#define TICKS(n) {'T', (n), 0}
#define RESET {'X', 0, 0}
#define CHIPRESET {'C', 0, 0}
#define HALFCLICK(x, y) {'Z', (x), (y)}
#define RCLICK {'R', 0, 0}
#define HANG {'H', 0, 0}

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
    uint32_t len = region_len();
    do {
        ovl_off();
        for (uint32_t i = 0; i < len / 2; i++) {
            if ((int)i == reset_restore_at) { reset_restore_at = -1; return 'X'; }
            if ((int)i == chipreset_restore_at) { chipreset_restore_at = -1; chip_reset(); }
            uint16_t w = table[BUF_IDX + i];
            if (i == 10 && corrupt_restores) { corrupt_restores--; w ^= 1; }
            wr(2 * i, (uint8_t)(w >> 8));
            wr(2 * i + 1, (uint8_t)w);
        }
        crc = 0;
        for (uint32_t i = 0; i < len; i++) { uint8_t v = rd(i); crc = crc32_update(crc, &v, 1); }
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
    memset(palette, 0, sizeof palette);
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
    uint32_t crc = 0, len = region_len();
    if (!len || len > MENU_LEN || (len & 3)) { o.result = 'H'; goto untouched; }   // menu.S's check of MP_LEN
    for (uint32_t i = 0; i < len; i++) {
        if ((int)i == chipreset_backup_at) { chipreset_backup_at = -1; chip_reset(); }
        uint8_t v = rd(i);
        crc = crc32_update(crc, &v, 1);
        if (!send(&c, v)) { o.result = 'H'; goto untouched; }
    }
    c.crc = crc;
    if (ddra != 3) { o.result = 'H'; goto untouched; }   // a chip reset during the backup: it may hold ROM bytes
    for (int i = 3; i >= 0; i--)
        if (!send(&c, (uint8_t)(c.crc >> (8 * i)))) { o.result = 'H'; goto untouched; }
    if (P(MP_STATUS) != MENU_ST_OK || P32(MP_CNT) != len || P32(MP_CRC) != c.crc) { o.result = 'H'; goto untouched; }
    c.confirmed = true;
    if (banner_mode())   // copper list, variables, stack
        for (uint32_t a = BANNER_HR_COPPER - MENU_REGION; a < BANNER_HR_STACK - MENU_REGION; a++) wr(a, 0xee);
    else                 // copper, sprite, vars, stack
        for (uint32_t a = MENU_COPPER - MENU_REGION; a < MENU_STACK - MENU_REGION; a++) wr(a, 0xee);
    copy(&c);   // the whole screen
    if (!banner_mode())   // the display goes on: the look's colours (the banner has its own)
        for (int i = 0; i < 4; i++) palette[i] = P(MP_COL0 + 2 * (uint32_t)i);
    bool done = false, lost = false;
    for (int i = 0; i < nev && !done && !lost; i++) {
        bool ok = true;
        if (ev[i].op == 'X') { o.result = 'X'; return o; }
        if (ev[i].op == 'H') { o.result = 'H'; return o; }   // it hangs: no more bytes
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
        } else if (ev[i].op == 'R') {
            ok = send(&c, MENU_EV_MOUSE) && send(&c, MENU_M_RIGHT) && send(&c, 0) && send(&c, 0);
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

// The 68000's side by hand (run() would start over): the backup and the confirm; then events, each one's redraw copied.
static void backup(cpu_t *c) {
    uint32_t len = region_len();
    c->crc = crc32_update(0, ram, len);
    for (uint32_t i = 0; i < len; i++) CHECK(send(c, ram[i]));
    for (int i = 3; i >= 0; i--) CHECK(send(c, (uint8_t)(c->crc >> (8 * i))));
    CHECK(P(MP_STATUS) == MENU_ST_OK);
    c->confirmed = true;
    copy(c);
}
static int ev_key(cpu_t *c, uint8_t k) { CHECK(send(c, MENU_EV_KEY) && send(c, k)); return copy(c); }
static int ev_tick(cpu_t *c, uint32_t ms) { now_us += ms * 1000u; CHECK(send(c, MENU_EV_TICK)); return copy(c); }

// ---- the rig

static uint8_t img[3][K256];
static menu_item_t setup_lib[4];   // library items setup puts in the config (after none for the board), setup_nlib of them
static int setup_nlib;
static void (*setup_extra)(void);   // more for the store, after the three images (before the config and the scan)

// Three images in the store, entry 0 the default and running. countdown: a config with that countdown (-1: none
// stored). The region in RAM pseudo-random from the seed.
static void setup(unsigned seed, int countdown) {
    host_reset_flash();
    memset(table, 0x5a, sizeof table);
    now_us = 1000000;
    miss_pct = 0;
    twice = dead = auto_poll = false;
    ovl_off();
    chipreset_backup_at = chipreset_restore_at = reset_restore_at = -1;
    corrupt_restores = 0;
    static const uint16_t ver[3][2] = {{40, 63}, {34, 5}, {37, 175}};
    for (int i = 0; i < 3; i++) {
        make_payload(img[i], K256, ver[i][0], ver[i][1], seed + i);
        static const uint8_t pc[4] = {0x00, 0xfc, 0x00, 0xd2};   // the reset PC, as Kickstart 1.3's: $FC00D2
        memcpy(img[i] + 4, pc, 4);
        CHECK(host_add_image(img[i], K256) != HOST_ADD_FAIL);
    }
    if (setup_extra) setup_extra();
    if (countdown >= 0) {
        menu_config_t c;
        menu_config_defaults(&c);
        c.countdown = (uint8_t)countdown;
        for (int k = 0; k < setup_nlib; k++) c.item[c.n++] = setup_lib[k];
        uint8_t blob[MENU_BUF_SIZE];
        uint32_t len = menu_config_build(&c, blob, sizeof blob);
        CHECK(len && menu_config_save(blob, len));
    }
    CHECK(romswitch_init(&sw));
    CHECK(romswitch_load(&sw, sw.current));
    CHECK((setup_extra || sw.count == 3) && sw.current == 0 && rom_store_selected(sw.entries, sw.count) == 0);
    romswitch_poll(&sw);   // started: the bus reads, no reset seen yet
    srand(seed);
    for (uint32_t i = 0; i < MENU_LEN; i++) orig[i] = ram[i] = (uint8_t)rand();
    ram_writes_unconfirmed = 0;
}

static bool block_is_field(void) {
    for (uint32_t w = BANNER_BLOCK / 2; w < (BANNER_BLOCK + BANNER_BLOCK_SIZE) / 2; w++)
        if (table[w] != 0x60fe) return false;
    return true;
}

// The running OS reaches the trap's field at word x and loops there (bra.s *, the word and its prefetch) until the
// adapter catches it; then it follows the branch into the catch code. Returns the code's first word, or ~0u.
static uint32_t catch_at(uint32_t x) {
    for (int t = 0; t < 1000 && table[x] == 0x60fe; t++) { bus(x); bus(x + 1); }
    uint16_t br = table[x];
    if ((br & 0xff00) != 0x6000 || br == 0x60fe) return ~0u;
    uint32_t at = (uint32_t)((int32_t)x + 1 + (int8_t)(br & 0xff) / 2);   // bra.s: from the word after it
    if (table[at] != 0x46fc || table[at + 1] != 0x2700) return ~0u;
    return at;
}

// Caught, the CPU runs the catch code in supervisor mode: move.w #$2700,sr; for the boot menu a loop it is parked in
// (bra.s *) until the menu is in the block and the loop a nop, the block still the field until then; reset; jmp
// entry; the program's entry. True if it got there.
static bool catch_cpu(uint32_t x) {
    uint32_t at = catch_at(x);
    if (at == ~0u) return false;
    bus(at); bus(at + 1);
    if (table[at + 2] == 0x60fe) {
        if (!block_is_field()) return false;   // parking proves supervisor mode: the menu goes in only then
        for (int t = 0; t < 1000 && table[at + 2] == 0x60fe; t++) { bus(at + 2); bus(at + 3); }
        if (table[at + 2] != 0x4e71) return false;
        bus(at + 2);
        at++;
    }
    if (table[at + 2] != 0x4e70 || table[at + 3] != 0x4ef9) return false;
    bus(at + 2); bus(at + 3);
    uint32_t to = (uint32_t)table[at + 4] << 16 | table[at + 5];
    bus(at + 4); bus(at + 5);
    if (to != BANNER_ROM_BASE + BANNER_BLOCK) return false;
    bus(BANNER_BLOCK / 2);   // the program's entry: it runs
    return true;
}

// As setup, then the menu opened by a link RESTART (the running image highlighted), the CPU caught, its program started.
static void open_menu(unsigned seed, int countdown) {
    setup(seed, countdown);
    CHECK(romswitch_menu(&sw, false, sw.current));
    CHECK(catch_cpu(0x1000));
    CHECK(sw.phase == ROMSWITCH_MENU);
}

// ---- the banner (menu.S in banner mode): opened by a link RESTART 0xfc (showing entry 1, the next after the running one)

static void open_banner(unsigned seed) {
    setup(seed, -1);
    CHECK(romswitch_trap(&sw, -1, true));
    CHECK(catch_cpu(0x1000));   // caught, parked, the program put in, RESET + JMP: its entry, it runs
    CHECK(sw.phase == ROMSWITCH_SHOWING && sw.next == 1 && menu_run_state()->mode == MENU_MODE_BANNER);
}

// The program from its words 0-3: the vectors, then its entry (a reset, or RESET + JMP $F80002 from FINAL).
static void cpu_entry(void) { bus(0); bus(1); bus(2); bus(3); bus(BANNER_BLOCK / 2); }

// A last loop (FINAL): it polls MAGIC until the adapter releases it, then RESET + JMP $F80002 (word 1) and on.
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

// The config's colours reach the program's parameters, and the 68000 loads them as the display goes on; with no
// config (or the default look) the Kickstart 2.0 ones it always had.
static void t_colours_reach_the_program(void) {
    open_menu(4, -1);
    ev_t esc[] = {KEY(0x45)};
    run_t o = run(esc, 1);
    CHECK(o.result == MENU_RES_PASS && palette[0] == 0x0aaa && palette[1] == 0 && palette[2] == 0x0fff && palette[3] == 0x068b);
    setup(5, -1);
    menu_config_t c;
    menu_config_defaults(&c);
    static const uint16_t wb13[4] = {0x005a, 0x0fff, 0x0002, 0x0f80};   // Workbench 1.3's
    for (int i = 0; i < 4; i++) menu_look_set_colour(&c.look, i, wb13[i]);
    uint8_t blob[MENU_BUF_SIZE];
    uint32_t len = menu_config_build(&c, blob, sizeof blob);
    CHECK(len && blob[3] == '4' && menu_config_save(blob, len));
    CHECK(romswitch_menu(&sw, false, sw.current) && catch_cpu(0x1000));
    for (int i = 0; i < 4; i++) CHECK(P(MP_COL0 + 2 * (uint32_t)i) == wb13[i]);   // written at the start, before the confirm
    o = run(esc, 1);
    CHECK(o.result == MENU_RES_PASS && o.synced && !memcmp(ram, orig, MENU_LEN));
    CHECK(!memcmp(palette, wb13, sizeof palette));
    CHECK(serving(0));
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
    // Set default moves the star and the menu stays; Esc then goes back to the running image, the new default saved
    open_menu(10, -1);
    ev_t ev[] = {KEY(0x4d), KEY(0x4d), KEY(0x22), KEY(0x45)};   // Down, Down, D, Esc
    run_t o = run(ev, 4);
    CHECK(o.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN));
    CHECK(serving(0));
    CHECK(rom_store_selected(sw.entries, sw.count) == 2);   // the star moved, saved at the hand-over

    // the user's case: 2 as the default, then boot 1 once
    open_menu(11, -1);
    ev_t ev2[] = {KEY(0x4d), KEY(0x4d), KEY(0x22), KEY(0x4c), KEY(0x44)};   // Down, Down, D, Up, Return
    run_t o2 = run(ev2, 5);
    CHECK(o2.result == MENU_RES_PASS && serving(1) && rom_store_selected(sw.entries, sw.count) == 2);

    open_menu(12, -1);   // the Set default button, then Cancel: saved, back to the running image
    ev_t ev3[] = {CLICK(MENU_ROW_X + 40, MENU_ROW_Y + MENU_ROW_H + 4), CLICK(MENU_BTN_X + 10, MENU_BTN_DEFAULT_Y + 5),
                  CLICK(MENU_BTN_X + 60, MENU_BTN_CANCEL_Y + 10)};
    run_t o3 = run(ev3, 3);
    CHECK(o3.result == MENU_RES_PASS && serving(0) && rom_store_selected(sw.entries, sw.count) == 1);

    open_menu(13, 3);   // D, then the countdown would have boots: any key stopped it; Return boots the highlight once
    ev_t ev4[] = {KEY(0x4d), KEY(0x22), KEY(0x44)};
    run_t o4 = run(ev4, 3);
    CHECK(o4.result == MENU_RES_PASS && serving(1) && rom_store_selected(sw.entries, sw.count) == 1);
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

// Held in reset for ms (no ROM reads), then the CPU starts again (from words 0-3).
static void hold_reset(int ms) {
    for (int k = 0; k < ms; k++) { now_us += 1000; romswitch_poll(&sw); }
    reads++;
    romswitch_poll(&sw);   // reads again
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
    for (int k = 0; k < 2000; k++) wr((uint32_t)k, 0xee);   // the screen: RAM holds the menu now
    uint16_t backup[MENU_LEN / 2];
    memcpy(backup, table + BUF_IDX, sizeof backup);
    for (int s = 0; s < 14; s++) {   // 14 s of reads with no byte: still showing
        for (int k = 0; k < 1000; k++) { now_us += 1000; reads++; romswitch_poll(&sw); }
    }
    CHECK(romswitch_banner_up(&sw) && P(MP_STATUS) == MENU_ST_OK);
    for (int k = 0; k < 3000; k++) { now_us += 1000; reads++; romswitch_poll(&sw); }
    // The backup was confirmed, so RAM may hold the menu: no hand-over that would load the image over the backup (a
    // 68000 still alive would then "restore" ROM bytes into chip RAM). The table stays the menu's, the backup intact,
    // and STATUS says RESTORE: whatever the 68000 does next (its own timeout, or a reset), it restores first.
    CHECK(sw.phase == ROMSWITCH_MENU && table[MAGIC_IDX] == BANNER_MARKER && P(MP_STATUS) == MENU_ST_RESTORE);
    CHECK(!memcmp(backup, table + BUF_IDX, sizeof backup) && P(MP_TARGET) == MENU_TG_CANCEL);
    for (int i = 0; i < 4; i++) CHECK(table[i] == menu_head[i]);
    CHECK(sw.aborts == 1);
    for (int k = 0; k < 20000; k++) { now_us += 1000; reads++; romswitch_poll(&sw); }   // long after: logged once, kept
    CHECK(sw.phase == ROMSWITCH_MENU && sw.aborts == 1 && !memcmp(backup, table + BUF_IDX, sizeof backup));
    // The 68000 alive after all (its own way out: lost): 'R' from the adapter's count, the restore, FINAL
    c.n = (c.n & ~0xffffu) | P(MP_ACK);
    CHECK(restore_and_leave(&c) == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(0));
    CHECK(rom_store_selected(sw.entries, sw.count) == 0);

    // Or it is gone (crashed): the next reset starts the program again, which restores, and the running image boots.
    open_menu(17, 0);
    run_t o = run((ev_t[]){KEY(0x4d), {'H', 0, 0}}, 2);   // 'H': the 68000 hangs (no byte, no reads of the channel)
    CHECK(o.result == 'H');
    for (int k = 0; k < 17000; k++) { now_us += 1000; reads++; romswitch_poll(&sw); }
    CHECK(sw.phase == ROMSWITCH_MENU && P(MP_STATUS) == MENU_ST_RESTORE);
    hold_reset(600);
    run_t o2 = run(NULL, 0);
    CHECK(o2.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(0));

    // Before the confirm RAM was never written: no progress then hands back at once, as ever.
    open_menu(18, 0);
    cpu_t c2 = {0};
    for (uint32_t i = 0; i < 1000; i++) send(&c2, ram[i]);
    for (int k = 0; k < 16000 && romswitch_banner_up(&sw) && table[MAGIC_IDX] == BANNER_MARKER; k++) {
        now_us += 1000; reads++; romswitch_poll(&sw);
    }
    CHECK(table[MAGIC_IDX] != BANNER_MARKER);   // handed over, around the FINAL loop
    bus(1);   // the CPU leaves FINAL (RESET + JMP)
    CHECK(serving(0) && !memcmp(ram, orig, MENU_LEN));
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
    CHECK(catch_cpu(0x1000));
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
    run_t ob = run((ev_t[]){KEY(0x4d), KEY(BANNER_KEY_HELP)}, 2);   // Down: entry 2 shown; Help
    CHECK(ob.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && ob.synced);   // the banner's RAM back first
    CHECK(snap.mode == MENU_MODE_BANNER && snap.action == MA_MENU && snap.chosen == 2);
    // its last loop: the adapter put the menu in around it and released it
    for (int i = 0; i < 4; i++) CHECK(table[i] == menu_head[i]);
    CHECK(sw.phase == ROMSWITCH_TRAP && P(MP_MODE) == MENU_MODE_MENU && P(MP_LEN) == MENU_LEN && P(MP_ACK) == 0);
    bus(BANNER_BLOCK / 2);   // JMP $F80002 -> the menu's entry: it runs
    CHECK(sw.phase == ROMSWITCH_MENU && menu_run_state()->start_idx == 2 && table[MAGIC_IDX] == BANNER_MARKER);
    for (uint32_t w = BANNER_FINAL / 2; w < (BANNER_FINAL + BANNER_FINAL_SIZE) / 2; w++)
        CHECK(table[w] == menu_block[w - BANNER_BLOCK / 2]);
    run_t o = run((ev_t[]){KEY(0x45)}, 1);   // Esc
    CHECK(o.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && o.synced);
    CHECK(snap.m.hl == 2 && snap.action == MA_CANCEL);
    CHECK(serving(0) && rom_store_selected(sw.entries, sw.count) == 0);

    open_banner(31);   // Help, then Return in the menu: the banner's image once, the default kept
    CHECK(run((ev_t[]){KEY(BANNER_KEY_HELP)}, 1).result == MENU_RES_PASS);
    bus(BANNER_BLOCK / 2);
    run_t o2 = run((ev_t[]){KEY(0x44)}, 1);
    CHECK(o2.result == MENU_RES_PASS && serving(1) && rom_store_selected(sw.entries, sw.count) == 0);

    open_banner(32);   // without Help the banner is as before: Return boots the image shown and saves it
    CHECK(run((ev_t[]){KEY(0x44)}, 1).result == MENU_RES_PASS);
    CHECK(serving(1) && rom_store_selected(sw.entries, sw.count) == 1 && !memcmp(ram, orig, MENU_LEN));
}

static void t_right_button_opens_menu(void) {
    open_banner(33);
    run_t ob = run((ev_t[]){RCLICK}, 1);
    CHECK(ob.result == MENU_RES_PASS && snap.action == MA_MENU && snap.clicks == 1);
    bus(BANNER_BLOCK / 2);
    CHECK(sw.phase == ROMSWITCH_MENU && menu_run_state()->start_idx == 1);
    run_t o = run((ev_t[]){KEY(0x4d), KEY(0x44)}, 2);   // Down, Return: entry 2 once
    CHECK(o.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(2));
    CHECK(rom_store_selected(sw.entries, sw.count) == 0);

    open_banner(34);   // the button, then a reset during the banner's restore: the choice stands, the menu opens
    reset_restore_at = 500;
    CHECK(run((ev_t[]){RCLICK}, 1).result == 'X');
    hold_reset(200);
    CHECK(sw.phase == ROMSWITCH_SHOWING && sw.next == 1 && P(MP_STATUS) == MENU_ST_RESTORE);
    cpu_entry();
    CHECK(run(NULL, 0).result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN));
    bus(BANNER_BLOCK / 2);
    CHECK(sw.phase == ROMSWITCH_MENU && menu_run_state()->start_idx == 1);
    CHECK(run((ev_t[]){KEY(0x45)}, 1).result == MENU_RES_PASS && serving(0) && !memcmp(ram, orig, MENU_LEN));

    open_banner(35);   // a left click on the banner does nothing (no pointer); the countdown then boots entry 1
    run_t o3 = run((ev_t[]){CLICK(100, 30)}, 1);
    CHECK(o3.result == MENU_RES_PASS && snap.action == MA_BOOT && snap.clicks == 0 && serving(1));
}

static void t_banner_key_survives_a_gap_in_sampling(void) {
    // The adapter away from the bus (a link frame) or seeing a read twice: the channel's handshake makes it slower,
    // never wrong: each key acted on once.
    open_banner(37);
    miss_pct = 60;
    run_t o = run((ev_t[]){KEY(0x4d), KEY(0x4c), KEY(0x4d), KEY(0x45)}, 4);   // Down, Up, Down, Esc: the current one
    CHECK(o.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && o.synced);
    CHECK(snap.keys == 4 && snap.redraws == 4 && serving(0) && sw.cancels == 1 && rom_store_selected(sw.entries, sw.count) == 0);
    open_banner(38);
    twice = true;
    run_t o2 = run((ev_t[]){KEY(0x03), KEY(0x44)}, 2);   // 3, Return
    CHECK(o2.result == MENU_RES_PASS && serving(2) && snap.keys == 2 && snap.dups >= snap.bytes);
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

// A config (countdown off) hiding the entries in mask (bit i: sw.entries[i]); stored as MENU_SET would.
static void store_hidden(uint32_t mask) {
    menu_config_t c;
    menu_config_defaults(&c);
    c.countdown = 0;
    for (int i = 0; i < sw.count; i++)
        if (mask & 1u << i) c.item[c.n++] = (menu_item_t){sw.entries[i].crc32, sw.entries[i].size, MENU_FLAG_HIDDEN, "", ""};
    uint8_t b[MENU_BUF_SIZE];
    uint32_t len = menu_config_build(&c, b, sizeof b);
    CHECK(len && menu_config_save(b, len));
    romswitch_menu_changed(&sw);   // as link.c does after a MENU_SET commit
}

extern uint32_t wifirom_sim_xip_flushes, wifirom_sim_crc_bytes;

static void t_banner_keys_never_recheck_the_config(void) {
    // A key is handled inside the channel's ACK: it must not re-validate the config record (an XIP flush and two CRC-32
    // passes, ~1 ms each). The banner's model works on the masks romswitch worked out when the program started: no
    // flush, no CRC, whatever the key.
    setup(41, -1);
    store_hidden(1u << 2);   // entry 2 hidden: the masks come from a real blob
    CHECK(romswitch_trap(&sw, -1, true));
    CHECK(catch_cpu(0x1000));
    CHECK(sw.phase == ROMSWITCH_SHOWING && sw.next == 1);
    cpu_t c = {0};
    backup(&c);
    uint32_t fl = wifirom_sim_xip_flushes, cb = wifirom_sim_crc_bytes;
    static const uint8_t keys[] = {0x4d, 0x4c, 0x4e, 0x4f, 0x02, 0x01, 0x03, 0x1d, 0x0a};
    for (unsigned k = 0; k < sizeof keys; k++) ev_key(&c, keys[k]);
    CHECK(wifirom_sim_xip_flushes == fl && wifirom_sim_crc_bytes == cb);
    // ...and the hiding still holds: Down from entry 1 skips the hidden 2 and wraps round to 0
    ev_key(&c, 0x02);   // 2: the second listed, entry 1
    CHECK(menu_run_state()->b.next == 1);
    ev_key(&c, 0x4d);
    CHECK(menu_run_state()->b.next == 0);
    ev_key(&c, 0x03);   // only two listed: 3 does nothing
    CHECK(menu_run_state()->b.next == 0 && menu_banner_count(&menu_run_state()->b) == 2);
    CHECK(send(&c, MENU_EV_KEY) && send(&c, 0x44) && P(MP_STATUS) == MENU_ST_DONE);
    CHECK(restore_and_leave(&c) == MENU_RES_PASS && serving(0) && !memcmp(ram, orig, MENU_LEN));
}

static void t_banner_lists_the_running_image_even_hidden(void) {
    // The running image is always listed (as the default is): hidden applies only to images that are neither. Entry 1
    // made the default while entry 0 runs, and entry 0 hidden: the banner still counts 3, and 1 picks entry 0.
    setup(42, -1);
    CHECK(rom_store_select(&sw.entries[1]));
    store_hidden(1u << 0);
    CHECK(romswitch_trap(&sw, -1, true));
    CHECK(catch_cpu(0x1000));
    CHECK(sw.phase == ROMSWITCH_SHOWING);
    cpu_t c = {0};
    backup(&c);
    ev_key(&c, 0x03);
    CHECK(menu_run_state()->b.next == 2 && menu_banner_count(&menu_run_state()->b) == 3);   // three listed
    ev_key(&c, 0x01);
    CHECK(menu_run_state()->b.next == 0);   // the first listed is the running image
    // the menu the same (menu_model.c): its rows are the banner's
    CHECK(send(&c, MENU_EV_KEY) && send(&c, BANNER_KEY_HELP) && P(MP_STATUS) == MENU_ST_DONE);
    CHECK(restore_and_leave(&c) == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN));
    bus(BANNER_BLOCK / 2);
    CHECK(sw.phase == ROMSWITCH_MENU);
    run_t o = run((ev_t[]){KEY(0x45)}, 1);
    CHECK(o.result == MENU_RES_PASS && snap.m.nrows == 4 && snap.m.row[0] == 0);   // (and the ROM: folder)
    CHECK(snap.m.row[3] == MENU_ROW_FOLDER);
}

static void t_os_in_the_block_before_the_catch(void) {
    // A RESTART 0xff while the OS runs: until the CPU is caught the whole table is the trap's field, the block too.
    // An OS fetch there (Kickstart code at $FFE000-$FFEBFF) finds bra.s *, never menu code, and doesn't count as the
    // menu starting; looping there it isn't caught either (the catch code can't go in the block).
    setup(43, -1);
    CHECK(romswitch_menu(&sw, false, sw.current));
    bool field = true;
    for (uint32_t w = BANNER_BLOCK / 2; w < (BANNER_BLOCK + BANNER_BLOCK_SIZE) / 2; w++) field &= table[w] == 0x60fe;
    CHECK(field);
    for (uint32_t k = 0; k < 64; k++) bus(BANNER_BLOCK / 2 + k * 7);   // fetches all over the block
    for (int t = 0; t < 500; t++) { bus(BANNER_BLOCK / 2 + 0x30); bus(BANNER_BLOCK / 2 + 0x31); }   // a loop in it
    CHECK(sw.phase == ROMSWITCH_TRAP && sw.catches == 0);
    field = true;
    for (uint32_t w = BANNER_BLOCK / 2; w < (BANNER_BLOCK + BANNER_BLOCK_SIZE) / 2; w++) field &= table[w] == 0x60fe;
    CHECK(field);
    // ...then the OS comes round to a loop elsewhere: caught; the menu goes in once it is parked, and runs
    CHECK(catch_cpu(0x2345) && sw.phase == ROMSWITCH_MENU && sw.catches == 1);
    for (int i = 0; i < 4; i++) CHECK(table[i] == menu_head[i]);
    run_t o = run((ev_t[]){KEY(0x45)}, 1);
    CHECK(o.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(0));
}

static void t_banner_trap_entry_fetch_missed(void) {
    // A RESTART 0xfc on the adapter: sampling misses the program entry's single fetch and sees its next words first.
    // The banner still counts as running (SHOWING), so the trap's 3 s timeout doesn't pull the table from under it.
    setup(45, -1);
    CHECK(romswitch_trap(&sw, -1, true));
    CHECK(block_is_field());   // the program goes in only once the CPU is caught and parked, as the menu's
    uint32_t at = catch_at(0x1000);
    CHECK(at != ~0u && table[at + 2] == 0x60fe);
    bus(at); bus(at + 1);   // move.w #$2700,sr
    for (int t = 0; t < 1000 && table[at + 2] == 0x60fe; t++) { bus(at + 2); bus(at + 3); }   // parked
    CHECK(table[at + 2] == 0x4e71 && P(MP_MODE) == MENU_MODE_BANNER && P(MP_LEN) == BANNER_HR_LEN);
    for (uint32_t k = 2; k < 7; k++) bus(at + k);   // nop, reset, jmp entry
    bus(BANNER_BLOCK / 2 + 1); bus(BANNER_BLOCK / 2 + 2);   // the entry word's fetch not seen
    CHECK(sw.phase == ROMSWITCH_SHOWING && sw.next == 1 && menu_run_state()->mode == MENU_MODE_BANNER);
    run_t o = run((ev_t[]){KEY(0x44)}, 1);
    CHECK(o.result == MENU_RES_PASS && serving(1) && !memcmp(ram, orig, MENU_LEN));
}

static void t_caught_in_user_mode_menu_waits(void) {
    // A RESTART 0xff with a program running in user mode: caught, its move.w #$2700,sr is a privilege violation. The
    // menu isn't in the block yet (only a CPU parked after the move puts it there): an exception or interrupt handler
    // in the block, run then, finds the field, never menu code from its middle.
    setup(44, -1);
    CHECK(romswitch_menu(&sw, false, sw.current));
    uint32_t at = catch_at(0x1000);
    CHECK(at != ~0u && sw.catches == 1 && table[at + 2] == 0x60fe);
    bus(at); bus(at + 1); bus(at + 2);   // the move and its prefetch: a privilege violation
    for (int t = 0; t < 500; t++) { bus(BANNER_BLOCK / 2 + 0x40); bus(BANNER_BLOCK / 2 + 0x41); }   // a handler there
    CHECK(sw.phase == ROMSWITCH_TRAP && block_is_field() && table[at + 2] == 0x60fe);
    bus(0x3000);   // its handler elsewhere, in supervisor mode: caught again, the menu goes in once it is parked
    CHECK(catch_cpu(0x3000) && sw.phase == ROMSWITCH_MENU && sw.catches == 2);
    for (int i = 0; i < 4; i++) CHECK(table[i] == menu_head[i]);
    run_t o = run((ev_t[]){KEY(0x45)}, 1);
    CHECK(o.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(0));
}

// ---- the link while the menu (or the banner) shows

static link_buf_t lb;
link_stub_dma_t link_stub_dma;
bool link_stub_ncs = true, link_stub_ready;
// link.c's firmware slots (fw_slot.c) are linked in but never given here (link_fw_init): their hardware, unused.
void fw_hw_watchdog_start(uint32_t ms) { (void)ms; }
void fw_hw_watchdog_feed(void) {}
void fw_hw_watchdog_stop(void) {}
int fw_hw_reboot_flash_update(uint32_t off, uint32_t ms) { (void)off; (void)ms; return 0; }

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
    uint32_t free0 = rom_store_free();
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
    // HELLO is cheap inside the menu's loop: free is the value from before, rom_store_free not run (no store walk:
    // no XIP flush), and no config record check either
    uint32_t fl = wifirom_sim_xip_flushes, cb = wifirom_sim_crc_bytes;
    CHECK(link_call((uint8_t[]){0x01}, 1, &n) == 0);
    CHECK(wifirom_sim_xip_flushes == fl && wifirom_sim_crc_bytes == cb);
    CHECK((uint32_t)(lb.tx[4 + 22] | lb.tx[4 + 23] << 8 | lb.tx[4 + 24] << 16 | (uint32_t)lb.tx[4 + 25] << 24) == free0);
    CHECK(link_call((uint8_t[]){0x02}, 1, &n) == 0 && n == 3 + 17 * 3);   // LIST
    CHECK(link_call((uint8_t[]){0x06}, 1, &n) == 0);                      // LOG
    // MENU_GET re-checks the config record (an XIP flush, two CRC passes): BUSY while the menu runs, nothing checked
    CHECK(link_call((uint8_t[]){0x0B, 0, 0}, 3, &n) == 7 && n == 0);
    CHECK(wifirom_sim_xip_flushes == fl && wifirom_sim_crc_bytes == cb);
    uint8_t rd_req[15] = {0x09};
    for (int i = 0; i < 4; i++) { rd_req[1 + i] = (uint8_t)(sw.entries[1].crc32 >> (8 * i)); rd_req[5 + i] = (uint8_t)(K256 >> (8 * i)); }
    rd_req[13] = 16;
    CHECK(link_call(rd_req, 15, &n) == 0 && n == 16 && !memcmp(lb.tx + 4, img[1], 16));   // READ
    // Everything that would change the store, the settings or the table: BUSY, and nothing changes.
    static const uint8_t busy_reqs[][10] = {{0x03, 1}, {0x04, 1}, {0x05, 0}, {0x07, 0xff}, {0x07, 1}, {0x08, 0, 0},
                                            {0x0A, 0, 0, 4, 0, 1, 2, 3, 4}, {0x10, 0, 0, 4, 0, 1, 2, 3, 4}, {0x11, 0},
                                            {0x12}, {0x13, 0, 4}, {0x14, 0}, {0x15}, {0x16}, {0x17}};   // and FW_* (proto 6, FW_INFO 7)
    static const uint8_t busy_len[] = {2, 2, 2, 2, 2, 3, 9, 9, 2, 1, 3, 2, 1, 1, 1};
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
    CHECK(link_call((uint8_t[]){0x0B, 0, 0}, 3, &n) == 0 && n == 2 + cfg_len0);   // MENU_GET
    CHECK(link_call((uint8_t[]){0x03, 2}, 2, &n) == 0 && rom_store_selected(sw.entries, sw.count) == 2);

    open_banner(36);   // the banner showing: the same
    link_init(&lb, &sw);
    CHECK(link_call((uint8_t[]){0x01}, 1, &n) == 0 && lb.tx[4 + 5] == ROMSWITCH_SHOWING);
    CHECK(link_call((uint8_t[]){0x03, 2}, 2, &n) == 7 && rom_store_selected(sw.entries, sw.count) == 0);
}


// ---- the start-up check (banner/peek.S): a trigger held at a power-on or reset opens the menu; a ROM key boots once

#define FINAL_IDX (BANNER_FINAL / 2)
#define BLOCK_IDX (BANNER_BLOCK / 2)
#define PK_IDX    (PEEK_PARAMS / 2)
#define SAY_IDX   (PEEK_SAY / 2)
#define GRACE_US (PEEK_HELP_GRACE_LINES * 64u)   // the grace after the stream's end, for a USB converter's presses
#define PC_IDX    ((0xFC00D2u & 0x7ffffu) / 2)   // the test images' reset PC, as a table word (setup)

// What is held as the Amiga starts, and what goes wrong.
typedef struct {
    bool rmb;               // the right mouse button, ...
    uint32_t rmb_from_us;   // ... from this long after the reset
    uint32_t rmb_until_us;  // ... until this long after it (0: on): a pot line still charging reads as pressed
    bool lmb;               // the left mouse button, ...
    uint32_t lmb_from_us;   // ... from this long after the reset
    uint32_t lmb_until_us;  // ... until this long after it (0: on)
    const uint8_t *keys;    // the keyboard's power-up stream (raw codes: $FD, the keys held, $FE), ...
    int nkeys;
    uint32_t gap_us;        // ... a byte every gap_us from the reset (each answered by the check's handshake)
    bool deaf;              // the adapter misses every read of the check's "menu" answer
    bool stuck;             // the check never gets to FINAL (a broken check)
    uint32_t stop_us;       // a reset stops the CPU this long after it started (0: never)
} hold_t;
static hold_t held;
static int handshakes;      // key bytes the check answered
static bool parked_seen;    // the CPU found bra.s * at its reset PC
static uint8_t phase_in_check;   // romswitch's phase while the check ran
static uint64_t t_cpu, boot_us;  // the reset's first read; then the time to the image's first instruction

static bool stopped(void) { return held.stop_us && now_us - t_cpu >= held.stop_us; }
static bool rmb_down(void) {
    return held.rmb && now_us - t_cpu >= held.rmb_from_us && (!held.rmb_until_us || now_us - t_cpu < held.rmb_until_us);
}
static bool lmb_down(void) {
    return held.lmb && now_us - t_cpu >= held.lmb_from_us && (!held.lmb_until_us || now_us - t_cpu < held.lmb_until_us);
}
// One read by the CPU: the word as it got it (the adapter reacts to the read after it).
static uint16_t fetch(uint32_t idx) { uint16_t w = table[idx]; bus(idx); return w; }
static void spin_us(uint32_t us) { for (uint32_t i = 0; i < us / 2; i++) fetch(BLOCK_IDX + 0x10); }

// peek.S's LOOK: the buttons the trigger names that read down now, and again ~1 ms later: PEEK_SAY_RMB / _LMB, or 0.
static int look(uint16_t trig) {
    int down = ((trig & PEEK_TRIG_RMB) && rmb_down() ? PEEK_TRIG_RMB : 0) | ((trig & PEEK_TRIG_LMB) && lmb_down() ? PEEK_TRIG_LMB : 0);
    if (!down) return 0;
    spin_us(PEEK_RMB_SETTLE_LINES * 64);   // down: a second look ~1 ms later must agree
    if ((down & PEEK_TRIG_RMB) && rmb_down()) return PEEK_SAY_RMB;
    if ((down & PEEK_TRIG_LMB) && lmb_down()) return PEEK_SAY_LMB;
    return 0;
}

// peek.S from its entry, to FINAL ('F'); 'X' a reset stopped it, 'S' stuck.
static char peek_cpu(void) {
    phase_in_check = sw.phase;
    uint16_t trig = fetch(PK_IDX + PK_TRIGGER / 2), keys = fetch(PK_IDX + PK_KEYS / 2);
    int say = 0, romkey = 0;
    if (trig & (PEEK_TRIG_RMB | PEEK_TRIG_LMB)) {
        spin_us(PEEK_RMB_SETTLE_LINES * 64);   // POTGO set: the pin settles (16 raster lines, ~1 ms)
        say = look(trig);
    }
    if (!say && ((trig & PEEK_TRIG_KEYS) || keys)) {
        uint32_t lines = fetch(PK_IDX + PK_LINES / 2), k = 0;
        uint64_t t0 = now_us;
        bool ended = false;
        while ((now_us - t0) / 64 < lines) {
            if (stopped()) return 'X';
            if ((say = look(trig))) break;   // the buttons, two looks as before the wait
            if ((int)k < held.nkeys && now_us - t_cpu >= (uint64_t)held.gap_us * (k + 1)) {
                uint8_t c = held.keys[k++];
                handshakes++;
                spin_us(192);
                if (c == BANNER_KEY_HELP && (trig & PEEK_TRIG_HELP)) { say = PEEK_SAY_HELP; break; }
                if (c == PEEK_KEY_DEL && (trig & PEEK_TRIG_DEL)) { say = PEEK_SAY_DEL; break; }
                if (c >= PEEK_KEY_F1 && c < PEEK_KEY_F1 + PEEK_KEY_COUNT) {
                    if ((keys >> (c - PEEK_KEY_F1) & 1) && !romkey) romkey = PEEK_SAY_ROMKEY + 1 + (c - PEEK_KEY_F1);
                } else if (c == 0xfe && !ended) {   // the end: the grace for a key pressed just after it
                    ended = true;
                    t0 = now_us;
                    lines = PEEK_HELP_GRACE_LINES;
                }
                continue;
            }
            fetch(BLOCK_IDX + 0x20);   // a turn of the wait
        }
        if (!say && romkey) say = romkey;   // a ROM key, once nothing that opens the menu came
        else if (!say)
            for (int i = 0; i < BANNER_KEY_READS; i++) fetch(SAY_IDX + (ended ? PEEK_SAY_KEYS_END : PEEK_SAY_KEYS_TIMEOUT));
    }
    if (say) {   // the boot menu (or a ROM key): read the answer until the adapter acks it, or give up (the image boots)
        dead = held.deaf;
        for (int i = 0; i < PEEK_ASK_POLLS; i++) { fetch(SAY_IDX + say); if (fetch(PK_IDX + PK_ACK / 2)) break; }
        dead = false;
    }
    if (held.stuck) {
        while (!stopped() && now_us - t_cpu < (PEEK_KEY_WAIT_MS + 3000) * 1000ull) fetch(BLOCK_IDX + 0x30);
        return 'S';
    }
    return 'F';
}

// The 68000 from a reset: the vectors (words 0-3, the image's), its reset PC, and wherever that leads. 'I' the image
// runs from its reset PC (boot_us after the first read), 'M' the boot menu's entry, 'X' stopped by a reset, 'S' lost.
static char cpu_reset(void) {
    t_cpu = now_us;
    parked_seen = false;
    handshakes = 0;
    phase_in_check = 0xff;
    fetch(0);
    fetch(1);
    uint32_t pc = (uint32_t)fetch(2) << 16 | fetch(3), at = (pc & 0x7ffff) / 2;
    for (int turn = 0; turn < 100000; turn++) {
        if (stopped()) return 'X';
        uint16_t w = fetch(at);
        fetch(at + 1);   // the prefetch
        if (w == 0x60fe) { parked_seen = true; continue; }   // bra.s *
        if (w != 0x6002) { boot_us = now_us - t_cpu; return 'I'; }   // the image's own code
        // bra.s to the jmp beside the loop: into the check
        if (fetch(at + 2) != 0x4ef9) return 'S';
        uint32_t to = (uint32_t)fetch(at + 3) << 16 | fetch(at + 4);
        if (to != BANNER_ROM_BASE + BANNER_BLOCK) return 'S';
        fetch(BLOCK_IDX);
        char p = peek_cpu();
        if (p != 'F') return p;
        for (int t = 0; t < 100000 && table[MAGIC_IDX] == BANNER_MARKER; t++) {   // FINAL
            if (stopped()) return 'X';
            fetch(FINAL_IDX);
            fetch(MAGIC_IDX);
        }
        if (table[MAGIC_IDX] == BANNER_MARKER) return 'S';
        if (fetch(1) != 0x4ef9) return 'S';   // RESET + JMP (a0): $F80002
        pc = (uint32_t)fetch(2) << 16 | fetch(3);
        at = (pc & 0x7ffff) / 2;
        if (at == BLOCK_IDX) { fetch(BLOCK_IDX); return 'M'; }   // the boot menu's entry: it runs
        turn = 0;   // the image's reset PC again: its own code now
    }
    return 'S';
}

// The Amiga runs for ms (reads all over its ROM), then is held in reset for ms (no reads at all).
static void amiga_runs(int ms) {
    for (int k = 0; k < ms; k++) {
        for (int j = 0; j < 4; j++) bus(PC_IDX + 40 + (uint32_t)(j * 97));
        now_us += 1000 - 8;
        romswitch_poll(&sw);
    }
}
static void held_in_reset(int ms) { for (int k = 0; k < ms; k++) { now_us += 1000; romswitch_poll(&sw); } }

static void set_trigger(int trigger) {
    menu_config_t c;
    menu_config_defaults(&c);
    c.countdown = 0;
    c.trigger = (uint8_t)trigger;
    uint8_t b[MENU_BUF_SIZE];
    uint32_t len = menu_config_build(&c, b, sizeof b);
    CHECK(len && menu_config_save(b, len));
    romswitch_menu_changed(&sw);   // as link.c does after a MENU_SET commit
}

// Three images, entry 0 the default and running, the trigger stored (-1: no config: the default, the right button);
// the Amiga has run a while and is now held in a keyboard reset.
static void start_reset(unsigned seed, int trigger) {
    setup(seed, -1);
    if (trigger >= 0) set_trigger(trigger);
    held = (hold_t){0};
    amiga_runs(200);
    held_in_reset(600);
    auto_poll = true;
}

static void t_peek_nothing_held_boots_the_image(void) {
    start_reset(60, -1);   // no config stored: the default trigger, the right button
    CHECK(sw.peek == PEEK_WATCH && !romswitch_banner_up(&sw));   // watching: the link isn't busy meanwhile
    CHECK(serving(0));    // and the table is the image, untouched
    char r = cpu_reset();
    CHECK(r == 'I' && parked_seen && phase_in_check == ROMSWITCH_PEEK && handshakes == 0);
    CHECK(serving(0) && sw.peek == PEEK_NONE && !memcmp(ram, orig, MENU_LEN));
    CHECK(boot_us < 1200);   // the image starts about a millisecond late (the right button's pin settles)
    printf("    nothing held: the image starts %llu us after the reset's first read\n", (unsigned long long)boot_us);
    // ...and at every reset: the next one is checked too
    auto_poll = false;
    amiga_runs(4000);   // (long after: an ordinary reset, not the second of a pair)
    held_in_reset(600);
    auto_poll = true;
    CHECK(sw.peek == PEEK_WATCH && cpu_reset() == 'I' && parked_seen && serving(0));
    CHECK(rom_store_selected(sw.entries, sw.count) == 0 && sw.switches == 0);
}

static void t_peek_uncharged_pot_line_is_not_a_press(void) {
    // Every reset of every board runs the check (the trigger defaults to the right button): a pot line still charging
    // after POTGO reads as pressed for a while. Read once after ~1 ms and again ~1 ms later, it opens nothing.
    for (uint32_t until = 200; until <= 1800; until += 400) {
        start_reset(97 + until, -1);
        held.rmb = true; held.rmb_until_us = until;
        CHECK(cpu_reset() == 'I' && parked_seen && serving(0) && sw.phase == ROMSWITCH_IDLE);
    }
    // ...while a button really held, through both reads, does
    start_reset(99, -1);
    held.rmb = true; held.rmb_from_us = 0;
    CHECK(cpu_reset() == 'M');
    held.rmb = false;
    CHECK(run((ev_t[]){KEY(0x45)}, 1).result == MENU_RES_PASS && serving(0));
}

static void t_peek_right_button_opens_menu_default_highlighted(void) {
    start_reset(61, -1);
    held.rmb = true;
    CHECK(cpu_reset() == 'M');
    held.rmb = false;
    CHECK(sw.phase == ROMSWITCH_MENU && menu_run_state()->start_idx == 0 && menu_run_state()->running_idx == 0);
    run_t o = run((ev_t[]){KEY(0x45)}, 1);   // Esc: what would have booted boots
    CHECK(o.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && o.synced && snap.action == MA_CANCEL);
    CHECK(serving(0) && rom_store_selected(sw.entries, sw.count) == 0);

    // Another default, chosen while the Amiga ran (a SELECT): the reset loads it, and the menu highlights it, not the
    // image that ran before; Return on another boots that one once.
    setup(62, -1);
    held = (hold_t){0};
    amiga_runs(200);
    CHECK(rom_store_select(&sw.entries[1]));
    held_in_reset(600);
    CHECK(sw.current == 1 && serving(1));
    auto_poll = true;
    held.rmb = true;
    CHECK(cpu_reset() == 'M');
    CHECK(menu_run_state()->start_idx == 1 && menu_run_state()->running_idx == 1 && menu_run_state()->default_idx == 1);
    run_t o2 = run((ev_t[]){KEY(0x4d), KEY(0x44)}, 2);   // Down, Return: entry 2, once
    CHECK(o2.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(2));
    CHECK(rom_store_selected(sw.entries, sw.count) == 1);
}

static void t_peek_help_in_the_power_up_stream(void) {
    static const uint8_t help[] = {0xfd, 0x5f, 0xfe}, none[] = {0xfd, 0xfe}, other[] = {0xfd, 0x40, 0xfe};
    for (int trig = 0; trig <= 3; trig++) {
        // Help held: the menu with trigger 2 or 3
        start_reset(63 + (unsigned)trig, trig);
        held.keys = help; held.nkeys = 3; held.gap_us = 20000;
        char r = cpu_reset();
        CHECK(r == (trig & 2 ? 'M' : 'I'));
        CHECK(handshakes == (trig & 2 ? 2 : 0));   // the keyboard is only waited for (and answered) with Help on
        CHECK(parked_seen == (trig != 0));
        if (r == 'M') CHECK(run((ev_t[]){KEY(0x45)}, 1).result == MENU_RES_PASS);
        CHECK(serving(0) && !memcmp(ram, orig, MENU_LEN));
        // the right button held: the menu with trigger 1 or 3
        start_reset(70 + (unsigned)trig, trig);
        held.keys = none; held.nkeys = 2; held.gap_us = 20000; held.rmb = true;
        r = cpu_reset();
        CHECK(r == (trig & 1 ? 'M' : 'I'));
        if (r == 'M') { held.rmb = false; CHECK(run((ev_t[]){KEY(0x45)}, 1).result == MENU_RES_PASS); }
        CHECK(serving(0) && !memcmp(ram, orig, MENU_LEN));
    }
    // Help: another key held, the stream ends: the image boots once the grace after the $FE is over
    start_reset(80, MENU_TRIGGER_HELP);
    held.keys = other; held.nkeys = 3; held.gap_us = 30000;
    CHECK(cpu_reset() == 'I' && handshakes == 3 && serving(0));
    CHECK(boot_us >= 90000 + GRACE_US && boot_us < 95000 + GRACE_US && (sw.peek_said & 1u << PEEK_SAY_KEYS_END));
    // no stream at all (a reset that wasn't the keyboard's): it waits PEEK_KEY_WAIT_MS, then boots
    start_reset(81, MENU_TRIGGER_EITHER);
    CHECK(cpu_reset() == 'I' && handshakes == 0 && serving(0));
    CHECK(boot_us >= PEEK_KEY_WAIT_MS * 1000u && boot_us < PEEK_KEY_WAIT_MS * 1000u + 5000u);
    CHECK(sw.peek_said & 1u << PEEK_SAY_KEYS_TIMEOUT);
    // the right button pressed while it waits for the stream (trigger 3): the menu, there and then
    start_reset(82, MENU_TRIGGER_EITHER);
    held.keys = none; held.nkeys = 2; held.gap_us = 300000;
    held.rmb = true; held.rmb_from_us = 50000;
    CHECK(cpu_reset() == 'M' && handshakes == 0 && now_us - t_cpu < 60000);
    CHECK(run((ev_t[]){KEY(0x45)}, 1).result == MENU_RES_PASS && serving(0) && !memcmp(ram, orig, MENU_LEN));
}


// Every trigger bit set (0-15) against each input held: the right button, Help, the left button, Del. The menu opens
// only for an input whose bit is set; the keyboard is only waited for with Help or Del on (no ROM keys here).
static void t_peek_each_trigger(void) {
    static const uint8_t help[] = {0xfd, 0x5f, 0xfe}, del[] = {0xfd, 0x46, 0xfe};
    static const int bit[4] = {MENU_TRIGGER_RMB, MENU_TRIGGER_HELP, MENU_TRIGGER_LMB, MENU_TRIGGER_DEL};
    for (int trig = 0; trig <= MENU_TRIGGER_ALL; trig++)
        for (int in = 0; in < 4; in++) {
            start_reset(400 + (unsigned)(trig * 4 + in), trig);
            if (in == 0) held.rmb = true;
            if (in == 2) held.lmb = true;
            if (in == 1) { held.keys = help; held.nkeys = 3; held.gap_us = 20000; }
            if (in == 3) { held.keys = del; held.nkeys = 3; held.gap_us = 20000; }
            char r = cpu_reset();
            bool menu = trig & bit[in], kb = trig & MENU_TRIGGER_KEYS;
            CHECK(r == (menu ? 'M' : 'I'));
            CHECK(parked_seen == (trig != 0));
            if (in == 1 || in == 3) CHECK(handshakes == (kb ? (menu ? 2 : 3) : 0));
            else if (menu) CHECK(handshakes == 0);   // a button: at the first look, before any keyboard wait
            if (!menu && !kb) CHECK(boot_us < 1200 && handshakes == 0);   // buttons only: no keyboard wait
            if (r == 'M') {
                held.rmb = held.lmb = false;
                CHECK(run((ev_t[]){KEY(0x45)}, 1).result == MENU_RES_PASS);
            }
            CHECK(serving(0) && !memcmp(ram, orig, MENU_LEN) && rom_store_selected(sw.entries, sw.count) == 0);
        }
    // the left button: two looks ~1 ms apart, as the right one (pressed only after the first: nothing)
    start_reset(470, MENU_TRIGGER_LMB);
    held.lmb = true; held.lmb_from_us = 1500;
    CHECK(cpu_reset() == 'I' && boot_us < 1200 && serving(0));
    // During the keyboard wait a button counts only if down at two looks ~1 ms apart: a blip opens nothing
    static const uint8_t ends[] = {0xfd, 0xfe};
    for (int b = 0; b < 2; b++) {
        start_reset(473 + (unsigned)b, (b ? MENU_TRIGGER_LMB : MENU_TRIGGER_RMB) | MENU_TRIGGER_HELP);
        held.keys = ends; held.nkeys = 2; held.gap_us = 300000;
        if (b) { held.lmb = true; held.lmb_from_us = 50000; held.lmb_until_us = 50500; }
        else { held.rmb = true; held.rmb_from_us = 50000; held.rmb_until_us = 50500; }
        CHECK(cpu_reset() == 'I' && handshakes == 2 && serving(0));
    }
    // ...and it counts while the keyboard is waited for (Help on too), there and then
    start_reset(471, MENU_TRIGGER_LMB | MENU_TRIGGER_HELP);
    static const uint8_t none[] = {0xfd, 0xfe};
    held.keys = none; held.nkeys = 2; held.gap_us = 300000;
    held.lmb = true; held.lmb_from_us = 50000;
    CHECK(cpu_reset() == 'M' && handshakes == 0 && now_us - t_cpu < 60000);
    held.lmb = false;
    CHECK(run((ev_t[]){KEY(0x45)}, 1).result == MENU_RES_PASS && serving(0));
    // Del pressed in the grace after the stream's end (a USB converter sends no held keys in the stream)
    start_reset(472, MENU_TRIGGER_DEL);
    static const uint8_t del_late[] = {0xfd, 0xfe, 0x46};
    held.keys = del_late; held.nkeys = 3; held.gap_us = 20000;
    CHECK(cpu_reset() == 'M' && handshakes == 3);
    CHECK(run((ev_t[]){KEY(0x45)}, 1).result == MENU_RES_PASS && serving(0));
}

// The trigger and the start-up keys: key[i] (0 none, 1-10 F1-F10) on entry i's item; gone (0 none) on an item naming
// an image that isn't on the board.
static void set_keys(int trigger, const int key[3], int gone) {
    menu_config_t c;
    menu_config_defaults(&c);
    c.countdown = 0;
    c.trigger = (uint8_t)trigger;
    for (int i = 0; i < 3; i++)
        if (key[i]) c.item[c.n++] = (menu_item_t){.crc = sw.entries[i].crc32, .size = sw.entries[i].size,
                                                  .flags = (uint8_t)(key[i] << MENU_FLAG_KEY_SHIFT), .name = "k"};
    if (gone) c.item[c.n++] = (menu_item_t){.crc = 0xdeadbeefu, .size = K256, .flags = (uint8_t)(gone << MENU_FLAG_KEY_SHIFT),
                                            .name = "gone"};
    uint8_t b[MENU_BUF_SIZE];
    uint32_t len = menu_config_build(&c, b, sizeof b);
    CHECK(len && menu_config_save(b, len));
    romswitch_menu_changed(&sw);
}

static void start_keys(unsigned seed, int trigger, int k0, int k1, int k2, int gone) {
    setup(seed, -1);
    set_keys(trigger, (const int[3]){k0, k1, k2}, gone);
    held = (hold_t){0};
    amiga_runs(200);
    held_in_reset(600);
    auto_poll = true;
}

// After a boot: the Amiga runs a while, then an ordinary reset with nothing held.
static char next_plain_reset(void) {
    auto_poll = false;
    amiga_runs(4000);
    held_in_reset(600);
    auto_poll = true;
    held = (hold_t){0};
    return cpu_reset();
}

static void t_peek_rom_key_boots_once(void) {
    // F3 on entry 2, held as the keyboard powers up (in its stream): entry 2 boots, once; the default stays entry 0.
    static const uint8_t f3[] = {0xfd, 0x52, 0xfe};
    start_keys(500, MENU_TRIGGER_RMB, 0, 0, 3, 0);
    CHECK(sw.peek == PEEK_WATCH && (sw.peek_trigger >> 16) == 1u << 2);   // PK_KEYS: F3
    held.keys = f3; held.nkeys = 3; held.gap_us = 20000;
    CHECK(cpu_reset() == 'I' && handshakes == 3 && serving(2));
    CHECK(boot_us >= 60000 + GRACE_US && boot_us < 66000 + GRACE_US);   // (the grace: Help, Del or a button could still come)
    CHECK(rom_store_selected(sw.entries, sw.count) == 0 && !memcmp(ram, orig, MENU_LEN));
    printf("    F3 held: entry 2 boots once, %llu us after the reset's first read\n", (unsigned long long)boot_us);
    CHECK(next_plain_reset() == 'I' && serving(0));   // the next reset: the default again
    // A USB converter: no held keys in the stream, F3 as a press just after its end (in the grace)
    static const uint8_t f3_late[] = {0xfd, 0xfe, 0x52};
    start_keys(501, MENU_TRIGGER_RMB, 0, 0, 3, 0);
    held.keys = f3_late; held.nkeys = 3; held.gap_us = 20000;
    CHECK(cpu_reset() == 'I' && serving(2) && rom_store_selected(sw.entries, sw.count) == 0);
    // ...but after the grace: too late, the default boots
    static const uint8_t f3_later[] = {0xfd, 0xfe, 0x00, 0x52};
    start_keys(502, MENU_TRIGGER_RMB, 0, 0, 3, 0);
    held.keys = f3_later; held.nkeys = 4; held.gap_us = 300000;
    CHECK(cpu_reset() == 'I' && handshakes == 3 && serving(0));
    // Keys on all three; the first held counts (F10 then F2); the trigger off: the check still runs, for the keys
    static const uint8_t f10f2[] = {0xfd, 0x59, 0x51, 0xfe};
    start_keys(503, MENU_TRIGGER_OFF, 1, 2, 10, 0);
    CHECK(sw.peek == PEEK_WATCH && (sw.peek_trigger >> 16) == (2u | 1u << 9));   // (F1 is the running image's: not watched)
    held.keys = f10f2; held.nkeys = 4; held.gap_us = 20000; held.rmb = true;   // (the right button isn't a trigger now)
    CHECK(cpu_reset() == 'I' && parked_seen && serving(2) && rom_store_selected(sw.entries, sw.count) == 0);
    static const uint8_t f10[] = {0xfd, 0x59, 0xfe};
    start_keys(504, MENU_TRIGGER_OFF, 1, 2, 10, 0);
    held.keys = f10; held.nkeys = 3; held.gap_us = 20000;
    CHECK(cpu_reset() == 'I' && serving(2));
    // the running image's key: not watched (it would change nothing), so it boots as it would have
    static const uint8_t f1[] = {0xfd, 0x50, 0xfe};
    start_keys(505, MENU_TRIGGER_OFF, 1, 2, 10, 0);
    CHECK((sw.peek_trigger >> 16) == (2u | 1u << 9));
    held.keys = f1; held.nkeys = 3; held.gap_us = 20000;
    CHECK(cpu_reset() == 'I' && serving(0));
    // ...and with no other key, no keyboard wait just for it (the right button the only trigger), or no check at all
    start_keys(508, MENU_TRIGGER_RMB, 1, 0, 0, 0);
    CHECK(sw.peek == PEEK_WATCH && (sw.peek_trigger >> 16) == 0);
    held.keys = f1; held.nkeys = 3; held.gap_us = 20000;
    CHECK(cpu_reset() == 'I' && handshakes == 0 && boot_us < 1200 && serving(0));
    start_keys(509, MENU_TRIGGER_OFF, 1, 0, 0, 0);
    CHECK(sw.peek == PEEK_NONE);
    // a key with no ROM (F4): nothing
    static const uint8_t f4[] = {0xfd, 0x53, 0xfe};
    start_keys(506, MENU_TRIGGER_OFF, 1, 2, 10, 0);
    held.keys = f4; held.nkeys = 3; held.gap_us = 20000;
    CHECK(cpu_reset() == 'I' && handshakes == 3 && serving(0));
    // at power-on too
    setup(507, -1);
    set_keys(MENU_TRIGGER_RMB, (const int[3]){0, 7, 0}, 0);
    held = (hold_t){0};
    romswitch_power_on(&sw);
    CHECK(sw.peek == PEEK_WATCH);
    auto_poll = true;
    static const uint8_t f7[] = {0xfd, 0x56, 0xfe};
    held.keys = f7; held.nkeys = 3; held.gap_us = 20000;
    CHECK(cpu_reset() == 'I' && serving(1) && rom_store_selected(sw.entries, sw.count) == 0);
}

static void t_peek_menu_wins_over_a_rom_key(void) {
    // F3 and Help both held (Help a trigger): the menu, the default highlighted
    static const uint8_t f3_help[] = {0xfd, 0x52, 0x5f, 0xfe}, f3[] = {0xfd, 0x52, 0xfe};
    start_keys(510, MENU_TRIGGER_HELP, 0, 0, 3, 0);
    held.keys = f3_help; held.nkeys = 4; held.gap_us = 20000;
    CHECK(cpu_reset() == 'M' && menu_run_state()->start_idx == 0);
    CHECK(run((ev_t[]){KEY(0x45)}, 1).result == MENU_RES_PASS && serving(0) && !memcmp(ram, orig, MENU_LEN));
    // ...Help pressed after F3, in the grace (a USB converter)
    static const uint8_t usb[] = {0xfd, 0xfe, 0x52, 0x5f};
    start_keys(511, MENU_TRIGGER_HELP, 0, 0, 3, 0);
    held.keys = usb; held.nkeys = 4; held.gap_us = 20000;
    CHECK(cpu_reset() == 'M');
    CHECK(run((ev_t[]){KEY(0x45)}, 1).result == MENU_RES_PASS && serving(0));
    // F3 and the right button: the button, at the first look
    start_keys(512, MENU_TRIGGER_RMB, 0, 0, 3, 0);
    held.keys = f3; held.nkeys = 3; held.gap_us = 20000; held.rmb = true;
    CHECK(cpu_reset() == 'M' && handshakes == 0);
    held.rmb = false;
    CHECK(run((ev_t[]){KEY(0x45)}, 1).result == MENU_RES_PASS && serving(0));
    // ...or pressed while the keyboard is waited for, after F3 came in the stream
    start_keys(513, MENU_TRIGGER_LMB, 0, 0, 3, 0);
    held.keys = f3; held.nkeys = 3; held.gap_us = 20000; held.lmb = true; held.lmb_from_us = 200000;
    CHECK(cpu_reset() == 'M' && handshakes == 3);
    held.lmb = false;
    CHECK(run((ev_t[]){KEY(0x44)}, 1).result == MENU_RES_PASS && serving(0) && rom_store_selected(sw.entries, sw.count) == 0);
    // Del with F3, Del a trigger
    static const uint8_t f3_del[] = {0xfd, 0x52, 0x46, 0xfe};
    start_keys(514, MENU_TRIGGER_DEL, 0, 0, 3, 0);
    held.keys = f3_del; held.nkeys = 4; held.gap_us = 20000;
    CHECK(cpu_reset() == 'M');
    CHECK(run((ev_t[]){KEY(0x45)}, 1).result == MENU_RES_PASS && serving(0));
    // Help with F3 but Help not a trigger: F3
    start_keys(515, MENU_TRIGGER_RMB, 0, 0, 3, 0);
    held.keys = f3_help; held.nkeys = 4; held.gap_us = 20000;
    CHECK(cpu_reset() == 'I' && serving(2));
}

static void t_peek_rom_key_gone_is_ignored(void) {
    // F5 on an item whose image isn't on the board: no key at all (PK_KEYS 0), so with the right button the only
    // trigger there is no keyboard wait; F5 held boots the default, quickly
    static const uint8_t f5[] = {0xfd, 0x54, 0xfe};
    start_keys(520, MENU_TRIGGER_RMB, 0, 0, 0, 5);
    CHECK(sw.peek == PEEK_WATCH && (sw.peek_trigger >> 16) == 0);
    held.keys = f5; held.nkeys = 3; held.gap_us = 20000;
    CHECK(cpu_reset() == 'I' && handshakes == 0 && boot_us < 1200 && serving(0));
    // the trigger off as well: no check at all
    start_keys(521, MENU_TRIGGER_OFF, 0, 0, 0, 5);
    CHECK(sw.peek == PEEK_NONE);
    held.keys = f5; held.nkeys = 3; held.gap_us = 20000;
    CHECK(cpu_reset() == 'I' && !parked_seen && serving(0));
    // F3 on entry 2 and F5 gone: F5 held is ignored (after the stream and the grace), the default boots
    start_keys(522, MENU_TRIGGER_RMB, 0, 0, 3, 5);
    CHECK((sw.peek_trigger >> 16) == 1u << 2);
    held.keys = f5; held.nkeys = 3; held.gap_us = 20000;
    CHECK(cpu_reset() == 'I' && handshakes == 3 && serving(0));
    // two items with F3, the first naming a gone image: the first on the board counts, so F3 boots entry 2
    setup(523, -1);
    {
        menu_config_t c;
        menu_config_defaults(&c);
        c.countdown = 0;
        c.item[c.n++] = (menu_item_t){.crc = 0xdeadbeefu, .size = K256, .flags = 3u << MENU_FLAG_KEY_SHIFT, .name = "g"};
        c.item[c.n++] = (menu_item_t){.crc = sw.entries[2].crc32, .size = sw.entries[2].size, .flags = 3u << MENU_FLAG_KEY_SHIFT,
                                      .name = "k"};
        uint8_t b[MENU_BUF_SIZE];
        uint32_t len = menu_config_build(&c, b, sizeof b);
        CHECK(len && menu_config_save(b, len));
        romswitch_menu_changed(&sw);
    }
    held = (hold_t){0};
    amiga_runs(200);
    held_in_reset(600);
    auto_poll = true;
    CHECK(sw.peek == PEEK_WATCH && (sw.peek_trigger >> 16) == 1u << 2);
    static const uint8_t f3[] = {0xfd, 0x52, 0xfe};
    held.keys = f3; held.nkeys = 3; held.gap_us = 20000;
    CHECK(cpu_reset() == 'I' && handshakes == 3 && serving(2));
    // Its ROM's item gone from the config while the adapter watched (a MENU_SET meanwhile): the check still tells F3,
    // the adapter acks it at once (no ask-poll wait) and ignores it, and the default boots
    start_keys(524, MENU_TRIGGER_RMB, 0, 0, 3, 0);
    CHECK((sw.peek_trigger >> 16) == 1u << 2);
    set_keys(MENU_TRIGGER_RMB, (const int[3]){0, 0, 0}, 0);
    held.keys = f3; held.nkeys = 3; held.gap_us = 20000;
    CHECK(cpu_reset() == 'I' && serving(0) && boot_us < 66000 + GRACE_US);
    CHECK(sw.peek_said & 1u << (PEEK_SAY_ROMKEY + 3));
}

static void t_peek_mouse_only_stays_fast(void) {
    // Only buttons (no Help, no Del, no ROM keys): no keyboard wait, whatever the keyboard sends
    static const uint8_t stream[] = {0xfd, 0x52, 0x5f, 0x46, 0xfe};
    for (int trig = MENU_TRIGGER_RMB; trig <= (MENU_TRIGGER_RMB | MENU_TRIGGER_LMB); trig++) {
        if (trig & MENU_TRIGGER_KEYS) continue;
        start_keys(530 + (unsigned)trig, trig, 0, 0, 0, 0);
        held.keys = stream; held.nkeys = 5; held.gap_us = 200;
        CHECK(cpu_reset() == 'I' && handshakes == 0 && boot_us < 1200 && serving(0));
        printf("    trigger %d, nothing held: the image starts %llu us after the reset's first read\n", trig,
               (unsigned long long)boot_us);
    }
    // a ROM key set: the keyboard is waited for (the stream and its grace)
    start_keys(540, MENU_TRIGGER_RMB | MENU_TRIGGER_LMB, 0, 4, 0, 0);
    static const uint8_t none[] = {0xfd, 0xfe};
    held.keys = none; held.nkeys = 2; held.gap_us = 20000;
    CHECK(cpu_reset() == 'I' && handshakes == 2 && boot_us >= 40000 + GRACE_US && serving(0));
}

static void t_peek_trigger_off_never_served(void) {
    start_reset(83, MENU_TRIGGER_OFF);
    CHECK(sw.peek == PEEK_NONE && serving(0));
    held.rmb = true;
    CHECK(cpu_reset() == 'I' && !parked_seen && phase_in_check == 0xff && boot_us < 20);
    CHECK(serving(0) && sw.phase == ROMSWITCH_IDLE);
    romswitch_power_on(&sw);   // at a power-on neither
    CHECK(sw.peek == PEEK_NONE);
}

static void t_peek_quick_switch_keeps_priority(void) {
    // Two resets in a row (the quick switch): the first is checked (nothing held), the second opens the banner.
    start_reset(84, -1);
    CHECK(cpu_reset() == 'I');
    auto_poll = false;
    amiga_runs(300);
    held_in_reset(150);
    CHECK(sw.phase == ROMSWITCH_ARMED && sw.peek == PEEK_NONE);
    for (int i = 0; i < 4; i++) CHECK(table[i] == menu_head[i]);
    CHECK(P(MP_MODE) == MENU_MODE_BANNER && P(MP_LEN) == BANNER_HR_LEN);
    held.rmb = true;   // (the right button held makes no difference: the banner, not the check)
    reads++;
    romswitch_poll(&sw);
    CHECK(sw.phase == ROMSWITCH_SHOWING);

    // The second reset comes while the check waits for the keyboard (Help, a long Ctrl+Amiga+Amiga): the check is
    // dropped, the image put back, and the banner goes in.
    start_reset(85, MENU_TRIGGER_HELP);
    // (the first reset of the pair ended just now: the check is its boot)
    held.stop_us = 200000;
    CHECK(cpu_reset() == 'X');
    CHECK(sw.phase == ROMSWITCH_PEEK);
    auto_poll = false;
    held_in_reset(150);
    CHECK(sw.phase == ROMSWITCH_ARMED && sw.peek == PEEK_NONE);
    for (int i = 0; i < 4; i++) CHECK(table[i] == menu_head[i]);
    CHECK(P(MP_MODE) == MENU_MODE_BANNER && P(MP_LEN) == BANNER_HR_LEN);
    bool image = true;   // the image's, around the banner (its reset code put back)
    for (uint32_t w = 4; w < BLOCK_IDX; w++) image &= table[w] == rom_entry_word(&sw.entries[0], w);
    CHECK(image);
}

static void t_peek_reset_while_it_runs(void) {
    // A reset while the check waits (not the second of a pair: after a power-on): dropped; the next start is checked.
    setup(86, -1);
    set_trigger(MENU_TRIGGER_HELP);
    held = (hold_t){0};
    romswitch_power_on(&sw);
    CHECK(sw.peek == PEEK_WATCH);
    auto_poll = true;
    held.stop_us = 100000;
    CHECK(cpu_reset() == 'X' && sw.phase == ROMSWITCH_PEEK);
    auto_poll = false;
    held_in_reset(200);
    CHECK(sw.phase == ROMSWITCH_IDLE && sw.peek == PEEK_NONE && serving(0));   // dropped, the image whole again
    held_in_reset(400);
    CHECK(sw.peek == PEEK_WATCH && serving(0));   // the reset itself: checked again
    auto_poll = true;
    held.stop_us = 0;
    static const uint8_t help[] = {0xfd, 0x5f, 0xfe};
    held.keys = help; held.nkeys = 3; held.gap_us = 10000;
    CHECK(cpu_reset() == 'M');
    CHECK(run((ev_t[]){KEY(0x45)}, 1).result == MENU_RES_PASS && serving(0) && !memcmp(ram, orig, MENU_LEN));
}

static void t_peek_power_on(void) {
    setup(87, -1);
    held = (hold_t){0};
    romswitch_power_on(&sw);
    CHECK(sw.peek == PEEK_WATCH && serving(0));
    auto_poll = true;
    CHECK(cpu_reset() == 'I' && parked_seen && serving(0));
    setup(88, -1);
    held = (hold_t){0};
    romswitch_power_on(&sw);
    auto_poll = true;
    held.rmb = true;
    CHECK(cpu_reset() == 'M' && menu_run_state()->start_idx == 0);
    held.rmb = false;
    CHECK(run((ev_t[]){KEY(0x44)}, 1).result == MENU_RES_PASS && serving(0) && !memcmp(ram, orig, MENU_LEN));
}

// ---- the long reset (MENU_TRIGGER_LONG, wifirom#25): Ctrl+Amiga+Amiga held 2 s opens the menu; a tap doesn't

// The Amiga held in reset for ms, the pins sampled every ms as the adapter's follow loop does (D8-D15 steady at 0xFF,
// D0-D7 flickering, /OE high), but at glitch_at ms (0: none) one sample with D8-D15 changed: an edge caught.
static void held_in_reset_sampled(int ms, int glitch_at) {
    for (int k = 1; k <= ms; k++) {
        now_us += 1000;
        romswitch_poll(&sw);
        uint32_t d = k == glitch_at ? 0x1114u : 0xff00u | (k % 25 == 0 ? 0x10u : 0);
        romswitch_bus_sample(&sw, 1u << ROMSWITCH_NOE_BIT | d);
    }
}
// A program running from RAM with the OS off for ms: no ROM reads, the data lines busy.
static void runs_from_ram(int ms) {
    for (int k = 1; k <= ms; k++) {
        now_us += 1000;
        romswitch_poll(&sw);
        romswitch_bus_sample(&sw, 1u << ROMSWITCH_NOE_BIT | (uint32_t)(k * 0x3b17u & 0xffffu));
    }
}
static void long_reset(unsigned seed, int trigger) {
    setup(seed, -1);
    set_trigger(trigger);
    held = (hold_t){0};
    amiga_runs(200);
}

static void t_peek_long_reset_hold_adjustable(void) {
    // A hold of 3 s: 2.5 s boots, 3.2 s opens the menu
    for (int ms = 2500; ms <= 3200; ms += 700) {
        setup(130 + (unsigned)ms, -1);
        menu_config_t c;
        menu_config_defaults(&c);
        c.countdown = 0;
        c.trigger = MENU_TRIGGER_LONG;
        c.hold = 30;
        uint8_t b[MENU_BUF_SIZE];
        uint32_t len = menu_config_build(&c, b, sizeof b);
        CHECK(len && b[3] == '3' && menu_config_save(b, len));
        romswitch_menu_changed(&sw);
        held = (hold_t){0};
        amiga_runs(200);
        held_in_reset_sampled(ms, 0);
        auto_poll = true;
        char r = cpu_reset();
        if (ms < 3000) CHECK(r == 'I' && serving(0) && sw.phase == ROMSWITCH_IDLE);
        else {
            CHECK(r == 'M');
            CHECK(run((ev_t[]){KEY(0x45)}, 1).result == MENU_RES_PASS && serving(0));
        }
    }
    // A hold of 1 s: 1.2 s does
    setup(134, -1);
    menu_config_t c;
    menu_config_defaults(&c);
    c.countdown = 0; c.trigger = MENU_TRIGGER_LONG; c.hold = 10;
    uint8_t b[MENU_BUF_SIZE];
    uint32_t len = menu_config_build(&c, b, sizeof b);
    CHECK(len && menu_config_save(b, len));
    romswitch_menu_changed(&sw);
    held = (hold_t){0};
    amiga_runs(200);
    held_in_reset_sampled(1200, 0);
    auto_poll = true;
    CHECK(cpu_reset() == 'M');
    CHECK(run((ev_t[]){KEY(0x45)}, 1).result == MENU_RES_PASS && serving(0));
}

static void t_peek_long_reset_opens_menu(void) {
    // Held 2 s (through the watch's recheck at 1 s: the timing carries on), every sample off the bus but one glitch
    long_reset(120, MENU_TRIGGER_LONG);
    held_in_reset_sampled(2000, 1700);
    CHECK(sw.peek == PEEK_WATCH && serving(0));
    auto_poll = true;
    CHECK(cpu_reset() == 'M' && phase_in_check == ROMSWITCH_PEEK);
    CHECK(sw.phase == ROMSWITCH_MENU && menu_run_state()->start_idx == 0);
    CHECK(run((ev_t[]){KEY(0x45)}, 1).result == MENU_RES_PASS && serving(0) && !memcmp(ram, orig, MENU_LEN));
    CHECK(rom_store_selected(sw.entries, sw.count) == 0);
    // Held 6 s with no samples at all (timed from the quiet's start), the right button in the trigger too
    long_reset(121, MENU_TRIGGER_LONG | MENU_TRIGGER_RMB);
    held_in_reset(6000);
    auto_poll = true;
    CHECK(cpu_reset() == 'M');
    CHECK(run((ev_t[]){KEY(0x44)}, 1).result == MENU_RES_PASS && serving(0));
}

static void t_peek_long_reset_tap_boots(void) {
    // A tap (0.6 s, as the keyboard; the PiKVM's is 0.5 s) and 1.4 s: the image boots, as fast as with nothing held
    for (int ms = 600; ms <= 1400; ms += 800) {
        long_reset(122 + (unsigned)ms, MENU_TRIGGER_LONG);
        held_in_reset_sampled(ms, 0);
        auto_poll = true;
        CHECK(cpu_reset() == 'I' && parked_seen && serving(0) && sw.phase == ROMSWITCH_IDLE && handshakes == 0);
        CHECK(boot_us < 1200 && !memcmp(ram, orig, MENU_LEN));
    }
    // The right button still works beside it
    long_reset(124, MENU_TRIGGER_LONG | MENU_TRIGGER_RMB);
    held_in_reset_sampled(600, 0);
    auto_poll = true;
    held.rmb = true;
    CHECK(cpu_reset() == 'M');
    held.rmb = false;
    CHECK(run((ev_t[]){KEY(0x45)}, 1).result == MENU_RES_PASS && serving(0));
    // Held 2 s with the long reset not in the trigger: nothing
    long_reset(125, MENU_TRIGGER_RMB);
    held_in_reset_sampled(2000, 0);
    auto_poll = true;
    CHECK(cpu_reset() == 'I' && serving(0) && sw.phase == ROMSWITCH_IDLE);
}

static void t_peek_long_reset_not_from_ram_quiet(void) {
    // A program ran from RAM (no ROM reads) for 3 s, then a tap: only the tap counts
    long_reset(126, MENU_TRIGGER_LONG);
    runs_from_ram(3000);
    CHECK(sw.peek == PEEK_WATCH);
    held_in_reset_sampled(600, 0);
    auto_poll = true;
    CHECK(cpu_reset() == 'I' && serving(0) && sw.phase == ROMSWITCH_IDLE);
    // ...a hold of 2 s after it does
    long_reset(127, MENU_TRIGGER_LONG);
    runs_from_ram(3000);
    held_in_reset_sampled(2000, 0);
    auto_poll = true;
    CHECK(cpu_reset() == 'M');
    CHECK(run((ev_t[]){KEY(0x45)}, 1).result == MENU_RES_PASS && serving(0));
    // A power-on isn't timed (no quiet before it to time): however long it waits, the image boots
    setup(128, -1);
    set_trigger(MENU_TRIGGER_LONG);
    held = (hold_t){0};
    romswitch_power_on(&sw);
    CHECK(sw.peek == PEEK_WATCH);
    for (int k = 0; k < 3000; k++) { now_us += 1000; romswitch_bus_sample(&sw, 1u << ROMSWITCH_NOE_BIT | 0xff00u); }
    auto_poll = true;
    CHECK(cpu_reset() == 'I' && serving(0));
}

static void t_peek_long_reset_keeps_the_quick_switch(void) {
    // Two taps: the banner, as ever (a pair's second reset is the banner's, never the check's)
    long_reset(129, MENU_TRIGGER_LONG);
    held_in_reset_sampled(600, 0);
    auto_poll = true;
    CHECK(cpu_reset() == 'I');
    auto_poll = false;
    amiga_runs(300);
    held_in_reset_sampled(600, 0);
    CHECK(sw.phase == ROMSWITCH_ARMED && sw.peek == PEEK_NONE);
}

static void t_peek_failures_boot_the_image(void) {
    // The adapter never takes the "menu" answer (missed samples): the check gives up and goes to FINAL; the image.
    start_reset(89, -1);
    held.rmb = held.deaf = true;
    CHECK(cpu_reset() == 'I' && serving(0) && !memcmp(ram, orig, MENU_LEN));
    // A check that never gets to FINAL: the adapter hands over anyway after its timeout, and doesn't serve the check
    // again (until it restarts): the next reset boots the image plainly.
    start_reset(90, -1);
    held.stuck = true;
    CHECK(cpu_reset() == 'S');
    CHECK(sw.peek_off && sw.phase == ROMSWITCH_IDLE);
    auto_poll = false;
    held_in_reset(600);
    CHECK(sw.peek == PEEK_NONE && serving(0));
    held = (hold_t){0};
    auto_poll = true;
    CHECK(cpu_reset() == 'I' && !parked_seen && serving(0));
    // The vector fetch missed (the adapter away from the bus just then): the image boots unpatched.
    start_reset(91, -1);
    dead = true;
    fetch(0); fetch(1); fetch(2); fetch(3);
    dead = false;
    CHECK(fetch(PC_IDX) == rom_entry_word(&sw.entries[0], PC_IDX) && sw.peek == PEEK_NONE && serving(0));
    // An image whose reset PC isn't in the ROM (not a Kickstart): no check.
    start_reset(92, -1);
    auto_poll = false;
    sw.peek = PEEK_NONE;
    table[2] = 0x0001;   // PC $0001xxxx
    amiga_runs(4000);
    held_in_reset(600);
    CHECK(sw.peek == PEEK_NONE);
}

static void t_peek_late_park_store(void) {
    // The adapter sees the vector fetch but its bra.s * lands after the CPU fetched the original word at the reset PC
    // (the 1.5 us race lost): the CPU runs the image's own code on, reading pc, pc+1 (as a parked CPU would), then pc+2
    // and beyond. The adapter must not take that for a parked CPU: no check in the block, the word put back, a plain boot.
    start_reset(96, -1);
    auto_poll = false;
    dead = true;   // the adapter's sampling is late: it hasn't reacted to the vector fetch yet
    fetch(0); fetch(1); fetch(2); fetch(3);
    dead = false;
    uint16_t got = table[PC_IDX];              // the CPU's fetch of its reset PC: still the image's own word
    CHECK(got == rom_entry_word(&sw.entries[0], PC_IDX));
    romswitch_read(&sw, 3);                    // ...and only now the adapter sees word 3: the park store lands late
    CHECK(sw.peek == PEEK_PARKED && table[PC_IDX] == 0x60fe);
    bus(PC_IDX); bus(PC_IDX + 1);              // samples of the CPU's reads there (instruction, prefetch)
    for (uint32_t k = 2; k < 40; k++) bus(PC_IDX + k);   // it runs on, linearly
    CHECK(sw.peek == PEEK_NONE && sw.phase == ROMSWITCH_IDLE);
    CHECK(serving(0));                         // the reset PC's word back, the block never touched
    // A parked CPU, on the other hand, is confirmed and checked as ever.
    auto_poll = false;
    amiga_runs(4000);
    held_in_reset(600);
    auto_poll = true;
    held.rmb = true;
    CHECK(cpu_reset() == 'M' && parked_seen);
}

static void t_peek_quiet_without_a_reset(void) {
    // A program running from RAM (the OS off) reads no ROM for a while, then carries on with a ROM call: the first
    // read after the quiet isn't the vector fetch, so nothing happens, and the table was never touched.
    start_reset(93, -1);
    CHECK(sw.peek == PEEK_WATCH);
    fetch(PC_IDX + 0x400);
    CHECK(sw.peek == PEEK_NONE && sw.phase == ROMSWITCH_IDLE && serving(0));
    // ...or it reads ROM words 0-3 (the ROM's header) first: the PC is patched for a moment, and put back at the next
    // read elsewhere.
    start_reset(94, -1);
    fetch(0);
    CHECK(sw.peek == PEEK_PARKED && table[PC_IDX] == 0x60fe);
    fetch(1);
    fetch(PC_IDX + 0x400);
    CHECK(sw.peek == PEEK_NONE && sw.phase == ROMSWITCH_IDLE && serving(0));
    // ...and the next real reset is checked as ever
    auto_poll = false;
    amiga_runs(4000);
    held_in_reset(600);
    auto_poll = true;
    held.rmb = true;
    CHECK(cpu_reset() == 'M');
}

static void t_peek_link_answers(void) {
    start_reset(95, MENU_TRIGGER_HELP);
    link_init(&lb, &sw);
    uint32_t n;
    CHECK(link_call((uint8_t[]){0x01}, 1, &n) == 0 && lb.tx[4 + 5] == ROMSWITCH_IDLE);   // watching: idle
    CHECK(link_call((uint8_t[]){0x03, 1}, 2, &n) == 0 && rom_store_selected(sw.entries, sw.count) == 1);
    CHECK(link_call((uint8_t[]){0x03, 0}, 2, &n) == 0);
    held.stop_us = 50000;
    CHECK(cpu_reset() == 'X' && sw.phase == ROMSWITCH_PEEK);
    CHECK(link_call((uint8_t[]){0x01}, 1, &n) == 0 && lb.tx[4 + 5] == ROMSWITCH_PEEK);   // running: busy
    CHECK(link_call((uint8_t[]){0x03, 1}, 2, &n) == 7 && rom_store_selected(sw.entries, sw.count) == 0);
    CHECK(link_call((uint8_t[]){0x0B, 0, 0}, 3, &n) == 7);   // MENU_GET too
}

// ---- boot once: once images over the link (WRITE_BEGIN's flags), gone at the next reset or power-on

// An upload as the main board makes it: WRITE_BEGIN (flags < 0: the 8-byte form older main boards send), the data
// in 1024-byte frames, WRITE_END. Returns the first failing status (0: done) and *idx, the new image's index.
static int link_upload(const uint8_t *p, uint32_t size, int flags, int *idx) {
    static uint8_t req[1 + 4 + 1024];
    uint32_t n, crc = crc32_update(0, p, size);
    req[0] = 0x10;
    for (int i = 0; i < 4; i++) { req[1 + i] = (uint8_t)(size >> (8 * i)); req[5 + i] = (uint8_t)(crc >> (8 * i)); }
    req[9] = (uint8_t)flags;
    int st = link_call(req, flags < 0 ? 9 : 10, &n);
    if (st) return st;
    for (uint32_t pos = 0; pos < size; pos += 1024) {
        uint32_t len = size - pos < 1024 ? size - pos : 1024;
        req[0] = 0x11;
        for (int i = 0; i < 4; i++) req[1 + i] = (uint8_t)(pos >> (8 * i));
        memcpy(req + 5, p + pos, len);
        if ((st = link_call(req, 5 + len, &n))) return st;
    }
    if ((st = link_call((uint8_t[]){0x12}, 1, &n))) return st;
    *idx = (int8_t)lb.tx[4];
    return 0;
}

// LIST's flags byte of image i (bit 0 Kickstart, bit 1 servable, bit 2 once), or -1; *cnt the count.
static int list_flags(int i, int *cnt) {
    uint32_t n;
    if (link_call((uint8_t[]){0x02}, 1, &n) != 0) return -1;
    *cnt = lb.tx[4];
    return i < *cnt ? lb.tx[4 + 3 + 17 * i + 16] : -1;
}

// Where an image with this payload's CRC is in the store now (a fresh scan), or -1.
static int stored(const uint8_t *p, bool *once) {
    rom_entry_t e[ROM_STORE_MAX];
    int n = rom_store_scan(e, ROM_STORE_MAX);
    uint32_t crc = crc32_update(0, p, K256);
    for (int i = 0; i < n; i++)
        if (e[i].crc32 == crc) { if (once) *once = e[i].once; return i; }
    return -1;
}

static uint8_t extra[3][K256];

static void t_link_once_upload(void) {
    setup(70, -1);
    link_init(&lb, &sw);
    uint32_t n;
    CHECK(link_call((uint8_t[]){0x01}, 1, &n) == 0 && lb.tx[4] == 9);   // HELLO: protocol 9 (3: once images; 6: FW_*; 7: staged; 8: LINKTEST; 9: NET)
    for (int i = 0; i < 3; i++) make_payload(extra[i], K256, 40, (uint16_t)(70 + i), 700u + (unsigned)i);
    int idx = -1, cnt = 0;
    bool once = false;
    CHECK(link_upload(extra[0], K256, 1, &idx) == 0 && idx == 3);   // once
    CHECK(list_flags(idx, &cnt) == (1 | 2 | 4) && cnt == 4 && sw.entries[idx].once);
    CHECK(list_flags(0, &cnt) == (1 | 2));                         // a kept one: bit 2 clear
    CHECK(stored(extra[0], &once) == 3 && once);
    CHECK(link_upload(extra[1], K256, 1, &idx) == 0);   // another once: the first one goes
    CHECK(stored(extra[0], NULL) < 0 && stored(extra[1], &once) >= 0 && once);
    CHECK(list_flags(idx, &cnt) == (1 | 2 | 4) && cnt == 4);
    CHECK(link_upload(extra[2], K256, -1, &idx) == 0);   // no flags byte, as today: kept, the once one stays
    CHECK(list_flags(idx, &cnt) == (1 | 2) && cnt == 5);
    CHECK(stored(extra[2], &once) >= 0 && !once && stored(extra[1], &once) >= 0 && once);
    CHECK(link_upload(img[0], K256, 0, &idx) == 0);   // flags 0: kept, the once one stays
    CHECK(list_flags(idx, &cnt) == (1 | 2) && cnt == 6 && stored(extra[1], NULL) >= 0);
    uint8_t bad[11] = {0x10, 0, 0, 4, 0, 1, 2, 3, 4, 2};   // an unknown flag bit: refused, nothing deleted
    CHECK(link_call(bad, 10, &n) == 2 && stored(extra[1], NULL) >= 0);
    CHECK(link_call(bad, 11, &n) == 2);   // too long
    // SELECT of the once image keeps it (Make default)
    int o = -1;
    for (int i = 0; i < sw.count; i++) if (sw.entries[i].once) o = i;
    CHECK(o >= 0 && link_call((uint8_t[]){0x03, (uint8_t)o}, 2, &n) == 0);
    CHECK(stored(extra[1], &once) >= 0 && !once && rom_store_selected(sw.entries, sw.count) == o);
}

// The trap into image i, as a link RESTART: the CPU caught, the catch code, FINAL, the image.
static bool restart_into(int i) {
    if (!romswitch_trap(&sw, i, false)) return false;
    uint32_t at = catch_at(0x1000);
    if (at == ~0u) return false;
    for (uint32_t k = 0; k < 8; k++) bus(at + k);
    banner_final();
    return serving(i);
}

static void t_once_gone_at_reset(void) {
    setup(71, -1);
    link_init(&lb, &sw);
    make_payload(extra[0], K256, 40, 80, 710);
    memcpy(extra[0] + 4, img[0] + 4, 4);   // the reset PC, as the others
    int idx = -1, cnt = 0;
    CHECK(link_upload(extra[0], K256, 1, &idx) == 0 && idx == 3);
    CHECK(restart_into(idx));   // a RESTART is not a reset: it runs, and stays
    amiga_runs(2000);
    CHECK(serving(3) && list_flags(3, &cnt) == (1 | 2 | 4) && cnt == 4 && (int8_t)lb.tx[4 + 2] == 3);
    // Boot once another while the first runs: the running one stays (a RESTART needs it), the new one is restarted into
    make_payload(extra[1], K256, 40, 82, 711);
    memcpy(extra[1] + 4, img[0] + 4, 4);
    CHECK(link_upload(extra[1], K256, 1, &idx) == 0 && idx == 4 && stored(extra[0], NULL) >= 0);
    CHECK(restart_into(idx));
    amiga_runs(2000);
    CHECK(serving(4) && list_flags(4, &cnt) == (1 | 2 | 4) && cnt == 5);
    held_in_reset(600);   // a reset: the once images go, the default boots
    CHECK(stored(extra[0], NULL) < 0 && stored(extra[1], NULL) < 0 && sw.count == 3 && serving(0));
    CHECK(rom_store_selected(sw.entries, sw.count) == 0);
    auto_poll = true;
    CHECK(cpu_reset() == 'I' && serving(0));
    auto_poll = false;
    CHECK(list_flags(0, &cnt) == (1 | 2) && cnt == 3);
}

static void t_once_gone_at_power_on(void) {
    setup(72, -1);
    make_payload(extra[0], K256, 40, 81, 720);
    CHECK(host_add_image_v(extra[0], K256, WROM_VERSION_ONCE) != HOST_ADD_FAIL);
    CHECK(romswitch_init(&sw) && sw.count == 3 && sw.current == 0 && stored(extra[0], NULL) < 0);
    // Nothing else to boot: the once image is kept (and served), not deleted.
    host_reset_flash();
    CHECK(host_add_image_v(extra[0], K256, WROM_VERSION_ONCE) != HOST_ADD_FAIL);
    CHECK(romswitch_init(&sw) && sw.count == 1 && sw.current == 0 && sw.entries[0].once);
    CHECK(romswitch_load(&sw, sw.current));
}

// ---- the ROM: folder: pages of the library over the link (HELLO's kind-2 want, LIB_PAGE), and the fetch of an entry
// not on the board (the kind-1 want: the main board uploads it as a once image while the menu shows)

static uint8_t libimg[2][K256];

// The library as the main board (the server) has it: srv_n entries in its order.
typedef struct { uint32_t crc, size; char name[33]; } srv_t;
static srv_t srv[64];
static int srv_n;

// libimg[0] "Kickstart 3.1" and libimg[1] (unnamed) not on the board; the config also names them as older webadf
// did (library items, flag bit 1: ignored now). The library: libimg[0], libimg[1], img[1] (on the board), a 1 MB ROM
// (a 16-bit board can't serve it: skipped), then dummies to 45 entries. So the cache holds libimg[0], libimg[1],
// img[1], then srv[4]... at 0, 1, 2, 3...: row k + 1 in the folder.
static void lib_setup(unsigned seed, int countdown) {
    for (int k = 0; k < 2; k++) {
        make_payload(libimg[k], K256, 40, (uint16_t)(90 + k), 900u + seed * 2 + (unsigned)k);
        memcpy(libimg[k] + 4, (const uint8_t[]){0x00, 0xfc, 0x00, 0xd2}, 4);   // the reset PC, as setup's
        setup_lib[k] = (menu_item_t){.crc = crc32_update(0, libimg[k], K256), .size = K256, .flags = MENU_FLAG_LIBRARY};
    }
    strcpy(setup_lib[0].name, "Kickstart 3.1");
    setup_nlib = 2;
    if (setup_extra) { setup(seed, countdown); CHECK(romswitch_menu(&sw, false, sw.current) && catch_cpu(0x1000)); }
    else open_menu(seed, countdown);
    setup_nlib = 0;
    link_init(&lb, &sw);
    memset(srv, 0, sizeof srv);
    srv[0] = (srv_t){setup_lib[0].crc, K256, "Kickstart 3.1"};
    srv[1] = (srv_t){setup_lib[1].crc, K256, ""};
    srv[2] = (srv_t){crc32_update(0, img[1], K256), K256, "Kickstart 1.3 (copy)"};
    srv[3] = (srv_t){0x0badbad0u, 1024u * 1024u, "too big"};
    srv_n = 45;
    for (int k = 4; k < srv_n; k++) {
        srv[k] = (srv_t){0xdead0000u + (uint32_t)k, 512u * 1024u, "lib "};
        srv[k].name[4] = (char)('0' + k / 10);
        srv[k].name[5] = (char)('0' + k % 10);
    }
}

static uint32_t le32_at(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

// HELLO's want (proto 5: after the fw string's NUL, the kind and its fields; proto 6: then the fw byte): the kind, *a
// and *b its fields. Also checks the frame's shape: what older main boards read (26 bytes, then the fw string, up to the
// NUL) is as before, and never exactly 8 bytes after the NUL (a proto-4 main board's want).
static int hello(uint32_t *a, uint32_t *b) {
    uint32_t n;
    CHECK(link_call((uint8_t[]){0x01}, 1, &n) == 0 && lb.tx[4] == 9);
    const uint8_t *p = lb.tx + 4;
    size_t fl = strlen((const char *)p + 26);
    CHECK(fl > 9 && !memcmp(p + 26, "romserve ", 9));
    const uint8_t *w = p + 26 + fl + 1;
    int kind = w[0];
    uint32_t after = n - (uint32_t)(26 + fl + 1);
    *a = *b = 0;
    if (kind == 1) { CHECK(after == 10); *a = le32_at(w + 1); *b = le32_at(w + 5); }
    else if (kind == 2) { CHECK(after == 7); *a = le32_at(w + 1); *b = w[5]; }
    else CHECK(kind == 0 && after == 2);
    CHECK(after != 8 && after != 9 && after != 6);   // nor a proto-5 main board's (kind 1: 9, kind 2: 6)
    CHECK(p[n - 1] == 3);   // the fw byte: no slots given here (link_fw_init): none, no trial, nothing waiting
    return kind;
}
// The fetch's want: crc and size (0, 0 if it isn't a fetch).
static void hello_want(uint32_t *crc, uint32_t *size) {
    if (hello(crc, size) != 1) *crc = *size = 0;
}

// LIB_PAGE of srv[off..off+cnt), saying the library has `total` entries. Returns the status.
static int lib_page_n(uint32_t total, uint32_t off, uint32_t cnt) {
    static uint8_t req[1040];
    uint32_t pos = 0, n;
    req[pos++] = 0x0C;
    for (int i = 0; i < 4; i++) req[pos++] = (uint8_t)(total >> (8 * i));
    for (int i = 0; i < 4; i++) req[pos++] = (uint8_t)(off >> (8 * i));
    req[pos++] = (uint8_t)cnt;
    for (uint32_t k = off; k < off + cnt; k++) {
        for (int i = 0; i < 4; i++) req[pos++] = (uint8_t)(srv[k].crc >> (8 * i));
        for (int i = 0; i < 4; i++) req[pos++] = (uint8_t)(srv[k].size >> (8 * i));
        uint8_t len = (uint8_t)strlen(srv[k].name);
        req[pos++] = len;
        memcpy(req + pos, srv[k].name, len);
        pos += len;
    }
    return link_call(req, pos, &n);
}
// The page the main board answers a kind-2 want with: up to `limit` entries from off.
static int lib_page(uint32_t off, uint32_t limit) {
    uint32_t cnt = off >= (uint32_t)srv_n ? 0 : (uint32_t)srv_n - off < limit ? (uint32_t)srv_n - off : limit;
    return lib_page_n((uint32_t)srv_n, off, cnt);
}

static const menu_run_t *R(void) { return menu_run_state(); }

// Into the folder (4: the ROM: row, after the three images; Return), and its first page answered and taken in.
static void folder(cpu_t *c) {
    uint32_t a, b;
    ev_key(c, 0x04);
    CHECK(menu_row_kind(&R()->m, R()->m.hl) == MENU_RK_FOLDER);
    ev_key(c, 0x44);
    CHECK(R()->m.in_folder && hello(&a, &b) == 2 && a == 0 && b == 20);
    CHECK(lib_page(0, 20) == 0);
    ev_tick(c, 160);
    CHECK(R()->m.lib_n == 19 && R()->l_skipped == 1 && R()->m.hl == 0);   // the 1 MB one skipped
}

static void t_folder_pages(void) {
    lib_setup(79, 0);
    cpu_t c = {0};
    backup(&c);
    uint32_t a, b;
    // The top level: the three images and ROM:; the config's library items (older webadf) are not rows.
    CHECK(R()->m.nrows == 4 && R()->m.lib && menu_row_kind(&R()->m, 3) == MENU_RK_FOLDER);
    CHECK(hello(&a, &b) == 0);
    CHECK(lib_page(0, 20) == 7);                     // nothing asked for: refused, nothing taken
    ev_key(&c, 0x04);
    int lines = ev_key(&c, 0x44);                   // in: Back, Loading...
    CHECK(lines > 0 && R()->m.in_folder && R()->m.nrows == 2);
    CHECK(hello(&a, &b) == 2 && a == 0 && b == 20);
    CHECK(lib_page(srv_n, 20) == 7 && lib_page(20, 20) == 7);   // another offset: refused
    uint8_t bad[1 + 9 + 9 + 3] = {0x0C, 45, 0, 0, 0, 0, 0, 0, 0, 1, 1, 2, 3, 4, 0, 0, 4, 0, 3, 'a', 'b'};
    uint32_t n;
    CHECK(link_call(bad, sizeof bad - 1, &n) == 2);  // a name cut short: refused, nothing taken
    bad[19] = 'a'; bad[20] = 0x01; bad[21] = 'c';
    CHECK(link_call(bad, sizeof bad, &n) == 2);      // a control character
    CHECK(link_call(bad, 9, &n) == 2);               // no n
    CHECK(lib_page_n((uint32_t)srv_n, 0, 21) == 2);  // more entries than the want's limit (20): refused
    CHECK(R()->l_n == 0 && R()->lp_on && R()->pages == 0);
    CHECK(lib_page(0, 20) == 0);
    CHECK(lib_page(0, 20) == 7);                     // taken once: the same page again is refused
    CHECK(hello(&a, &b) == 0);                       // no request out
    CHECK(R()->l_n == 19 && R()->m.lib_n == 0);      // into the model at the next event
    lines = ev_tick(&c, 160);
    CHECK(R()->m.lib_n == 19 && R()->m.nrows == 21 && lines > 0);
    CHECK(copied_first == MENU_ROW_Y && copied_last == MENU_ARROW_DOWN_Y + MENU_ARROW_H - 1);   // the rows from Loading...
                                                     // on, and the arrows and slider (the column from the top row)
    CHECK(R()->m.lib_total == 45 && menu_extent(&R()->m) == 46);   // sized from the total (45) before it's all in
    CHECK(!strcmp(menu_row_name(&R()->m, 1), "Kickstart 3.1") && !strcmp(menu_row_note(&R()->m, 3), "on board"));
    CHECK(!strcmp(menu_row_name(&R()->m, 4), "lib 04"));   // srv[3] (1 MB) skipped
    // Paging: a request only when the highlight is within 5 rows of the last loaded entry (row 19).
    for (int k = 0; k < 13; k++) ev_key(&c, 0x4d);
    CHECK(R()->m.hl == 13 && hello(&a, &b) == 0);
    ev_key(&c, 0x4d);
    CHECK(R()->m.hl == 14 && hello(&a, &b) == 2 && a == 20 && b == 20);
    for (int k = 0; k < 10; k++) ev_key(&c, 0x4d);  // Down to the last loaded: it stays there, Loading... below
    CHECK(R()->m.hl == 19);
    CHECK(hello(&a, &b) == 2 && a == 20);           // one request at a time, still the same
    CHECK(lib_page(20, 20) == 0);
    ev_tick(&c, 160);
    CHECK(R()->m.lib_n == 39 && R()->m.nrows == 41 && hello(&a, &b) == 0);   // row 19: far from the end now
    for (int k = 0; k < 14; k++) ev_key(&c, 0x4d);
    CHECK(R()->m.hl == 33 && hello(&a, &b) == 0);
    ev_key(&c, 0x4d);
    CHECK(R()->m.hl == 34 && hello(&a, &b) == 2 && a == 40 && b == 20);   // near the end again: the next
    CHECK(lib_page(40, 20) == 0);                    // the last 5
    ev_tick(&c, 160);
    CHECK(R()->m.lib_n == 44 && R()->m.nrows == 45 && !R()->m.lib_more && menu_lib_tail(&R()->m) == MENU_TAIL_NONE);
    CHECK(hello(&a, &b) == 0 && R()->pages == 3);
    for (int k = 0; k < 11; k++) ev_key(&c, 0x4d);
    CHECK(R()->m.hl == 44);                          // the end: the folder doesn't wrap
    CHECK(hello(&a, &b) == 0);
    // Back, and out.
    ev_key(&c, 0x45);
    CHECK(!R()->m.in_folder && R()->m.hl == 3);
    ev_key(&c, 0x45);
    CHECK(P(MP_STATUS) == MENU_ST_DONE);
    CHECK(restore_and_leave(&c) == MENU_RES_PASS && serving(0));
    CHECK(lib_page(0, 20) == 7);                     // the menu is gone: refused
}

static void t_folder_short_and_shrunk(void) {
    // A library shorter than a page; then one that shrank under the menu (an empty page short of the total): it ends.
    lib_setup(78, 0);
    srv_n = 3;
    cpu_t c = {0};
    backup(&c);
    uint32_t a, b;
    ev_key(&c, 0x04);
    ev_key(&c, 0x44);
    CHECK(hello(&a, &b) == 2 && lib_page(0, 20) == 0);
    ev_tick(&c, 160);
    CHECK(R()->m.lib_n == 3 && R()->m.nrows == 4 && menu_lib_tail(&R()->m) == MENU_TAIL_NONE && hello(&a, &b) == 0);
    ev_key(&c, 0x45);
    ev_key(&c, 0x45);
    CHECK(restore_and_leave(&c) == MENU_RES_PASS && serving(0));

    lib_setup(77, 0);
    cpu_t c2 = {0};
    backup(&c2);
    folder(&c2);
    for (int k = 0; k < 15; k++) ev_key(&c2, 0x4d);
    CHECK(hello(&a, &b) == 2 && a == 20);
    CHECK(lib_page_n(45, 20, 0) == 0);               // nothing from 20 on after all
    ev_tick(&c2, 160);
    CHECK(R()->l_total == 20 && !R()->m.lib_more && R()->m.nrows == 20 && hello(&a, &b) == 0);
    ev_key(&c2, 0x45);
    ev_key(&c2, 0x45);
    CHECK(restore_and_leave(&c2) == MENU_RES_PASS && serving(0));
}

static void t_folder_timeout_retry(void) {
    // No answer for 60 s: "Couldn't load ROM:", the want gone; Return on it retries; entering again too.
    lib_setup(76, 0);
    cpu_t c = {0};
    backup(&c);
    uint32_t a, b;
    ev_key(&c, 0x04);
    ev_key(&c, 0x44);
    CHECK(hello(&a, &b) == 2 && a == 0);
    for (int t = 0; t < 370 && !R()->m.lib_failed; t++) ev_tick(&c, 160);   // 59 s: not yet
    CHECK(!R()->m.lib_failed && R()->lp_on);
    int lines = 0;
    for (int t = 0; t < 20 && !R()->m.lib_failed; t++) lines = ev_tick(&c, 160);
    CHECK(R()->m.lib_failed && !R()->lp_on && menu_lib_tail(&R()->m) == MENU_TAIL_FAILED && lines > 0);
    CHECK(copied_first == MENU_ROW_Y + MENU_ROW_H && copied_last == MENU_ROW_Y + 2 * MENU_ROW_H - 1);   // that row only
    CHECK(hello(&a, &b) == 0 && lib_page(0, 20) == 7);   // a late answer: refused
    ev_key(&c, 0x4d);                                // onto it
    CHECK(R()->m.hl == 1);
    ev_key(&c, 0x44);                                // Return: retry
    CHECK(!R()->m.lib_failed && hello(&a, &b) == 2 && a == 0);
    for (int t = 0; t < 400 && !R()->m.lib_failed; t++) ev_tick(&c, 160);
    CHECK(R()->m.lib_failed);
    ev_key(&c, 0x45);                                // back, and in again: retried
    ev_key(&c, 0x44);
    CHECK(R()->m.in_folder && !R()->m.lib_failed && hello(&a, &b) == 2 && a == 0);
    CHECK(lib_page(0, 20) == 0);
    ev_tick(&c, 160);
    CHECK(R()->m.lib_n == 19);
    ev_key(&c, 0x45);
    ev_key(&c, 0x45);
    CHECK(P(MP_STATUS) == MENU_ST_DONE && restore_and_leave(&c) == MENU_RES_PASS && serving(0));
}

static void t_folder_on_board_boots(void) {
    // An entry on the board boots that image (no fetch); Set default on it makes that image the default.
    lib_setup(75, 0);
    cpu_t c = {0};
    backup(&c);
    uint32_t a, b;
    folder(&c);
    ev_key(&c, 0x04);                                // row 3: img[1], on the board
    CHECK(R()->m.hl == 3 && menu_chosen(&R()->m) == 1);
    ev_key(&c, 0x22);                                // D
    CHECK(R()->m.default_idx == 1);
    ev_key(&c, 0x44);
    CHECK(P(MP_STATUS) == MENU_ST_DONE && R()->chosen == 1 && R()->fetches == 0 && hello(&a, &b) == 0);
    CHECK(restore_and_leave(&c) == MENU_RES_PASS && serving(1) && sw.count == 3);
    CHECK(rom_store_selected(sw.entries, sw.count) == 1);
}

static void t_folder_32bit_none(void) {
    // A 32-bit board: no ROM: row (the library is 16-bit only).
    lib_setup(74, 0);
    wifirom_sim_role_cache = ROM_ROLE_32_HI;
    cpu_t c = {0};
    backup(&c);
    CHECK(!R()->m.lib && R()->m.ntop == 0);          // (256 KB images aren't servable in a pair either)
    wifirom_sim_role_cache = -1;
    ev_key(&c, 0x45);
    CHECK(P(MP_STATUS) == MENU_ST_DONE && restore_and_leave(&c) == MENU_RES_PASS && serving(0));
}

static int write_begin(const uint8_t *p, uint32_t crc, int flags) {
    uint8_t req[10] = {0x10};
    uint32_t n;
    for (int i = 0; i < 4; i++) { req[1 + i] = (uint8_t)(K256 >> (8 * i)); req[5 + i] = (uint8_t)(crc >> (8 * i)); }
    req[9] = (uint8_t)flags;
    (void)p;
    return link_call(req, flags < 0 ? 9 : 10, &n);
}
static int write_data(const uint8_t *p, uint32_t from, uint32_t to) {
    static uint8_t req[1 + 4 + 1024];
    uint32_t n;
    for (uint32_t pos = from; pos < to; pos += 1024) {
        uint32_t len = to - pos < 1024 ? to - pos : 1024;
        req[0] = 0x11;
        for (int i = 0; i < 4; i++) req[1 + i] = (uint8_t)(pos >> (8 * i));
        memcpy(req + 5, p + pos, len);
        int st = link_call(req, 5 + len, &n);
        if (st) return st;
    }
    return 0;
}
static int write_end(int *idx) {
    uint32_t n;
    int st = link_call((uint8_t[]){0x12}, 1, &n);
    if (!st) *idx = (int8_t)lb.tx[4];
    return st;
}

static void t_fetch_boots_once(void) {
    lib_setup(80, 0);
    cpu_t c = {0};
    backup(&c);
    uint32_t wc, ws, n;
    hello_want(&wc, &ws);
    CHECK(wc == 0 && ws == 0);                       // nothing wanted yet
    // Set default on row 1 (img[1]) first: it must survive the store changing under the menu.
    ev_key(&c, 0x4d);
    ev_key(&c, 0x22);
    folder(&c);
    ev_key(&c, 0x4d);                                // the library's 3.1
    CHECK(ev_key(&c, 0x44) > 0 && copied_first == MENU_STATUS_Y && copied_last == MENU_STATUS_Y + MENU_STATUS_H - 1);
    CHECK(P(MP_STATUS) == MENU_ST_OK && R()->m.fetch == 0 && R()->fetches == 1);   // the menu stays
    hello_want(&wc, &ws);
    CHECK(wc == setup_lib[0].crc && ws == K256);
    CHECK(ev_key(&c, 0x44) == 0 && P(MP_STATUS) == MENU_ST_OK && R()->fetches == 1);   // a second Boot: ignored
    // Still BUSY for anything else: another image, the right one but kept (no once flag), the older 8-byte form, SELECT.
    CHECK(write_begin(img[0], crc32_update(0, img[0], K256), 1) == 7);
    CHECK(write_begin(libimg[0], setup_lib[0].crc, 0) == 7 && write_begin(libimg[0], setup_lib[0].crc, -1) == 7);
    CHECK(link_call((uint8_t[]){0x03, 2}, 2, &n) == 7);
    CHECK(write_data(libimg[0], 0, 1024) == 7);      // no upload begun: BUSY, not "out of order"
    // The upload: half, a tick (the percentage on the status line only), the rest, the end.
    CHECK(write_begin(libimg[0], setup_lib[0].crc, 1) == 0);
    CHECK(write_data(libimg[0], 0, K256 / 2) == 0);
    CHECK(R()->f_bytes == K256 / 2 && R()->m.fetch_pct == -1);   // into the model at the next event
    CHECK(ev_tick(&c, 160) > 0 && copied_first == MENU_STATUS_Y && copied_last == MENU_STATUS_Y + MENU_STATUS_H - 1);
    CHECK(R()->m.fetch_pct == 50);
    CHECK(ev_tick(&c, 160) == 0);                    // no change: no redraw
    CHECK(write_data(libimg[0], K256 / 2, K256) == 0);
    int idx = -1;
    CHECK(write_end(&idx) == 0 && idx == 3);
    hello_want(&wc, &ws);
    CHECK(wc == 0 && ws == 0);                       // arrived: wanted no more
    CHECK(P(MP_STATUS) == MENU_ST_OK);               // the menu ends at its next event
    ev_tick(&c, 160);
    CHECK(P(MP_STATUS) == MENU_ST_DONE && P(MP_TARGET) == MENU_TG_BOOT);
    CHECK(R()->action == MA_BOOT && R()->chosen == 3 && R()->n == 4);
    CHECK(restore_and_leave(&c) == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN));
    CHECK(serving(3) && sw.entries[3].once && sw.entries[3].crc32 == setup_lib[0].crc);
    CHECK(rom_store_selected(sw.entries, sw.count) == 1);   // the default set in the menu: img[1], saved
    // A reset: the once image goes, the default boots.
    amiga_runs(100);
    held_in_reset(600);
    CHECK(stored(libimg[0], NULL) < 0 && sw.count == 3 && serving(1));
}

// K instead of Return: the same fetch (a once upload), the status line says "to keep", and at the hand-over the image
// is kept on the board: a reset no longer deletes it, the default still boots.
static void t_fetch_keep(void) {
    lib_setup(80, 0);
    cpu_t c = {0};
    backup(&c);
    folder(&c);
    ev_key(&c, 0x4d);                                // the library's 3.1, not on the board
    CHECK(menu_row_fetchable(&R()->m));
    CHECK(ev_key(&c, 0x27) > 0 && R()->m.fetch == 0 && R()->m.fetch_keep);
    uint32_t wc, ws;
    hello_want(&wc, &ws);
    CHECK(wc == setup_lib[0].crc && ws == K256);     // wanted as for Return
    CHECK(write_begin(libimg[0], setup_lib[0].crc, 1) == 0 && write_data(libimg[0], 0, K256) == 0);
    int idx = -1;
    CHECK(write_end(&idx) == 0 && idx == 3);
    ev_tick(&c, 160);
    CHECK(R()->action == MA_BOOT && R()->chosen == 3 && menu_run_keep(R()) == 3);
    CHECK(restore_and_leave(&c) == MENU_RES_PASS);
    CHECK(serving(3) && !sw.entries[3].once && sw.entries[3].crc32 == setup_lib[0].crc);   // kept
    amiga_runs(100);
    held_in_reset(600);
    CHECK(stored(libimg[0], NULL) >= 0 && sw.count == 4 && serving(rom_store_selected(sw.entries, sw.count)));
}

// Esc during a K fetch clears the keep: a Return afterwards is a once fetch again.
static void t_fetch_keep_esc(void) {
    lib_setup(80, 0);
    cpu_t c = {0};
    backup(&c);
    folder(&c);
    ev_key(&c, 0x4d);
    ev_key(&c, 0x27);
    CHECK(R()->m.fetch_keep && ev_key(&c, 0x45) > 0 && R()->m.fetch < 0 && !R()->m.fetch_keep);
    ev_key(&c, 0x44);
    CHECK(R()->m.fetch == 0 && !R()->m.fetch_keep);
}

static void t_fetch_waits_page(void) {
    // A page request and a fetch at once: HELLO wants the fetch; the page's 60 s wait for it; then the page again.
    lib_setup(88, 0);
    cpu_t c = {0};
    backup(&c);
    uint32_t a, b;
    folder(&c);
    for (int k = 0; k < 14; k++) ev_key(&c, 0x4d);   // row 14: the next page wanted
    CHECK(hello(&a, &b) == 2 && a == 20);
    ev_key(&c, 0x44);                                // fetch row 14's (srv[14], 512 KB: srv[3] was skipped)
    CHECK(R()->m.fetch == 13 && hello(&a, &b) == 1 && a == srv[14].crc && b == srv[14].size);
    for (int t = 0; t < 400; t++) ev_tick(&c, 160);  // 64 s: the fetch fails (no bytes), the page waited
    CHECK(R()->m.fetch == -1 && R()->m.fetch_failed && !R()->m.lib_failed && R()->lp_on);
    CHECK(hello(&a, &b) == 2 && a == 20);
    CHECK(lib_page(20, 20) == 0);
    ev_tick(&c, 160);
    CHECK(R()->m.lib_n == 39);
    ev_key(&c, 0x45);
    ev_key(&c, 0x45);
    CHECK(restore_and_leave(&c) == MENU_RES_PASS && serving(0));
}

static void t_fetch_cancel(void) {
    lib_setup(81, 0);
    cpu_t c = {0};
    backup(&c);
    uint32_t wc, ws;
    folder(&c);
    ev_key(&c, 0x03);                                // 3: the third row, the unnamed library entry
    ev_key(&c, 0x44);
    hello_want(&wc, &ws);
    CHECK(R()->m.fetch == 1 && wc == setup_lib[1].crc);
    CHECK(write_begin(libimg[1], setup_lib[1].crc, 1) == 0 && write_data(libimg[1], 0, 8192) == 0);
    CHECK(ev_key(&c, 0x45) > 0 && P(MP_STATUS) == MENU_ST_OK);   // Esc: the fetch, not the folder or the menu
    CHECK(R()->m.fetch == -1 && !R()->m.fetch_failed && R()->m.in_folder);
    hello_want(&wc, &ws);
    CHECK(wc == 0 && ws == 0);
    CHECK(write_data(libimg[1], 8192, 9216) == 7);   // the upload's next frame: BUSY
    int idx;
    CHECK(write_end(&idx) == 7 && stored(libimg[1], NULL) < 0);
    // Back to choosing: the same row again starts it over; a second Esc goes back, and a board row boots as ever.
    ev_key(&c, 0x44);
    hello_want(&wc, &ws);
    CHECK(R()->m.fetch == 1 && wc == setup_lib[1].crc && R()->fetches == 2);
    ev_key(&c, 0x45);
    ev_key(&c, 0x45);
    CHECK(!R()->m.in_folder && P(MP_STATUS) == MENU_ST_OK);
    ev_key(&c, 0x02);
    ev_key(&c, 0x44);
    CHECK(P(MP_STATUS) == MENU_ST_DONE && R()->chosen == 1);
    CHECK(restore_and_leave(&c) == MENU_RES_PASS && serving(1) && sw.count == 3);
    CHECK(rom_store_selected(sw.entries, sw.count) == 0);
}

static void t_fetch_fails(void) {
    // No progress for 60 s: "Fetch failed", back to choosing. Progress keeps it alive.
    lib_setup(82, 0);
    cpu_t c = {0};
    backup(&c);
    uint32_t wc, ws;
    folder(&c);
    ev_key(&c, 0x02);
    ev_key(&c, 0x44);
    for (int t = 0; t < 250; t++) ev_tick(&c, 160);   // 40 s
    CHECK(R()->m.fetch == 0);
    CHECK(write_begin(libimg[0], setup_lib[0].crc, 1) == 0 && write_data(libimg[0], 0, 4096) == 0);
    for (int t = 0; t < 300; t++) ev_tick(&c, 160);   // 48 s more, with bytes 40 s in: alive
    CHECK(R()->m.fetch == 0 && R()->m.fetch_pct == 1);
    int lines = 0;
    for (int t = 0; t < 100 && R()->m.fetch == 0; t++) lines = ev_tick(&c, 160);   // past 60 s since the bytes
    CHECK(R()->m.fetch == -1 && R()->m.fetch_failed && P(MP_STATUS) == MENU_ST_OK);
    CHECK(lines > 0 && copied_first == MENU_STATUS_Y && copied_last == MENU_STATUS_Y + MENU_STATUS_H - 1);
    hello_want(&wc, &ws);
    CHECK(wc == 0 && ws == 0);
    CHECK(write_data(libimg[0], 4096, 5120) == 7);
    CHECK(ev_key(&c, 0x4c) > 0 && !R()->m.fetch_failed);   // the next key clears it
    // A failed upload (a CRC mismatch at the end): failed at the next event.
    ev_key(&c, 0x02);
    ev_key(&c, 0x44);
    CHECK(R()->m.fetch == 0);
    CHECK(write_begin(libimg[0], setup_lib[0].crc, 1) == 0 && write_data(libimg[1], 0, K256) == 0);
    int idx;
    CHECK(write_end(&idx) == 4);
    hello_want(&wc, &ws);
    CHECK(wc == 0 && ws == 0);                       // failed: wanted no more, at once
    ev_tick(&c, 160);
    CHECK(R()->m.fetch == -1 && R()->m.fetch_failed && P(MP_STATUS) == MENU_ST_OK);
    ev_key(&c, 0x45);                                // Esc: back
    ev_key(&c, 0x45);                                // Esc: now the menu
    CHECK(P(MP_STATUS) == MENU_ST_DONE);
    CHECK(restore_and_leave(&c) == MENU_RES_PASS && serving(0) && sw.count == 3);
}

// The store filled with 512 KB images until no 256 KB one fits at the end, then one of them deleted: room only after
// a compaction.
static uint8_t big[512u * 1024u];
static void fill_but_compactable(void) {
    int k = 0;
    while (rom_store_fits(K256)) {
        make_payload(big, sizeof big, 40, (uint16_t)k, 5000u + (unsigned)k);
        CHECK(host_add_image(big, sizeof big) != HOST_ADD_FAIL);
        k++;
    }
    rom_entry_t e[ROM_STORE_MAX];
    int n = rom_store_scan(e, ROM_STORE_MAX);
    CHECK(n == 3 + k && rom_store_delete(&e[5]));
    CHECK(!rom_store_fits(K256) && rom_store_free() >= K256);
}

static void t_fetch_never_compacts(void) {
    // No room without a compaction (seconds of flash work beside the bus): no space (3), "Fetch failed", nothing moved.
    setup_extra = fill_but_compactable;
    lib_setup(83, 0);
    setup_extra = NULL;
    cpu_t c = {0};
    backup(&c);
    uint32_t a, b;
    for (int k = 0; k < 40; k++) ev_key(&c, 0x4d);   // Down stops at the end: the last row, ROM:
    CHECK(menu_row_kind(&R()->m, R()->m.hl) == MENU_RK_FOLDER);
    ev_key(&c, 0x44);
    CHECK(R()->m.in_folder && hello(&a, &b) == 2 && lib_page(0, 20) == 0);
    ev_tick(&c, 160);
    ev_key(&c, 0x02);                                // the library's 3.1
    ev_key(&c, 0x44);
    CHECK(R()->m.fetch == 0);
    uint32_t end0 = rom_store_end(), ops = (uint32_t)flash_host_ops();
    CHECK(write_begin(libimg[0], setup_lib[0].crc, 1) == 3);
    CHECK(rom_store_end() == end0 && (uint32_t)flash_host_ops() == ops);
    ev_tick(&c, 160);
    CHECK(R()->m.fetch == -1 && R()->m.fetch_failed);
    ev_key(&c, 0x45);
    ev_key(&c, 0x45);
    CHECK(restore_and_leave(&c) == MENU_RES_PASS && serving(0));
}

// M1: a failure the link reported and a key in the same event. Return restarts a clean fetch (wanted again, not
// failed at the next tick); Esc / Cancel are the fetch's only: the folder and the menu stay.
static void t_fetch_failure_and_key_same_event(void) {
    lib_setup(84, 0);
    cpu_t c = {0};
    backup(&c);
    uint32_t wc, ws;
    folder(&c);
    ev_key(&c, 0x02);
    ev_key(&c, 0x44);
    CHECK(write_begin(libimg[0], setup_lib[0].crc, 1) == 0 && write_data(libimg[0], 0, 4096) == 0);
    int idx;
    CHECK(write_end(&idx) == 5);                     // out of order (not all sent): the fetch failed, not applied yet
    CHECK(R()->f_failed && R()->m.fetch == 0);
    ev_key(&c, 0x44);                                // Return in that same event
    CHECK(R()->m.fetch == 0 && !R()->f_failed && R()->f_bytes == 0 && R()->fetches == 2 && P(MP_STATUS) == MENU_ST_OK);
    hello_want(&wc, &ws);
    CHECK(wc == setup_lib[0].crc && ws == K256);     // wanted again
    for (int t = 0; t < 5; t++) ev_tick(&c, 160);
    CHECK(R()->m.fetch == 0 && !R()->m.fetch_failed);   // not failed again at the next ticks
    CHECK(write_begin(libimg[0], setup_lib[0].crc, 1) == 0 && write_data(libimg[0], 0, K256) == 0);
    CHECK(write_end(&idx) == 0);
    ev_tick(&c, 160);
    CHECK(P(MP_STATUS) == MENU_ST_DONE && R()->chosen == idx);
    CHECK(restore_and_leave(&c) == MENU_RES_PASS && serving(idx));

    lib_setup(85, 0);                                // Esc in the event the failure lands: the folder stays
    cpu_t c2 = {0};
    backup(&c2);
    folder(&c2);
    ev_key(&c2, 0x02);
    ev_key(&c2, 0x44);
    CHECK(write_begin(libimg[0], setup_lib[0].crc, 1) == 0 && write_end(&idx) == 5 && R()->f_failed);
    ev_key(&c2, 0x45);
    CHECK(P(MP_STATUS) == MENU_ST_OK && R()->m.fetch == -1 && R()->m.in_folder && R()->m.fetch_failed);
    hello_want(&wc, &ws);
    CHECK(wc == 0 && ws == 0);
    CHECK(R()->m.nrows == 21);                       // still choosing; the Cancel button likewise
    ev_key(&c2, 0x44);
    CHECK(write_begin(libimg[0], setup_lib[0].crc, 1) == 0 && write_end(&idx) == 5);
    CHECK(send(&c2, MENU_EV_MOUSE) && send(&c2, (uint8_t)(MENU_M_LEFT | (MENU_BTN_X + 10) >> 8)) &&
          send(&c2, (uint8_t)(MENU_BTN_X + 10)) && send(&c2, MENU_BTN_CANCEL_Y + 5));
    copy(&c2);
    CHECK(P(MP_STATUS) == MENU_ST_OK && R()->m.fetch == -1 && R()->m.in_folder && R()->clicks == 1);
    ev_key(&c2, 0x45);                               // now Esc goes back, and the next closes the menu
    CHECK(!R()->m.in_folder);
    ev_key(&c2, 0x45);
    CHECK(P(MP_STATUS) == MENU_ST_DONE);
    CHECK(restore_and_leave(&c2) == MENU_RES_PASS && serving(0));
}

// M3: the fetch's WRITE_BEGIN deletes an older once image listed before others: the indices shift under the menu.
// The default set in the menu (an image after the deleted one) and the fetched image are found by offset + crc.
static void t_fetch_indices_shift(void) {
    lib_setup(86, 0);
    make_payload(extra[0], K256, 40, 77, 960);   // A: a once image (not running)
    make_payload(extra[1], K256, 40, 78, 961);   // B: a kept one, listed after A
    // Out of the menu lib_setup opened (Esc), the two uploaded, the menu again.
    {
        cpu_t c0 = {0};
        backup(&c0);
        ev_key(&c0, 0x45);
        CHECK(restore_and_leave(&c0) == MENU_RES_PASS && serving(0));
    }
    int ia = -1, ib = -1;
    CHECK(link_upload(extra[0], K256, 1, &ia) == 0 && link_upload(extra[1], K256, 0, &ib) == 0);
    CHECK(ia == 3 && ib == 4 && sw.entries[3].once && !sw.entries[4].once);
    CHECK(romswitch_menu(&sw, false, sw.current) && catch_cpu(0x1000));
    for (uint32_t i = 0; i < MENU_LEN; i++) orig[i] = ram[i];
    cpu_t c = {0};
    backup(&c);
    CHECK(R()->m.nrows == 6 && menu_row_kind(&R()->m, 5) == MENU_RK_FOLDER);
    ev_key(&c, 0x05);                                // B (row 4)
    ev_key(&c, 0x22);                                // Set default: B, entry 4 in the menu's copy
    CHECK(R()->m.default_idx == 4);
    uint32_t a, b;
    ev_key(&c, 0x06);                                // ROM:
    ev_key(&c, 0x44);
    CHECK(hello(&a, &b) == 2 && lib_page(0, 20) == 0);
    ev_tick(&c, 160);
    ev_key(&c, 0x02);                                // the library's first
    ev_key(&c, 0x44);
    CHECK(write_begin(libimg[0], setup_lib[0].crc, 1) == 0);
    CHECK(stored(extra[0], NULL) < 0 && sw.entries[3].crc32 == crc32_update(0, extra[1], K256));   // A gone: B is 3
    CHECK(write_data(libimg[0], 0, K256) == 0);
    int idx = -1;
    CHECK(write_end(&idx) == 0 && idx == 4);
    CHECK(R()->m.default_idx == 3 && R()->default_idx == 0 && R()->n == 5);   // carried by offset + crc
    ev_tick(&c, 160);
    CHECK(P(MP_STATUS) == MENU_ST_DONE && R()->chosen == 4);
    CHECK(restore_and_leave(&c) == MENU_RES_PASS && serving(4) && sw.entries[4].once);
    CHECK(sw.entries[4].crc32 == setup_lib[0].crc);
    CHECK(rom_store_selected(sw.entries, sw.count) == 3);   // B, saved as the default
    CHECK(sw.entries[3].crc32 == crc32_update(0, extra[1], K256));
}

// M3: a reset in the middle of a fetch: the menu restores and cancels, the want goes, the upload is BUSY.
static void t_fetch_reset(void) {
    lib_setup(87, 0);
    cpu_t c = {0};
    backup(&c);
    uint32_t wc, ws;
    folder(&c);
    ev_key(&c, 0x02);
    ev_key(&c, 0x44);
    CHECK(write_begin(libimg[0], setup_lib[0].crc, 1) == 0 && write_data(libimg[0], 0, 8192) == 0);
    for (int k = 0; k < 200; k++) { now_us += 1000; romswitch_poll(&sw); }   // held in reset: no reads
    CHECK(P(MP_STATUS) == MENU_ST_RESTORE && P(MP_TARGET) == MENU_TG_CANCEL);
    hello_want(&wc, &ws);
    CHECK(wc == 0 && ws == 0);
    CHECK(write_data(libimg[0], 8192, 9216) == 7);
    int idx;
    CHECK(write_end(&idx) == 7 && stored(libimg[0], NULL) < 0);
    reads++;
    romswitch_poll(&sw);                             // reads again: the program restores, then the running image
    run_t o = run(NULL, 0);
    CHECK(o.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(0));
    CHECK(snap.action == MA_CANCEL && snap.runs == 2);
}

// A reset in the folder with a page request out: restore, Cancel; the want gone, a late page refused.
static void t_folder_reset(void) {
    lib_setup(89, 0);
    cpu_t c = {0};
    backup(&c);
    uint32_t a, b;
    ev_key(&c, 0x04);
    ev_key(&c, 0x44);
    CHECK(hello(&a, &b) == 2 && a == 0);
    for (int k = 0; k < 200; k++) { now_us += 1000; romswitch_poll(&sw); }   // held in reset: no reads
    CHECK(P(MP_STATUS) == MENU_ST_RESTORE && P(MP_TARGET) == MENU_TG_CANCEL);
    CHECK(hello(&a, &b) == 0 && lib_page(0, 20) == 7);
    reads++;
    romswitch_poll(&sw);
    run_t o = run(NULL, 0);
    CHECK(o.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(0));
    CHECK(snap.action == MA_CANCEL && snap.runs == 2);
}

// ---- the quick switch: two resets, the banner (menu.S in banner mode: 6 KB of chip RAM borrowed, backed up first)

// Three images, entry 0 the default and running; the Amiga runs, is reset, runs again, and the second reset of the
// pair is held: the banner goes in (ARMED). Then the reset ends and the CPU comes to the program's entry: it runs.
static void quick_switch(unsigned seed) {
    setup(seed, -1);
    amiga_runs(200);
    held_in_reset(600);
    amiga_runs(300);
    held_in_reset(150);
    CHECK(sw.phase == ROMSWITCH_ARMED && sw.next == 1);
    reads++;
    romswitch_poll(&sw);   // reads again
    CHECK(sw.phase == ROMSWITCH_SHOWING);
    cpu_entry();
    CHECK(sw.phase == ROMSWITCH_SHOWING && menu_run_state()->mode == MENU_MODE_BANNER && menu_run_state()->b.next == 1);
}

static bool all_image(int i) {
    for (uint32_t w = 0; w < ROM_TABLE_WORDS; w++)
        if (table[w] != rom_entry_word(&sw.entries[i], w)) return false;
    return true;
}

static void t_qs_installed_like_the_sprite_banner(void) {
    // At the second reset only words 0-3 and the block change (the image elsewhere, as the sprite banner left it), the
    // program in banner mode; the table's scratch, screen and channel are taken only once it runs.
    setup(100, -1);
    amiga_runs(200);
    held_in_reset(600);
    amiga_runs(300);
    held_in_reset(150);
    CHECK(sw.phase == ROMSWITCH_ARMED && romswitch_banner_up(&sw));
    for (int i = 0; i < 4; i++) CHECK(table[i] == menu_head[i]);
    bool rest = true;
    for (uint32_t w = 4; w < BANNER_BLOCK / 2; w++) rest &= table[w] == rom_entry_word(&sw.entries[0], w);
    CHECK(rest && P(MP_MODE) == MENU_MODE_BANNER && P(MP_LEN) == BANNER_HR_LEN && P(MP_ACK) == 0 && P(MP_STATUS) == 0);
    // Reads of the program's own words (the channel, its screen and backup) before its code is seen: still the banner.
    reads++;
    romswitch_poll(&sw);
    bus(0); bus(1); bus(CHAN_IDX + 3); bus(BUF_IDX); bus(SCREEN_IDX + 40);
    CHECK(sw.phase == ROMSWITCH_SHOWING);
    bus(BANNER_BLOCK / 2 + 0x20);   // a fetch in its code (the entry's missed): it runs
    CHECK(menu_run_state()->mode == MENU_MODE_BANNER && menu_run_state()->len == BANNER_HR_LEN);
    run_t o = run((ev_t[]){KEY(0x44)}, 1);   // Return: entry 1, the default from now on
    CHECK(o.result == MENU_RES_PASS && o.synced && !memcmp(ram, orig, MENU_LEN) && ram_writes_unconfirmed == 0);
    CHECK(snap.stored == BANNER_HR_LEN && snap.crc == crc32_update(0, orig, BANNER_HR_LEN) && snap.result == MENU_RES_PASS);
    CHECK(serving(1) && rom_store_selected(sw.entries, sw.count) == 1 && sw.switches == 1);

    // Not a reset after all (reads elsewhere before the program ran): the image whole again, untouched.
    setup(101, -1);
    amiga_runs(200);
    held_in_reset(600);
    amiga_runs(300);
    held_in_reset(150);
    CHECK(sw.phase == ROMSWITCH_ARMED);
    reads++;
    romswitch_poll(&sw);
    bus(0x1234);
    CHECK(serving(0) && sw.aborts == 1);
    // Held in reset past 10 s at the second reset: cancelled, the image back
    setup(102, -1);
    amiga_runs(200);
    held_in_reset(600);
    amiga_runs(300);
    held_in_reset(10200);
    CHECK(serving(0) && sw.phase == ROMSWITCH_IDLE);
}

static void t_qs_screen_is_the_render(void) {
    quick_switch(103);
    run_t o = run((ev_t[]){KEY(0x4e), KEY(0x45)}, 2);   // Right: entry 2; Esc: the running one after all
    CHECK(o.result == MENU_RES_PASS && o.synced && snap.b.next == 0);
    static uint16_t ref[MENU_BANNER_WORDS];
    menu_banner_t b = snap.b;
    b.next = 2;   // what was drawn last (Esc ends it without a redraw)
    menu_render_banner(&b, NULL, ref);
    CHECK(!memcmp(ref, snap_screen, sizeof ref));
    CHECK(snap.redraws == 2 && copied_first == 0 && copied_last == BANNER_HR_LINES - 1);
    CHECK(serving(0) && rom_store_selected(sw.entries, sw.count) == 0 && sw.cancels == 1 && !memcmp(ram, orig, MENU_LEN));
}

static void t_qs_keys(void) {
    quick_switch(104);
    cpu_t c = {0};
    backup(&c);
    menu_run_t *r = menu_run_state();
    CHECK(r->b.next == 1 && ev_key(&c, 0x4e) == BANNER_HR_LINES && r->b.next == 2);   // Right: redrawn whole
    CHECK(ev_key(&c, 0xce) == 0 && r->b.next == 2);                                  // its key-up: nothing
    ev_key(&c, 0x4e); CHECK(r->b.next == 0);   // wraps round to the running one
    ev_key(&c, 0x4c); CHECK(r->b.next == 2);   // Up
    ev_key(&c, 0x4f); CHECK(r->b.next == 1);   // Left
    ev_key(&c, 0x4d); CHECK(r->b.next == 2);   // Down
    ev_key(&c, 0x01); CHECK(r->b.next == 0);   // 1
    ev_key(&c, 0x1e); CHECK(r->b.next == 1);   // keypad 2
    ev_key(&c, 0x09); CHECK(r->b.next == 1);   // 9: no ninth
    CHECK(ev_key(&c, 0x20) == 0 && r->b.next == 1);   // A: nothing to draw
    CHECK(send(&c, MENU_EV_KEY) && send(&c, 0x43) && P(MP_STATUS) == MENU_ST_DONE);   // keypad Enter
    CHECK(restore_and_leave(&c) == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN));
    CHECK(serving(1) && rom_store_selected(sw.entries, sw.count) == 1);

    quick_switch(105);   // 3 then Return: entry 2; Esc after a step: the running one, no change
    CHECK(run((ev_t[]){KEY(0x03), KEY(0x44)}, 2).result == MENU_RES_PASS && serving(2) &&
          rom_store_selected(sw.entries, sw.count) == 2);
    quick_switch(106);
    CHECK(run((ev_t[]){KEY(0x4e), KEY(0x45)}, 2).result == MENU_RES_PASS && serving(0) &&
          rom_store_selected(sw.entries, sw.count) == 0 && sw.cancels == 1 && sw.switches == 0);
}

static void t_qs_countdown(void) {
    quick_switch(107);   // nothing pressed: 8 s, then the image shown boots and is saved as the default
    run_t o = run(NULL, 0);
    CHECK(o.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(1) && rom_store_selected(sw.entries, sw.count) == 1);
    CHECK(snap.action == MA_BOOT && snap.ticks * MENU_TICK_FRAMES * 20 >= MENU_BANNER_MS &&
          snap.ticks * MENU_TICK_FRAMES * 20 <= MENU_BANNER_MS + 400);
    quick_switch(108);   // a key 5 s in starts it again: 13 s in all
    run_t o2 = run((ev_t[]){TICKS(31), KEY(0x20)}, 2);
    CHECK(o2.result == MENU_RES_PASS && serving(1));
    CHECK(snap.ticks * MENU_TICK_FRAMES * 20 >= 31 * 160 + MENU_BANNER_MS && snap.ticks * MENU_TICK_FRAMES * 20 <= 31 * 160 + MENU_BANNER_MS + 400);
}

static void t_qs_help_and_right_button(void) {
    quick_switch(109);   // Help: the banner's RAM back, then the boot menu with the image shown highlighted
    run_t o = run((ev_t[]){KEY(0x4e), KEY(BANNER_KEY_HELP)}, 2);
    CHECK(o.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && sw.phase == ROMSWITCH_TRAP);
    bus(BANNER_BLOCK / 2);
    CHECK(sw.phase == ROMSWITCH_MENU && menu_run_state()->start_idx == 2 && P(MP_MODE) == MENU_MODE_MENU);
    run_t o2 = run((ev_t[]){KEY(0x44)}, 1);   // Return in the menu: entry 2 once, the default stays
    CHECK(o2.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(2) && rom_store_selected(sw.entries, sw.count) == 0);

    quick_switch(110);   // the right button the same
    CHECK(run((ev_t[]){RCLICK}, 1).result == MENU_RES_PASS);
    bus(BANNER_BLOCK / 2);
    CHECK(sw.phase == ROMSWITCH_MENU && menu_run_state()->start_idx == 1);
    CHECK(run((ev_t[]){KEY(0x45)}, 1).result == MENU_RES_PASS && serving(0) && !memcmp(ram, orig, MENU_LEN));
}

static void t_qs_bad_backup_goes_back(void) {
    // A byte wrong on its way: STATUS BAD, nothing drawn, the 68000 leaves with RAM untouched; at its FINAL the running
    // image goes back in (no banner this time; the default stays).
    quick_switch(111);
    cpu_t c = {0};
    uint32_t len = region_len();
    c.crc = crc32_update(0, ram, len);
    bool ok = true;
    for (uint32_t i = 0; i < len && ok; i++) ok = send(&c, i == 777 ? (uint8_t)(ram[i] ^ 1) : ram[i]);
    for (int i = 3; i >= 0 && ok; i--) ok = send(&c, (uint8_t)(c.crc >> (8 * i)));
    CHECK(ok && P(MP_STATUS) == MENU_ST_BAD && P(MP_SEQ) == 0 && menu_run_state()->status == MR_BAD);
    banner_final();
    CHECK(serving(0) && rom_store_selected(sw.entries, sw.count) == 0 && !memcmp(ram, orig, MENU_LEN));

    quick_switch(112);   // no adapter at all: the 68000 gives up on its first byte, RAM untouched; 15 s later handed back
    dead = true;
    run_t o = run(NULL, 0);
    dead = false;
    CHECK(o.result == 'H' && ram_writes_unconfirmed == 0 && sw.phase == ROMSWITCH_SHOWING);
    for (int k = 0; k < 16000 && table[MAGIC_IDX] == BANNER_MARKER; k++) { now_us += 1000; reads++; romswitch_poll(&sw); }
    banner_final();
    CHECK(serving(0) && !memcmp(ram, orig, MENU_LEN) && rom_store_selected(sw.entries, sw.count) == 0);
}

static void t_qs_reset_mid_backup_steps_on(void) {
    quick_switch(113);
    cpu_t c = {0};
    for (uint32_t i = 0; i < 3000; i++) send(&c, ram[i]);
    hold_reset(200);   // the reset: not confirmed, it will leave (RAM untouched); stepped on to entry 2
    CHECK(sw.phase == ROMSWITCH_SHOWING && sw.next == 2 && P(MP_STATUS) == MENU_ST_LEAVE && sw.steps == 1);
    cpu_entry();
    run_t o = run(NULL, 0);   // it leaves: FINAL, where it is re-armed and released
    CHECK(o.result == 'H' && !memcmp(ram, orig, MENU_LEN) && ram_writes_unconfirmed == 0);
    CHECK(sw.phase == ROMSWITCH_SHOWING && P(MP_ACK) == 0 && P(MP_STATUS) == 0 && P(MP_MODE) == MENU_MODE_BANNER);
    cpu_entry();   // RESET + JMP $F80002: its entry again, a fresh start
    CHECK(menu_run_state()->b.next == 2 && menu_run_state()->bytes == 0 && table[MAGIC_IDX] == BANNER_MARKER);
    run_t o2 = run((ev_t[]){KEY(0x44)}, 1);
    CHECK(o2.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(2) && rom_store_selected(sw.entries, sw.count) == 2);
}

static void t_qs_reset_mid_banner_steps_on(void) {
    // Shown (RAM holds the strip): a reset restores it first, then the banner comes back stepped on, with a new backup.
    quick_switch(114);
    run_t o = run((ev_t[]){KEY(0x4e), RESET}, 2);   // Right: entry 2 shown; a reset
    CHECK(o.result == 'X' && memcmp(ram, orig, MENU_LEN) != 0);
    hold_reset(200);
    CHECK(P(MP_STATUS) == MENU_ST_RESTORE && sw.next == 0);   // stepped on from the one shown (2): round to the running one
    cpu_entry();
    run_t o2 = run(NULL, 0);   // restore only
    CHECK(o2.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && sw.phase == ROMSWITCH_SHOWING && P(MP_ACK) == 0);
    cpu_entry();
    CHECK(menu_run_state()->b.next == 0);
    // ...and on: a reset at each showing steps round 0 -> 1 -> 2
    for (int want = 1; want <= 2; want++) {
        CHECK(run((ev_t[]){TICKS(2), RESET}, 2).result == 'X');
        hold_reset(300);
        cpu_entry();
        CHECK(run(NULL, 0).result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN));
        cpu_entry();
        CHECK(menu_run_state()->b.next == want);
    }
    run_t o3 = run((ev_t[]){KEY(0x44)}, 1);
    CHECK(o3.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(2) && rom_store_selected(sw.entries, sw.count) == 2);
    CHECK(sw.steps == 3);

    quick_switch(115);   // stepped round to the running one, then left to the countdown: no change
    CHECK(run((ev_t[]){KEY(0x4c), RESET}, 2).result == 'X');   // Up: entry 0 shown; a reset: on to 1
    hold_reset(200);
    cpu_entry();
    CHECK(run(NULL, 0).result == MENU_RES_PASS);
    cpu_entry();
    CHECK(menu_run_state()->b.next == 1);
    CHECK(run((ev_t[]){KEY(0x45)}, 1).result == MENU_RES_PASS && serving(0) && !memcmp(ram, orig, MENU_LEN));
}

static void t_qs_reset_mid_restore(void) {
    quick_switch(116);   // Return chosen, a reset in its restore: the choice stands, restored, entry 1 boots
    reset_restore_at = 1000;
    CHECK(run((ev_t[]){KEY(0x44)}, 1).result == 'X' && memcmp(ram, orig, MENU_LEN) != 0);
    hold_reset(200);
    CHECK(P(MP_STATUS) == MENU_ST_RESTORE && P(MP_TARGET) == MENU_TG_BOOT && sw.next == 1 && sw.steps == 0);
    cpu_entry();
    CHECK(run(NULL, 0).result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN));
    CHECK(serving(1) && rom_store_selected(sw.entries, sw.count) == 1 && snap.runs == 2);

    quick_switch(117);   // a reset, then another in the restore it brings: stepped twice (1 -> 2 -> 0)
    CHECK(run((ev_t[]){TICKS(1), RESET}, 2).result == 'X');
    hold_reset(200);
    cpu_entry();
    reset_restore_at = 2000;
    CHECK(run(NULL, 0).result == 'X');
    hold_reset(200);
    CHECK(sw.next == 0 && sw.steps == 2 && P(MP_STATUS) == MENU_ST_RESTORE);
    cpu_entry();
    CHECK(run(NULL, 0).result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN));
    cpu_entry();
    CHECK(menu_run_state()->b.next == 0);
    CHECK(run((ev_t[]){KEY(0x44)}, 1).result == MENU_RES_PASS && serving(0) && !memcmp(ram, orig, MENU_LEN));
}

static void t_qs_chip_reset_and_lost(void) {
    quick_switch(118);   // a chip reset while it shows: restore and leave, the running image
    run_t o = run((ev_t[]){KEY(0x4e), CHIPRESET, KEY(0x44)}, 3);
    CHECK(o.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && snap.lost && serving(0));
    CHECK(rom_store_selected(sw.entries, sw.count) == 0);

    quick_switch(119);   // in the backup: it may hold ROM bytes, so it leaves, RAM untouched; the running image
    chipreset_backup_at = 4000;
    CHECK(run(NULL, 0).result == 'H' && !memcmp(ram, orig, MENU_LEN) && ram_writes_unconfirmed == 0);
    for (int k = 0; k < 16000 && table[MAGIC_IDX] == BANNER_MARKER; k++) { now_us += 1000; reads++; romswitch_poll(&sw); }
    banner_final();
    CHECK(serving(0));

    quick_switch(120);   // in the restore: OVL off again, restored again
    chipreset_restore_at = 1500;
    CHECK(run((ev_t[]){KEY(0x44)}, 1).result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(1));

    quick_switch(121);   // a reset the adapter didn't see: the 68000 restores on its own, the banner ends as a Cancel
    CHECK(run((ev_t[]){KEY(0x4e), RESET}, 2).result == 'X');
    cpu_entry();
    CHECK(run(NULL, 0).result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(0) && snap.lost);
}

static void t_qs_no_progress_and_long_hold(void) {
    quick_switch(122);   // shown, then the 68000 hangs: never handed over under it (RAM holds the strip)
    CHECK(run((ev_t[]){KEY(0x4e), HANG}, 2).result == 'H');
    for (int k = 0; k < 17000; k++) { now_us += 1000; reads++; romswitch_poll(&sw); }
    CHECK(sw.phase == ROMSWITCH_SHOWING && P(MP_STATUS) == MENU_ST_RESTORE && table[MAGIC_IDX] == BANNER_MARKER && sw.aborts == 1);
    hold_reset(600);   // the reset that follows: it restores, and the running image boots
    cpu_entry();
    CHECK(run(NULL, 0).result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(0));
    CHECK(rom_store_selected(sw.entries, sw.count) == 0);

    quick_switch(123);   // shown, then held in reset past 10 s: it restores when it starts, then the running image
    CHECK(run((ev_t[]){KEY(0x4e), RESET}, 2).result == 'X');
    hold_reset(10500);
    cpu_entry();
    CHECK(run(NULL, 0).result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(0));

    quick_switch(124);   // in the backup, then held past 10 s: RAM never written, the image goes back at once
    cpu_t c = {0};
    for (uint32_t i = 0; i < 100; i++) send(&c, ram[i]);
    for (int k = 0; k < 10500; k++) { now_us += 1000; romswitch_poll(&sw); }
    CHECK(sw.phase == ROMSWITCH_IDLE && all_image(0) && !memcmp(ram, orig, MENU_LEN));
}


static void t_qs_restore_fail_never_backs_up_over_the_copy(void) {
    // A reset while shown, and the restore that follows doesn't check: the region isn't known good, so it is never
    // backed up again over MENU_BUF; the restore is asked for again from the same copy, and only once that checks does
    // the banner come back stepped on.
    quick_switch(125);
    CHECK(run((ev_t[]){KEY(0x4e), RESET}, 2).result == 'X');
    hold_reset(200);
    static uint16_t good[BANNER_HR_LEN / 2];
    memcpy(good, table + BUF_IDX, sizeof good);
    cpu_entry();
    corrupt_restores = 1;
    CHECK(run(NULL, 0).result == MENU_RES_FAIL && memcmp(ram, orig, MENU_LEN) != 0);
    CHECK(sw.phase == ROMSWITCH_SHOWING && P(MP_STATUS) == MENU_ST_RESTORE && P(MP_ACK) != 0 && P32(MP_CRC) != 0);
    CHECK(table[MAGIC_IDX] == BANNER_MARKER && !memcmp(good, table + BUF_IDX, sizeof good));   // left FINAL: marker back
    cpu_entry();
    CHECK(run(NULL, 0).result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN));   // restored from the copy: good now
    CHECK(P(MP_ACK) == 0 && P(MP_STATUS) == 0);   // only now re-armed
    cpu_entry();
    CHECK(menu_run_state()->b.next == 0);
    CHECK(run((ev_t[]){KEY(0x44)}, 1).result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(0));

    quick_switch(126);   // it never checks: MENU_RESTORE_TRIES more, then the running image, no new backup at all
    CHECK(run((ev_t[]){KEY(0x4e), RESET}, 2).result == 'X');
    hold_reset(200);
    memcpy(good, table + BUF_IDX, sizeof good);
    corrupt_restores = 1000;
    for (int k = 0; k < MENU_RESTORE_TRIES; k++) {
        cpu_entry();
        CHECK(run(NULL, 0).result == MENU_RES_FAIL && sw.phase == ROMSWITCH_SHOWING && P(MP_STATUS) == MENU_ST_RESTORE);
        CHECK(!memcmp(good, table + BUF_IDX, sizeof good));
    }
    cpu_entry();
    CHECK(run(NULL, 0).result == MENU_RES_FAIL);
    CHECK(serving(0) && sw.phase == ROMSWITCH_IDLE && rom_store_selected(sw.entries, sw.count) == 0);
    corrupt_restores = 0;
}

int main(void) {
    static const harness_test_t tests[] = {
        {"menu run: program installed, state in the table's scratch", t_install},
        {"menu run: backup, draw, restore: bit-exact", t_backup_then_draw_then_restore},
        {"menu run: the 68000's planes are the renderer's screen", t_screen_is_the_render},
        {"menu run: bad CRC or no adapter: STATUS BAD, no drawing, RAM untouched", t_no_write_before_confirm},
        {"menu run: a key redraws only the dirty lines", t_key_event_redraws_dirty_lines},
        {"menu run: Boot, countdown and click+Boot boot once, default kept", t_boot_once_keeps_default},
        {"menu run: Set default moves the star, the menu stays; saved however it ends", t_set_default_moves_star},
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
        {"menu run: the config's colours reach MP_COL0-3, loaded as the display goes on", t_colours_reach_the_program},
        {"menu run: a banner key survives a gap in the adapter's sampling, acted on once", t_banner_key_survives_a_gap_in_sampling},
        {"menu run: a reset the adapter didn't see: leave or restore", t_unseen_reset},
        {"banner: keys never re-check the config record (no flush, no CRC)", t_banner_keys_never_recheck_the_config},
        {"menu run: an OS fetch in the block before the catch: no menu code, no start", t_os_in_the_block_before_the_catch},
        {"menu run: caught in user mode: the menu goes in only once the CPU is parked", t_caught_in_user_mode_menu_waits},
        {"banner trap: the entry's fetch missed, the banner's next words: it shows", t_banner_trap_entry_fetch_missed},
        {"banner: the running image is listed even when hidden", t_banner_lists_the_running_image_even_hidden},
        {"start-up: nothing held: the image boots, under a ms late, at every reset", t_peek_nothing_held_boots_the_image},
        {"start-up: the right button opens the menu, the default highlighted", t_peek_right_button_opens_menu_default_highlighted},
        {"start-up: a pot line still charging is not a press (two reads ~1 ms apart)", t_peek_uncharged_pot_line_is_not_a_press},
        {"start-up: Help in the power-up stream (trigger 2, 3); the right button (1, 3)", t_peek_help_in_the_power_up_stream},
        {"start-up: trigger 0: never served", t_peek_trigger_off_never_served},
        {"start-up: every trigger bit against each input (right, Help, left, Del)", t_peek_each_trigger},
        {"start-up: a ROM key (F1-F10) boots its ROM once, the default stays", t_peek_rom_key_boots_once},
        {"start-up: the menu wins over a ROM key held with it", t_peek_menu_wins_over_a_rom_key},
        {"start-up: a ROM key whose ROM is gone is ignored", t_peek_rom_key_gone_is_ignored},
        {"start-up: buttons only: no keyboard wait (~1 ms)", t_peek_mouse_only_stays_fast},
        {"start-up: the quick switch keeps priority (the banner, not the check)", t_peek_quick_switch_keeps_priority},
        {"start-up: a reset while the check runs drops it", t_peek_reset_while_it_runs},
        {"start-up: at power-on", t_peek_power_on},
        {"start-up: a long reset (held 2 s) opens the menu, timed from the quiet's start", t_peek_long_reset_opens_menu},
        {"start-up: a long reset: a tap (0.6 s) or 1.4 s boots; not without the bit", t_peek_long_reset_tap_boots},
        {"start-up: a long reset: a quiet from RAM doesn't count; nor a power-on", t_peek_long_reset_not_from_ram_quiet},
        {"start-up: a long reset: the quick switch keeps its pair", t_peek_long_reset_keeps_the_quick_switch},
        {"start-up: a long reset: the hold is the config's (3 s: 2.5 boots, 3.2 opens; 1 s: 1.2 opens)", t_peek_long_reset_hold_adjustable},
        {"start-up: any failure boots the image", t_peek_failures_boot_the_image},
        {"start-up: a quiet that wasn't a reset: the table untouched", t_peek_quiet_without_a_reset},
        {"start-up: a park store that lands late: no check, a plain boot", t_peek_late_park_store},
        {"start-up: the link answers while it watches; busy while it runs", t_peek_link_answers},
        {"boot once: WRITE_BEGIN's once flag, LIST's bit 2, older form as today, proto 5", t_link_once_upload},
        {"boot once: runs after a RESTART, gone at the next reset, the default boots", t_once_gone_at_reset},
        {"boot once: gone at power-on (kept if nothing else can boot)", t_once_gone_at_power_on},
        {"folder: pages over the link (HELLO kind 2, LIB_PAGE only for the offset waited for), within 5 rows", t_folder_pages},
        {"folder: a short library; one that shrank (an empty page): it ends", t_folder_short_and_shrunk},
        {"folder: no answer for 60 s: Couldn't load ROM:, Return or entering again retries", t_folder_timeout_retry},
        {"folder: an entry on the board boots it (and Set default), no fetch", t_folder_on_board_boots},
        {"folder: none on a 32-bit board", t_folder_32bit_none},
        {"folder: a reset with a page request out: restore, Cancel, the want gone", t_folder_reset},
        {"fetch: keep with K (kept at the hand-over, survives a reset)", t_fetch_keep},
        {"fetch: Esc during a K fetch clears the keep", t_fetch_keep_esc},
        {"fetch: a folder entry fetched over the link while the menu shows, booted once, gone at the reset", t_fetch_boots_once},
        {"fetch: HELLO wants the fetch first, the page request waits (its clock too)", t_fetch_waits_page},
        {"fetch: Esc cancels it (the upload BUSY again), back to choosing; a second Esc goes back", t_fetch_cancel},
        {"fetch: no progress for 60 s, or a failed upload: Fetch failed, back to choosing", t_fetch_fails},
        {"fetch: never compacts beside the bus (no space: Fetch failed)", t_fetch_never_compacts},
        {"fetch: a failure and a key in one event: Return restarts it clean, Esc/Cancel cancel the fetch only", t_fetch_failure_and_key_same_event},
        {"fetch: once image deleted by WRITE_BEGIN: indices shift, default and new image found by offset + crc", t_fetch_indices_shift},
        {"fetch: a reset in the middle: restore, Cancel, the want gone, the upload BUSY", t_fetch_reset},
        {"quick switch: the banner goes in as the sprite one did; not a reset after all; held at the second reset", t_qs_installed_like_the_sprite_banner},
        {"quick switch: the 68000's strip is the renderer's", t_qs_screen_is_the_render},
        {"quick switch: arrows, 1-9, keypad, Enter, Esc; key-ups ignored", t_qs_keys},
        {"quick switch: the 8 s countdown boots the one shown; a key starts it again", t_qs_countdown},
        {"quick switch: Help and the right button open the boot menu, the banner's RAM back first", t_qs_help_and_right_button},
        {"quick switch: a BAD backup (or no adapter): RAM untouched, the running image", t_qs_bad_backup_goes_back},
        {"quick switch: a reset in the backup steps on (RAM untouched), a fresh backup", t_qs_reset_mid_backup_steps_on},
        {"quick switch: a reset while shown restores, then steps on with a new backup", t_qs_reset_mid_banner_steps_on},
        {"quick switch: a reset in the restore: a choice stands, else steps on again", t_qs_reset_mid_restore},
        {"quick switch: chip resets in each phase, an unseen reset", t_qs_chip_reset_and_lost},
        {"quick switch: no progress (never handed over under it), held in reset past 10 s", t_qs_no_progress_and_long_hold},
        {"quick switch: a restore that doesn't check after a reset: restored again, never backed up over the copy", t_qs_restore_fail_never_backs_up_over_the_copy},
    };
    return run_tests(tests, sizeof tests / sizeof tests[0]);
}
