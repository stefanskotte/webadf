// romnet phase 3, the adapter's side of a session: see romnet.h and romnet_proto.h.
#include "romnet.h"

#include <stdio.h>
#include "crc32.h"
#include "link.h"
#include "rom_bus.h"

static const uint32_t UNLOCK[6] = {RN_K2, RN_K3, RN_K4, RN_K5, RN_K6, RN_K7};

static unsigned entry_word(void *ctx, unsigned long i) { return rom_entry_word((const rom_entry_t *)ctx, (uint32_t)i); }

uint32_t romnet_overlay(const rom_entry_t *e, unsigned *n) {
    return (uint32_t)rn_overlay(entry_word, (void *)e, e->size == 256u * 1024u, n);
}

// The overlay's STATUS, its check word first: a driver that reads STATUS between the two writes sees them disagree.
static void status(romnet_t *r, uint16_t st) {
    rom_table_put(r->ov + RN_OV_CHECK, (uint16_t)~st);
    rom_table_put(r->ov + RN_OV_STATUS, st);
}

void romnet_knock(romnet_t *r, const rom_entry_t *e, uint32_t us) {
    r->knocks++;
    unsigned n;
    r->ov = romnet_overlay(e, &n);
    r->ovn = (uint16_t)n;
    r->k = 0;
    if (r->t_end) { uint32_t g = us - r->t_end; r->st_gap[g < 6000 ? 0 : g < 25000 ? 1 : g < 110000 ? 2 : 3]++; }
    r->t_knock = r->t_last = us;
    if (!r->ov) {
        r->end = RN_END_NOWINDOW;
        r->state = RS_NONE;
        printf("romnet    knock: this image has no padding for the overlay: no session\n");
        return;
    }
    r->state = RS_UNLOCK;
}

// ---- the DOWN frame, in the link's receive buffer: its words as the Amiga gets them (romnet_proto.h)

static uint32_t down_words(uint32_t len) { return 2 + (len + 1) / 2 + 2; }

static uint16_t down_word(uint32_t j, const uint8_t *data, uint32_t len, uint8_t seq) {
    const volatile uint8_t *d = data;   // (the USB RAM: byte by byte)
    if (j == 0) return seq;
    if (j == 1) return (uint16_t)len;
    uint32_t D = (len + 1) / 2;
    if (j < 2 + D) {
        uint32_t b = 2 * (j - 2);
        return (uint16_t)(d[b] << 8 | (b + 1 < len ? d[b + 1] : 0));
    }
    return 0;   // (the sum's words: the caller's)
}

// The sum over the DOWN frame's words before the sum (rn_sum), worked out once as it arrives (link.c, its CRC checked).
uint32_t romnet_down_sum(void) {
    uint32_t len;
    uint8_t seq;
    const uint8_t *data = link_net_down(&len, &seq);
    uint32_t s = 0, D = (len + 1) / 2;
    for (uint32_t j = 0; j < 2 + D; j++) s = rn_sum_step(s, down_word(j, data, len, seq));
    return s;
}

// Piece p into the overlay, then its status.
static void piece(romnet_t *r, uint8_t p) {
    uint32_t len;
    uint8_t seq;
    const uint8_t *data = link_net_down(&len, &seq);
    uint32_t per = r->ovn - RN_OV_DATA, from = (uint32_t)p * per, total = down_words(len), n = 0;
    uint32_t D = (len + 1) / 2;
    for (uint32_t j = from; j < total && n < per; j++, n++)
        rom_table_put(r->ov + RN_OV_DATA + n, j == 2 + D ? (uint16_t)(r->down_sum >> 16) : j == 3 + D ? (uint16_t)r->down_sum
                                                                                         : down_word(j, data, len, seq));
    rom_table_put(r->ov + RN_OV_COUNT, (uint16_t)n);
    r->piece = p;
    r->state = RS_DOWN;
    status(r, (uint16_t)(RN_ST_DOWN | p));
}

void romnet_down_arrived(romnet_t *r) {
    if (r->state == RS_DOWNWAIT) piece(r, 0);
}

// late: a DOWN the Amiga never began to read, there when its session locked (it came after the driver's last DOWNPOLL:
// a race, not a fault): refused all the same (the main board sends it again), not counted bad.
static void down_end_as(romnet_t *r, bool ok, bool late) {
    if (!r->down_in) return;
    if (!ok) { if (late) r->ref_late++; else if (r->state == RS_DOWN) r->ref_badsum++; else r->ref_aborted++; }
    r->down_done = true;
    r->down_ok = ok;
    if (ok) { r->downs++; r->s_downs++; } else if (!late) { r->downbad++; r->s_downbad++; }
    link_net_answer();   // the main board's NET POLL that brought it: delivered, or not
    r->down_in = false;
}
static void down_end(romnet_t *r, bool ok) { down_end_as(r, ok, false); }

// ---- the UP frame, into the link's send buffer

// Each word in: the Amiga's sum over [useq, len, data words] (rn_sum), and for the link the CRC-32 of [useq, data
// bytes], the data into the link's send buffer. After the data, the sum's two words.
static void up_word(romnet_t *r, uint16_t v) {
    if (r->up_w == 0xffff) return;   // (far more words than any frame: refused at its end)
    uint32_t w = r->up_w++;
    uint32_t D = ((uint32_t)r->up_len + 1) / 2;
    if (w >= 2 && r->up_len <= RN_MTU && w - 2 >= D) {   // the sum: high word, then low
        if (w - 2 == D) r->up_hi = v;
        else if (w - 2 == D + 1) r->up_hi = (uint16_t)((r->up_hi ^ (uint16_t)(r->up_sum >> 16)) | (v ^ (uint16_t)r->up_sum));   // 0: it checks
        return;
    }
    r->up_sum = rn_sum_step(r->up_sum, v);
    if (w == 0) {   // useq
        r->up_seq = (uint8_t)v;
        uint8_t b = (uint8_t)v;
        r->up_crc = crc32_update(0, &b, 1);
        return;
    }
    if (w == 1) { r->up_len = v; return; }
    if (r->up_len > RN_MTU) return;   // (refused at UPEND)
    uint32_t k = w - 2;
    volatile uint8_t *o = link_net_up();
    uint8_t b[2] = {(uint8_t)(v >> 8), (uint8_t)v};
    uint32_t m = 2 * k + 1 < r->up_len ? 2 : 1;
    o[2 * k] = b[0];
    if (m == 2) o[2 * k + 1] = b[1];
    r->up_crc = crc32_update(r->up_crc, b, m);
}

static void up_end(romnet_t *r) {
    uint32_t want = 2 + ((uint32_t)r->up_len + 1) / 2 + 2;
    bool ok = !r->up_bad && r->up_len <= RN_MTU && r->up_w == want && r->up_hi == 0;
    r->state = RS_OPEN;
    if (ok) { r->up_held = true; r->up_out = false; r->ups++; r->s_ups++; status(r, (uint16_t)(RN_ST_UPOK | r->up_seq)); }
    else { r->upbad++; r->s_upbad++; status(r, (uint16_t)(RN_ST_UPBAD | r->up_seq)); }
}

void romnet_lost(romnet_t *r, uint32_t n) {
    if (r->state == RS_UP && n) r->up_bad = true;   // words gone: the frame can't check (UPBAD at its end)
}

// ---- reads

static void say(romnet_t *r, uint32_t code, uint32_t us) {
    switch (code) {
    case RN_SAY_UPREQ:
        if (r->state != RS_OPEN) return;
        if (r->up_held || link_responding()) { r->s_busy++; status(r, RN_ST_BUSY); return; }   // the last UP not out yet
        r->state = RS_UP;
        r->up_w = 0;
        r->up_len = 0;
        r->up_hi = 0xffff;
        r->up_sum = 0;
        r->up_bad = false;
        status(r, RN_ST_UPGO);
        return;
    case RN_SAY_UPEND:
        if (r->state == RS_UP) up_end(r);
        return;
    case RN_SAY_DOWNREQ:
        if (r->state != RS_OPEN) return;
        if (r->down_in) { piece(r, r->piece); return; }   // (a held one resumes where it stopped: r->piece)
        r->state = RS_DOWNWAIT;
        r->t_down = us;
        status(r, RN_ST_OPEN);   // (not the last NODOWN still there: the driver waits for this one's answer)
        return;
    case RN_SAY_DOWNPOLL:   // (streaming: a DOWN frame if one is in, else NODOWN at once)
        if (r->state != RS_OPEN) return;
        if (r->down_in) { piece(r, r->piece); return; }   // (a held one resumes where it stopped: r->piece)
        if (r->mb_waiting) { status(r, RN_ST_DOWNSOON); return; }
        r->s_nodown++;
        status(r, RN_ST_NODOWN);
        return;
    case RN_SAY_UPWAIT:
        if (r->state == RS_OPEN) status(r, r->up_held ? RN_ST_BUSY : (r->down_in || r->mb_waiting) ? RN_ST_UPCLEAR_DOWN : RN_ST_UPCLEAR);
        return;
    case RN_SAY_NEXT0:
    case RN_SAY_NEXT0 + 1: {
        if (r->state != RS_DOWN || (code & 1) != (r->piece & 1)) return;   // (the other parity: the last NEXT again)
        uint32_t len;
        uint8_t seq;
        link_net_down(&len, &seq);
        uint32_t next = (uint32_t)r->piece + 1;
        if (next * (r->ovn - RN_OV_DATA) < down_words(len)) piece(r, (uint8_t)next);
        return;
    }
    case RN_SAY_DOWNOK:
    case RN_SAY_DOWNBAD:
        if (r->state != RS_DOWN) return;
        down_end(r, code == RN_SAY_DOWNOK);
        r->state = RS_OPEN;
        status(r, RN_ST_OPEN);
        return;
    case RN_SAY_RESULT:
        if (r->state == RS_OPEN) { r->state = RS_RESULT; r->res_n = 0; }
        return;
    case RN_SAY_INFO:
        if (r->state == RS_OPEN) { r->state = RS_INFO; r->res_n = 0; r->drv_want = 0; }
        return;
    default:
        return;
    }
}

bool romnet_read(romnet_t *r, const rom_entry_t *e, uint32_t idx, uint32_t us) {
    if (r->state == RS_NONE) return false;
    r->t_last = us;
    r->last_idx = idx;
    if (r->state == RS_UNLOCK) {
        // Before the first unlock word, other reads are the OS: the driver waits out RN_KNOCK_WAIT_US with interrupts on
        // (bench 2026-11-30: under Disable() it was 2 ms of every session's interrupts-off time). After it, the six come
        // in a row or the knock was by chance.
        if (idx != UNLOCK[r->k]) {
            if (r->k == 0) return true;
            romnet_close(r, e, RN_END_UNLOCK);
            return false;
        }
        if (++r->k < 6) return true;
        r->sessions++;
        r->t_open = us;
        r->s_ups = r->s_upbad = r->s_downs = r->s_downbad = r->s_nodown = r->s_busy = 0;
        r->state = RS_OPEN;
        status(r, RN_ST_OPEN_KT);   // (OPEN, and the knock's wait may be with interrupts on: the driver learns it here)
        return true;
    }
    if (idx - r->ov < r->ovn) return true;   // the driver polling the overlay
    if (idx - RN_WIN < 0x10000u) {
        uint16_t v = (uint16_t)(idx - RN_WIN);
        if (r->state == RS_UP) { up_word(r, v); return true; }
        if (r->state == RS_INFO) {
            if (!r->drv_want) {   // the count, or an older driver's first word (16 words, no count)
                if (v && v <= RN_INFO_MAX) { r->drv_want = (uint8_t)v; return true; }
                r->drv_want = 16;
            }
            if (r->res_n < RN_INFO_MAX) r->drv[r->res_n] = v;
            if (++r->res_n == r->drv_want) { r->drv_n = r->drv_want; r->state = RS_OPEN; r->drv_infos++; }
            return true;
        }
        if (r->state == RS_RESULT) {
            r->res[r->res_n++] = v;
            if (r->res_n == 3) {
                printf("romnet    romnettest: %u frames, %u echoed right, %u wrong\n", r->res[0], r->res[1], r->res[2]);
                r->state = RS_OPEN;
            }
            return true;
        }
    } else if (idx - RN_SAY < RN_SAY_COUNT) {
        if (r->state == RS_INFO) r->state = RS_OPEN;   // (an INFO cut short: the driver goes on, the record is dropped)
        if (idx - RN_SAY == RN_SAY_LOCK) { romnet_close(r, e, RN_END_LOCK); return false; }
        say(r, idx - RN_SAY, us);
        return true;
    }
    // Anything else: not the driver's (an interrupt's code, a crash, a reset's vector fetch): the overlay goes now.
    r->strays++;
    romnet_close(r, e, RN_END_STRAY);
    return false;
}

bool romnet_poll(romnet_t *r, const rom_entry_t *e, uint32_t us) {
    if (r->state == RS_NONE) return false;
    if (r->state == RS_UNLOCK) {
        if (us - r->t_knock > RN_UNLOCK_US) { romnet_close(r, e, RN_END_UNLOCK); return false; }
        return true;
    }
    if (us - r->t_last > RN_IDLE_US) { romnet_close(r, e, RN_END_IDLE); return false; }
    if (us - r->t_open > RN_SESSION_MAX_US) { romnet_close(r, e, RN_END_MAX); return false; }
    if (r->state == RS_DOWNWAIT && us - r->t_down > RN_DOWN_WAIT_US) {
        r->state = RS_OPEN;
        r->s_nodown++;
        status(r, RN_ST_NODOWN);
    }
    return true;
}

void romnet_close(romnet_t *r, const rom_entry_t *e, int why) {
    bool opened = r->state != RS_UNLOCK && r->state != RS_NONE, unlocking = r->state == RS_UNLOCK;
    bool late = why == RN_END_LOCK && r->state == RS_OPEN;   // (a DOWN in now: never asked for, see down_end_as)
    bool reading = r->state == RS_DOWN;                     // (a DOWN read in part)
    uint32_t us = r->t_last - r->t_open;
    if (r->ov && r->state != RS_NONE)
        for (uint32_t i = r->ov; i < r->ov + r->ovn; i++) rom_table_put(i, rom_entry_word(e, i));   // the image's words
    r->state = RS_NONE;
    r->end = (uint8_t)why;
    // A DOWN still in the link's buffer, not asked for (late) or read in part: held for the next session (RN_HOLD_US,
    // romnet_idle) unless the session ended badly (then refused: the main board sends it again).
    bool hold = r->down_in && (why == RN_END_LOCK) && (late || reading);
    if (!hold) down_end_as(r, false, late);
    if (opened) {
        uint32_t f = (uint32_t)r->s_ups + r->s_downs;
        r->st_us += us;
        if (us > r->st_us_max) r->st_us_max = us;
        r->st_frames += f;
        if (f > r->st_frames_max) r->st_frames_max = f;
    }
    r->t_end = r->t_last | 1;
    // An UP frame the main board hasn't acked: let go now, so the link's other commands are answered again (their
    // answers go where it is). Dropped only if no answer took it out: the one just sent for a DOWN waiting (down_end
    // above) carries it too (bench 2026-11-30: every ping's UP was logged DROP, yet routed and answered).
    // (With a DOWN held, its POLL's answer is still to come and carries the UP: kept. After a LOCK it is kept too, for
    // the main board's next POLL, which takes it session or not; the link's other commands answer BUSY meanwhile
    // (link.c), and romnet_idle drops it past RN_HOLD_US. So the driver needn't wait for it with interrupts off.)
    bool keep = hold || why == RN_END_LOCK;
    bool dropped = r->up_held && !r->up_out && !keep;
    if (dropped) r->updrop++;
    if (!keep) r->up_held = false;
    static const char *const how[] = {"", "locked", "a stray read", "no read for 50 ms", "over a second",
                                      "a knock without its unlock", "no padding for its overlay"};
    if (unlocking || why == RN_END_NOWINDOW) {
        printf("romnet    knock: %s (read %05lx)\n", how[why], (unsigned long)r->last_idx);
    } else if (opened && (why != RN_END_LOCK || r->s_upbad || r->s_downbad || dropped)) {
        // Every session that went wrong (not locked, a frame bad, refused or dropped): what it did, for the bench. Not
        // the others: a driver's idle sessions, ten a second (bench 2026-11-30).
        printf("romnet    session %s %lu ms: up %u bad %u busy %u%s, down %u bad %u\n", how[why], (unsigned long)(us / 1000),
               r->s_ups, r->s_upbad, r->s_busy, dropped ? " DROP" : "", r->s_downs, r->s_downbad);
    }
}

#ifndef WIFIROM_SIM
#include "hardware/structs/pio.h"
#include "hardware/sync.h"
#include "hardware/timer.h"

// The session, on the adapter: woken by a knock (romserve.c's main loop), it logs every read (rom_bus.h: the log with
// no half skipped; the driver runs from RAM, so they are all its own and few) and feeds them to romnet_read, in a tight
// loop with interrupts off as the menu's follow loop. With the log empty, the timeouts and, unless an UP frame is being
// written into the link's send buffer, the link (every turn) and the LED and the trial's watchdog (busy, every ms).
void romnet_session(const rom_entry_t *e, void (*busy)(void)) {
    romnet_t *r = link_net();
    uint32_t irq = save_and_disable_interrupts();
    rom_bus_log_all_start();
    romnet_knock(r, e, time_us_32());
    uint32_t prev = 0, tick = time_us_32();
    bool first = true;
    while (r->state != RS_NONE) {
        if (!(pio1_hw->fstat & (1u << (PIO_FSTAT_RXEMPTY_LSB + ROM_BUS_LOG_SM)))) {
            uint32_t w = pio1_hw->rxf[ROM_BUS_LOG_SM];
            uint32_t gap = first ? 0 : ROM_BUS_LOG_GAP(prev, w);
            if (gap) romnet_lost(r, gap);
            first = false;
            prev = w;
            romnet_read(r, e, ROM_BUS_LOG_IDX(w), time_us_32());
            continue;
        }
        uint32_t now = time_us_32();
        if (!romnet_poll(r, e, now)) break;
        if (romnet_streaming(r)) continue;
        link_poll();
        if (now - tick >= 1000) { tick = now; busy(); }
    }
    rom_bus_log_stop();
    rom_bus_knock_start();
    restore_interrupts(irq);
}
#endif

void romnet_idle(romnet_t *r, uint32_t us) {
    // An UP kept past a LOCK that no POLL has taken (no main board pumping: `rom net off`): dropped, the link free again.
    if (r->state == RS_NONE && r->up_held && !r->down_in && r->t_end && us - r->t_end > RN_HOLD_US) {
        if (!r->up_out) r->updrop++;
        r->up_held = false;
    }
    // A DOWN held past a session's end that no session has come for: refused now (counted late), its POLL answered.
    if (r->state == RS_NONE && r->down_in && r->t_end && us - r->t_end > RN_HOLD_US) {
        r->piece = 0;
        down_end_as(r, false, true);
        // the UP held with it went out in that answer (up_out): let go, so the link's other answers may use its buffer
        if (r->up_held && !r->up_out) r->updrop++;
        r->up_held = false;
    }
}
