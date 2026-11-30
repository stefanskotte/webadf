// romnet phase 1, the transport spike: the adapter's side of banner/netspike.S. See netspike.h.
#include "netspike.h"

#include <stdio.h>
#include <string.h>
#include "netspike_rom.h"
#include "rom_bus.h"

#ifdef WIFIROM_SIM
#define ns_barrier() __sync_synchronize()
#else
#include "hardware/sync.h"
#define ns_barrier() __dmb()   // the window's words in SRAM before NS_SEQ says they are there
#endif

#define P_IDX (NS_PARAMS / 2)
#define SAY(code) (NS_SAY_IDX + (code))

_Static_assert(NS_RX >= 0x400 && NS_RX + 2 * NS_RX_WORDS <= NS_SAY && NS_SAY + 2 * 8 <= NS_WIN &&
               NS_WIN + NS_WIN_BYTES <= NS_LOGGED, "the receive window, the say words, the send window: apart, clear of "
               "the vectors, all where the log takes reads (A17 = 0)");
_Static_assert(NS_LOGGED == 0x40000 && BANNER_BLOCK >= NS_LOGGED && BANNER_PARAMS >= NS_LOGGED && BANNER_MAGIC >= NS_LOGGED,
               "the program, its parameters and FINAL where the log takes nothing (A17 = 1)");
_Static_assert(NS_STATE >= NS_LOGGED && NS_STATE + sizeof(netspike_t) + 16 <= BANNER_BLOCK, "netspike_t fits the scratch area");
_Static_assert((NS_KB_MAX * 512u) % NS_UNROLL == 0 && NS_KB_MAX * 512u / NS_UNROLL <= 0xffff, "NS_SBLK fits a word");
_Static_assert((NS_LOOK & (NS_LOOK - 1)) == 0 && NS_LOOK <= 8, "the ring is a power of two, the holes a byte");

static void put(uint32_t off, uint16_t v) { rom_table_put(P_IDX + off / 2, v); }

netspike_t *netspike_state(void) {
    uintptr_t p = ((uintptr_t)ROM_TABLE + NS_STATE + 15) & ~(uintptr_t)15;
    return (netspike_t *)p;
}

uint32_t netspike_send_words(uint32_t kb) { return kb * 512u; }
uint32_t netspike_chunks(uint32_t kb) { return (kb * 1024u + 2 * NS_RX_WORDS - 1) / (2 * NS_RX_WORDS); }

void netspike_install(uint32_t kb) {
    for (uint32_t i = 0; i < 4; i++) rom_table_put(i, netspike_head[i]);
    for (uint32_t w = BANNER_BLOCK / 2; w < (BANNER_BLOCK + BANNER_BLOCK_SIZE) / 2; w++)
        rom_table_put(w, netspike_block[w - BANNER_BLOCK / 2]);
    put(NS_ACK, 0);
    put(NS_SEQ, 0);
    put(NS_DONE, 0);
    put(NS_SBLK, (uint16_t)(netspike_send_words(kb) / NS_UNROLL));
    put(NS_CHUNKS, (uint16_t)netspike_chunks(kb));
}

void netspike_start(netspike_t *r, uint32_t kb, uint32_t us, uint32_t reads, uint32_t late) {
    memset(r, 0, sizeof *r);
    r->kb = kb;
    r->s_words = netspike_send_words(kb);
    r->expect = NS_SEED_TX;
    r->chunks = netspike_chunks(kb);
    r->r_next = NS_SEED_RX;
    r->t_start = r->t_last = us;
    r->reads0 = reads;
    r->late0 = late;
}

void netspike_logging(netspike_t *r) {
    if (r->reset) return;
    r->acked = true;
    put(NS_ACK, 1);
}

bool netspike_timed(const netspike_t *r) { return r->phase == NSP_SEND || r->phase == NSP_RECV; }

void netspike_abort(netspike_t *r, uint32_t us) {
    if (r->phase == NSP_SEND) r->s_t1 = us;
    if (r->phase == NSP_RECV) r->r_t1 = us;
    r->phase = NSP_ABORTED;
}

void netspike_reset(netspike_t *r) {
    r->reset = true;
    r->acked = false;
    put(NS_ACK, 0);
    if (r->phase != NSP_DONE) r->phase = NSP_ABORTED;
}

void netspike_lost(netspike_t *r, uint32_t n) {
    if (r->phase == NSP_SEND) r->lost += n;
    if (r->phase == NSP_RESULT) r->f_n = 0xff;   // FAIL's values may be one short: wait for its next turn
}

void netspike_warm(void) {
    netspike_t w;
    netspike_start(&w, 2, 0, 0, 0);
    w.acked = true;   // (not netspike_logging: that would tell the program)
    netspike_read(&w, SAY(NS_SAY_START), 0);
    uint16_t v = NS_SEED_TX;
    for (int i = 0; i < 16; i++, v = ns_lfsr(v)) netspike_read(&w, NS_WIN_IDX + v, 0);
    netspike_read(&w, SAY(NS_SAY_END), 0);
    w.phase = NSP_RECV;   // (the receive's window path too: no fill, no table write)
    for (int i = 0; i < 4; i++) netspike_read(&w, NS_RX_IDX + i, 0);
}

// ---- the send's check

// The check moves on past e_k: m 1 if e_k never came (a hole: dropped, unless it turns up within NS_LOOK words).
static void advance(netspike_t *r, unsigned m) {
    r->ring[r->k & (NS_LOOK - 1)] = r->expect;
    if (r->holes & 1u << (NS_LOOK - 1)) r->dropped++;   // a hole NS_LOOK back: it isn't coming
    r->holes = (uint8_t)(r->holes << 1 | m);
    r->expect = ns_lfsr(r->expect);
    r->k++;
}

// A data word v. In order: the next of the pattern. Else, ahead by j <= NS_LOOK (the j before it dropped, for now), a
// word already passed (a hole filled late: reordered; else seen again: a duplicate), further ahead (up to NS_RESYNC:
// a run of words lost, all dropped; the check picks up from there), or none of them (bad: the word expected, damaged).
// Only the first case is the hot path; the others cost time only once something has gone wrong (and what the log loses
// meanwhile is counted too).
#define NS_RESYNC 512
static void send_word(netspike_t *r, uint16_t v) {
    r->data++;
    if (v == r->expect) { r->ok++; advance(r, 0); return; }
    uint16_t e = r->expect;
    unsigned j = 1;
    for (; j <= NS_LOOK; j++) {
        e = ns_lfsr(e);
        if (v == e) break;
    }
    if (j > NS_LOOK) {
        for (unsigned m = 1; m <= NS_LOOK && m <= r->k; m++) {
            if (r->ring[(r->k - m) & (NS_LOOK - 1)] != v) continue;
            if (r->holes & 1u << (m - 1)) { r->holes &= (uint8_t)~(1u << (m - 1)); r->reordered++; }
            else r->dups++;
            return;
        }
        for (; j <= NS_RESYNC; j++) {
            e = ns_lfsr(e);
            if (v == e) break;
        }
        if (j > NS_RESYNC) { r->bad++; advance(r, 0); return; }
    }
    for (unsigned i = 0; i < j; i++) advance(r, 1);
    r->ok++;
    advance(r, 0);
}

// The end marker: what never came is dropped; what came beyond the count, extra.
static void end_send(netspike_t *r, uint32_t us) {
    r->s_t1 = us;
    for (unsigned m = 0; m < NS_LOOK; m++) r->dropped += r->holes >> m & 1;
    r->holes = 0;
    if (r->k < r->s_words) r->dropped += r->s_words - r->k;
    if (r->k > r->s_words) r->extra = r->k - r->s_words;
    r->phase = NSP_SENT;
    r->late_sent = rom_bus_late();
}

// ---- the receive

// Chunk `filled` into the window, then NS_SEQ (the 68000 reads the window as soon as NS_SEQ moves).
static void fill(netspike_t *r) {
    for (uint32_t i = 0; i < NS_RX_WORDS; i++) {
        rom_table_put(NS_RX_IDX + i, r->r_next);
        r->r_next = ns_lfsr(r->r_next);
    }
    r->filled++;
    ns_barrier();
    put(NS_SEQ, (uint16_t)r->filled);
}

void netspike_read(netspike_t *r, uint32_t idx, uint32_t us) {
    uint32_t d = idx - NS_WIN_IDX;
    if (r->phase == NSP_SEND) {   // the hot path: one read every 0.56 us at best
        if (d < NS_WIN_WORDS) send_word(r, (uint16_t)d);
        else if (idx == SAY(NS_SAY_END)) { end_send(r, us); r->t_last = us; }
        else r->fetches++;
        return;
    }
    if (r->phase == NSP_RECV && idx - NS_RX_IDX < NS_RX_WORDS) {
        if (!r->r_seen) { r->r_seen = true; r->r_t0 = us; }
        r->r_t1 = us;
        r->r_reads++;
        return;
    }
    if (r->phase == NSP_RESULT && d < NS_WIN_WORDS) {   // FAIL's values, in order, after a FAIL
        if (r->f_n >= 4) return;
        r->f[r->f_n++] = (uint16_t)d;
        if (r->f_n == 4) { r->result = 'F'; r->phase = NSP_DONE; put(NS_DONE, 1); r->late_res = rom_bus_late(); }
        return;
    }
    if (idx - NS_SAY_IDX >= 8) {
        if (d < NS_WIN_WORDS && r->phase != NSP_DONE) r->stray++;   // a window read outside the send
        return;
    }
    uint32_t say = idx - NS_SAY_IDX;
    if (r->phase == NSP_ABORTED || r->phase == NSP_DONE) return;
    r->t_last = us;
    switch (say) {
    case NS_SAY_START:
        if (r->phase == NSP_HELLO && r->acked) { r->phase = NSP_SEND; r->s_t0 = us; }
        break;
    case NS_SAY_REQ:
    case NS_SAY_REQ + 1:
        // Chunk `filled` wanted (its parity), the send over: put it in. A request with the other parity is the last one
        // seen again (the 68000 polled it until NS_SEQ moved).
        if ((r->phase == NSP_SENT || r->phase == NSP_RECV) && (say & 1) == (r->filled & 1) && r->filled < r->chunks) {
            if (r->phase == NSP_SENT) r->phase = NSP_RECV;
            fill(r);
        }
        break;
    case NS_SAY_PASS:
        if (r->phase == NSP_RECV || r->phase == NSP_SENT) {
            r->result = 'P';
            r->phase = NSP_DONE;
            put(NS_DONE, 1);
            r->late_res = rom_bus_late();
        }
        break;
    case NS_SAY_FAIL:   // (again in RESULT: the program's next turn of the five reads, from the start)
        if (r->phase == NSP_RECV || r->phase == NSP_SENT || r->phase == NSP_RESULT) { r->phase = NSP_RESULT; r->f_n = 0; }
        break;
    default:   // HELLO (the program waiting for NS_ACK), END outside the send
        break;
    }
}

void netspike_restore(const rom_entry_t *e) {
    for (uint32_t i = NS_RX_IDX; i < NS_RX_IDX + NS_RX_WORDS; i++) rom_table_put(i, rom_entry_word(e, i));
}

// ---- the log

// n per second over us microseconds (0 if no time).
static uint32_t per_s(uint32_t n, uint32_t us) { return us ? (uint32_t)((uint64_t)n * 1000000u / us) : 0; }

void netspike_log(const netspike_t *r, uint32_t reads, uint32_t late) {
    uint32_t errors = r->dropped + r->dups + r->reordered + r->bad + r->extra + r->lost;
    bool sent = r->s_t1 && r->s_t0;
    uint32_t sus = sent ? r->s_t1 - r->s_t0 : 0;
    if (!r->acked && r->phase == NSP_HELLO) {
        printf("netspike  the program got no ACK (the log never started)\n");
    } else if (!sent) {
        printf("netspike  send: never started\n");
    } else {
        printf("netspike  send: %lu of %lu words in %lu us, %lu words/s (%lu B/s); %lu errors (lost %lu, dropped %lu, dup %lu, "
               "reordered %lu, bad %lu, extra %lu); %lu fetches filtered\n", (unsigned long)r->ok, (unsigned long)r->s_words,
               (unsigned long)sus, (unsigned long)per_s(r->ok, sus), (unsigned long)per_s(2 * r->ok, sus), (unsigned long)errors,
               (unsigned long)r->lost, (unsigned long)r->dropped, (unsigned long)r->dups, (unsigned long)r->reordered,
               (unsigned long)r->bad, (unsigned long)r->extra, (unsigned long)r->fetches);
    }
    uint32_t rus = r->r_seen ? r->r_t1 - r->r_t0 : 0, rwords = r->result == 'P' ? r->chunks * NS_RX_WORDS : 0;
    if (r->result == 'P')
        printf("netspike  receive: %lu words (%lu chunks) in %lu us, %lu words/s (%lu B/s): PASS\n", (unsigned long)rwords,
               (unsigned long)r->chunks, (unsigned long)rus, (unsigned long)per_s(rwords, rus),
               (unsigned long)per_s(2 * rwords, rus));
    else if (r->result == 'F')
        printf("netspike  receive: FAIL at chunk %u word %u: got %04x, want %04x (%lu of %lu chunks put in)\n", r->f[0], r->f[1],
               r->f[2], r->f[3], (unsigned long)r->filled, (unsigned long)r->chunks);
    else
        printf("netspike  receive: no result (%lu of %lu chunks put in, %lu window reads)\n", (unsigned long)r->filled,
               (unsigned long)r->chunks, (unsigned long)r->r_reads);
    bool good = sent && errors == 0 && r->ok == r->s_words && r->result == 'P' && late == r->late0;
    // late, by where it fell: the HELLO and the send, the receive (the window's refills), the result and the hand-back
    uint32_t ls = r->late_sent ? r->late_sent : r->late0, lr = r->late_res ? r->late_res : ls;
    printf("netspike  done: %lu KB each way, %s%s; late %lu (send %lu, receive %lu, after %lu), %lu reads, %lu stray, "
           "longest away %lu us\n", (unsigned long)r->kb, good ? "no errors" : "ERRORS",
           r->reset ? " (a reset while it ran)" : r->phase == NSP_ABORTED ? " (aborted)" : "",
           (unsigned long)(late - r->late0), (unsigned long)(ls - r->late0), (unsigned long)(lr - ls),
           (unsigned long)(late - lr), (unsigned long)(reads - r->reads0), (unsigned long)r->stray,
           (unsigned long)r->busy_us_max);
}
