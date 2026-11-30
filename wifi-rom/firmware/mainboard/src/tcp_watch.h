#pragma once
/*
 * The board's TCP to the Amiga as the link sees it (romnet root cause, bench 634a5cda: ssthresh 1072 said a loss or
 * an RTO happened, nothing said how many, where, or what they cost). Every segment lwIP sends down the link and every
 * ACK the Amiga sends up, for the connection carrying data down (Transfer's); passive, it only counts. romnet_router.c
 * feeds it under the lwIP lock; rom_xfer.c takes a snapshot at each file's start and end (`rom xfer stats`, per file).
 * Pure C: the host model (sim/test/test_romnet.c) runs it beside its lwIP model and checks it against the truth.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t segs, bytes;        // data segments sent down (retransmissions too), their payload
    uint32_t again, again_bytes; // ... of them retransmissions (a segment's end at or below the highest sent)
    uint32_t rto, fast;          // retransmission episodes: by the timer (fewer than 3 dup ACKs before), by 3 dup ACKs
    uint32_t rto_spurious;       // ... an RTO whose next ACK went past what it resent with no dup ACK before: the Amiga
                                 //     had the data, its ACKs were lost or late (the UP path)
    uint32_t rto_tail;           // ... an RTO with no dup ACK before whose next ACK covered only what it resent: the last
                                 //     segments sent were lost on the way down, nothing after them to tell
    uint32_t dupacks, acks;      // the Amiga's ACKs: duplicates (lwIP's test: same ack, no data, same window), all
    uint32_t ring_lost;          // data segments the router's ring had no room for (dropped before the link)
    uint32_t idle_ms;            // nothing in flight (all acked): what TCP was given to send was all sent and acked
    uint32_t rto_wait_ms;        // from the last progress (a new ACK) to each RTO's first retransmission
    uint32_t gap_max_ms;         // the longest wait for a new ACK with data in flight
    uint32_t rtt_max_ms, rtt_sum_ms, rtt_n;   // a segment's send to the ACK covering it (one timed at a time; none resent)
    uint32_t wnd_min;            // the Amiga's smallest window said (its receive buffer: what Transfer hasn't read yet)
    uint32_t rwnd_ms;            // time the Amiga's window held the board back (in flight + an MSS past it): the Amiga's
                                 // side not keeping up (Transfer and Roadshow on its 68000), not the link or TCP
} tw_counts_t;

typedef struct {
    tw_counts_t n;
    bool on, rec, idle, check, timing;
    uint16_t sport, dport;   // the board's port and the Amiga's
    uint32_t hi, una, wnd, rec_hi, chk_end, rt_end;
    uint8_t dup_run, chk_dups;
    uint32_t t_progress, t_idle, t_rt, t_ev;
} tcp_watch_t;

void tw_reset(tcp_watch_t *w);
// A datagram lwIP sends to the Amiga (rn0_output); queued: the ring took it (false: dropped there).
void tw_down(tcp_watch_t *w, const uint8_t *ip, size_t n, uint32_t ms, bool queued);
// A datagram from the Amiga to the board itself (romnet_router_up, NAT_LOCAL).
void tw_up(tcp_watch_t *w, const uint8_t *ip, size_t n, uint32_t ms);
// A file starts: time with nothing in flight counts from now (not the idle before it), and the maxima and minimum
// start again.
void tw_mark(tcp_watch_t *w, uint32_t ms);
// b - a, counter by counter (the maxima: b's)
void tw_diff(const tw_counts_t *a, const tw_counts_t *b, tw_counts_t *d);
