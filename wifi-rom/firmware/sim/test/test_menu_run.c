// The boot menu's adapter side (menu_run.c, wired into romswitch.c), with a C model of banner/menu.S as the 68000:
// the backup over the channel, the confirm, input events and redraws, the restore and the hand-over through
// romswitch's FINAL/MAGIC path, against a store with three images.
// Run: make -C wifi-rom/firmware/sim/test
#include <stdlib.h>
#include <string.h>
#include "banner_layout.h"
#include "crc32.h"
#include "harness.h"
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
void wifirom_sim_spike_event(int ev) { (void)ev; }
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

// send: true when acked, false on a timeout.
static bool send(cpu_t *c, uint8_t b) {
    uint32_t idx = CHAN_IDX + ((c->n & 1) << 8 | b);
    c->n++;
    for (int t = 0; t < POLLS; t++) {
        bus(idx);
        if (P(MP_ACK) == (uint16_t)c->n) return true;
    }
    return false;
}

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
                ram[a] = (uint8_t)(w >> 8);
                ram[a + 1] = (uint8_t)w;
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

typedef struct { char op; int a, b; } ev_t;   // 'K' code, 'M' x y (left button), 'T' (ticks), 'X' a reset now
#define KEY(c) {'K', (c), 0}
#define CLICK(x, y) {'M', (x), (y)}
#define TICKS(n) {'T', (n), 0}
#define RESET {'X', 0, 0}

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

static char restore_and_leave(cpu_t *c) {
    send(c, MENU_EV_RESTORE);
    for (uint32_t i = 0; i < MENU_LEN / 2; i++) {
        uint16_t w = table[BUF_IDX + i];
        ram[2 * i] = (uint8_t)(w >> 8);
        ram[2 * i + 1] = (uint8_t)w;
    }
    uint32_t crc = crc32_update(0, ram, MENU_LEN);
    char res = crc == c->crc && crc == P32(MP_CRC) ? MENU_RES_PASS : MENU_RES_FAIL;
    send(c, (uint8_t)res);
    snapshot();
    // FINAL: poll MAGIC until the adapter has put the image in, then RESET + JMP $F80002 (the image's word 1).
    for (int t = 0; t < 10 && table[MAGIC_IDX] == BANNER_MARKER; t++) bus(MAGIC_IDX);
    if (table[MAGIC_IDX] == BANNER_MARKER) return 'L';
    for (int t = 0; t < 10 && romswitch_banner_up(&sw); t++) bus(1);
    return res;
}

// menu.S from its entry, then the events, then (if they didn't end it) ticks until the countdown does.
static run_t run(const ev_t *ev, int nev) {
    run_t o = {0};
    cpu_t c = {0};
    if (P(MP_STATUS) == MENU_ST_RESTORE) {   // started again by a reset: restore only
        c.crc = P32(MP_CRC);
        c.n = P(MP_ACK);
        o.result = restore_and_leave(&c);
        return o;
    }
    c.crc = crc32_update(0, ram, MENU_LEN);
    for (uint32_t i = 0; i < MENU_LEN; i++)
        if (!send(&c, ram[i])) { o.result = 'H'; goto untouched; }
    for (int i = 3; i >= 0; i--)
        if (!send(&c, (uint8_t)(c.crc >> (8 * i)))) { o.result = 'H'; goto untouched; }
    if (P(MP_STATUS) != MENU_ST_OK || P32(MP_CNT) != MENU_LEN || P32(MP_CRC) != c.crc) { o.result = 'H'; goto untouched; }
    c.confirmed = true;
    memset(ram + (MENU_COPPER - MENU_REGION), 0xee, MENU_STACK - MENU_COPPER);   // copper, sprite, variables, stack
    copy(&c);   // the whole screen
    bool done = false;
    for (int i = 0; i < nev && !done; i++) {
        bool ok = true;
        if (ev[i].op == 'X') { o.result = 'X'; return o; }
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
        if (!ok) break;   // lost: restore and leave
    }
    for (int t = 0; t < 1000 && !done; t++) {   // nothing left to press: the countdown (if any) ends it
        now_us += MENU_TICK_FRAMES * 20000;
        if (!send(&c, MENU_EV_TICK)) break;
        done = after(&c, &o);
    }
    o.synced = planes_synced();
    o.result = restore_and_leave(&c);
    return o;
untouched:
    if (!c.confirmed && memcmp(ram, orig, MENU_LEN)) ram_writes_unconfirmed++;
    snapshot();
    for (int t = 0; t < 10 && table[MAGIC_IDX] == BANNER_MARKER; t++) bus(MAGIC_IDX);
    for (int t = 0; t < 10 && table[MAGIC_IDX] != BANNER_MARKER && romswitch_banner_up(&sw); t++) bus(1);
    return o;
}

// ---- the rig

static uint8_t img[3][K256];

// Three images in the store, entry 0 the default and running; the menu opened by a link RESTART (the running image
// highlighted), its program started. countdown: a config with that countdown (-1: none stored).
static void open_menu(unsigned seed, int countdown) {
    host_reset_flash();
    memset(table, 0x5a, sizeof table);
    now_us = 1000000;
    miss_pct = 0;
    twice = dead = false;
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
    CHECK(romswitch_menu(&sw, false, sw.current));
    bus(BANNER_BLOCK / 2);   // the catch's JMP lands on the program's entry: it runs
    srand(seed);
    for (uint32_t i = 0; i < MENU_LEN; i++) orig[i] = ram[i] = (uint8_t)rand();
    ram_writes_unconfirmed = 0;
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

static void t_reset_while_shown_restores(void) {   // (Task 5 builds on this) a reset after the confirm: restore only
    open_menu(17, 0);
    ev_t ev[] = {KEY(0x4d), RESET};
    run_t o = run(ev, 2);
    CHECK(o.result == 'X' && memcmp(ram, orig, MENU_LEN) != 0);   // the menu is in RAM
    for (int k = 0; k < 200; k++) { now_us += 1000; romswitch_poll(&sw); }   // held in reset: no reads
    CHECK(P(MP_STATUS) == MENU_ST_RESTORE && P(MP_TARGET) == MENU_TG_CANCEL);
    reads++;
    romswitch_poll(&sw);   // reads again: it runs from its vectors
    run_t o2 = run(NULL, 0);
    CHECK(o2.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN));
    CHECK(serving(0) && snap.runs == 2);

    open_menu(18, 0);   // a reset during the backup: backed up again from the start
    cpu_t c = {0};
    for (uint32_t i = 0; i < 5000; i++) send(&c, ram[i]);
    for (int k = 0; k < 200; k++) { now_us += 1000; romswitch_poll(&sw); }
    CHECK(P(MP_ACK) == 0 && menu_run_state()->status == MR_RECEIVING);
    reads++;
    romswitch_poll(&sw);
    ev_t ev2[] = {KEY(0x45)};
    run_t o3 = run(ev2, 1);
    CHECK(o3.result == MENU_RES_PASS && !memcmp(ram, orig, MENU_LEN) && serving(0));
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
        {"menu run: reset while shown restores; reset in the backup starts over", t_reset_while_shown_restores},
    };
    return run_tests(tests, sizeof tests / sizeof tests[0]);
}
