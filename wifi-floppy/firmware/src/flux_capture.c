#include "flux_capture.h"
#include "flux_bits.h"
#include "mfm.h"
#include "psram_image.h"
#include "wf_log.h"
#include "hardware/dma.h"
#include "hardware/clocks.h"
#include "hardware/sync.h"
#include "cap_queue.h"
#include "pico/time.h"
#include <string.h>
#if WF_PNET_LOOP
#include "pnet_rx.h"
#endif

/*
 * WHY A RING AND NOT AN INTERRUPT PER INTERVAL.
 *
 * A written track is ~200 ms of flux with a transition every 4-8 us: on the
 * order of 25,000-50,000 of them, one every few microseconds. An interrupt
 * each would spend most of core0 on prologue and epilogue, on the same core
 * that has to keep servicing the floppy bus. The PIO's RX FIFO is 8 deep --
 * about 32 us -- so polling it directly is not an option either.
 *
 * So the DMA writes into a power-of-two ring and nothing interrupts at all.
 * The service loop reads how far the DMA has got and consumes up to there.
 * 4096 words is ~16 ms of headroom against a loop that turns over every 1-2 ms,
 * which is margin of about ten to one.
 */
#define RING_WORDS      4096u
#define RING_BYTES      (RING_WORDS * 4u)
#define RING_ORDER      14              /* 2^14 == RING_BYTES */

/* One HD write, lead gap included (flux_bits.h says how it is sized). */
#define MFM_BUF_BYTES   FLUX_CAPTURE_BUF_BYTES

static uint32_t ring[RING_WORDS] __attribute__((aligned(RING_BYTES)));
static uint8_t  mfm_buf[MFM_BUF_BYTES];

static PIO      cap_pio;
static uint     cap_sm;
static int      cap_dma = -1;
/* Words the DMA had written when the channel was last started; words_now() adds what it has written since. The
 * count is NORMAL mode's maximum, not 0xffffffff: on the RP2350 that is ENDLESS, whose count never moves. At one
 * word per 4 us at best it lasts 17 minutes of unbroken flux, and every start reloads it. */
#define CAP_COUNT       0x0fffffffu
static uint32_t cap_base;
/* DF0's writes, as spans of those words (cap_queue.h). */
static cap_queue_t queue;
/* A taken write whose bits (mfm_buf) are still being decoded: set by the take, cleared by flux_capture_done() --
 * and by flux_capture_timeout() once it has stood for FLUX_CAPTURE_MAX_MS, so a missed done cannot shut the
 * PaulaNET capture out for good. */
static volatile bool held;
static volatile uint32_t held_at_ms;
static uint32_t pio_hz;
/* The capture channel's configuration, EN set: cap_start() re-applies it to start a capture. Between
 * captures the channel is paused (cap_pause) and flux_in keeps running (flux_capture_init). */
static dma_channel_config cap_cfg;
/* flux_in's first instruction: an arm sends the machine there instead of disabling it. */
static uint     cap_pc0;

static flux_bits_t bits;

// Diagnostics for flux_capture_result_t (and, the backlog, for a raw capture). Reset as a write's first word is read.
static uint32_t d_max_backlog, d_max_gap_ms, d_last_poll_ms;
static uint32_t d_cells[3], d_ns_min, d_ns_max, d_glitches;
#if WF_WRITE_DIAG
static flux_odd_t d_odd[FLUX_ODD_MAX];
static unsigned d_odd_n;            // recorded
static uint32_t d_odd_more;         // seen past FLUX_ODD_MAX
static uint32_t d_hist[4];          // the last four intervals, newest at [3]
unsigned flux_capture_odd(const flux_odd_t **out, uint32_t *more) { *out = d_odd; *more = d_odd_more; return d_odd_n; }
#endif
static uint32_t d_count, d_lead_ns, d_min_at;   // HANDOFF 3av (b)
#if WF_PNET_LOOP
// The PaulaNET raw capture (flux_capture.h): one at a time, armed only while flux_capture_idle(). It shares the ring
// and mfm_buf with DF0's writes, and a DF0 write always wins: its arm drops whatever raw capture stands.
static volatile bool armed;         /* raw: WGATE still asserted (or a pre-arm standing) */
static volatile uint32_t armed_at_ms;
static volatile bool ended;         /* raw: set by disarm, cleared by the take */
static volatile uint32_t raw_end;   /* raw: the ring index it ended at */
static uint32_t raw_read;           /* raw: the ring index we have consumed to */
static pnet_rx_t raw_rx;
static volatile uint64_t raw_ended_us;
// The PRE-ARM (pnet_loop.h): a raw capture armed by core0's loop ahead of a DF1 batch, claimed by
// no write yet. While it stands the capture is armed (flux_capture_idle is false, so nothing else
// arms over anything), the poll consumes nothing, and the timeout does not run -- it is not a
// write. Every WGATE assert ends it: a DF1 batch claims it, anything else cancels it, and a DF0
// arm cancels it itself (flux_capture_arm, below) before it arms. flux_in's start PC, for the raw arms.
static volatile bool prearmed;
#endif

static void consume(uint32_t word) {
    const uint32_t ns = flux_counter_to_ns(word, pio_hz);
    // Word 0 is not a flux interval: arming only restarts flux_in, so it
    // counts from the arm (or carries the previous capture's count) to the
    // first edge. Measured 2026-10-04 (HANDOFF 3av): the sub-3000 ns minimum
    // that made rev B look glitched was word 0 every time (lead 2613 ns,
    // shortest at word 0), and every real interval was >= 3333 ns. It is
    // logged as `lead` and kept out of the statistics -- min/max, cells and
    // `short` describe the line, not the arm. Still fed to the decoder: it
    // lands before the first sync, where the decoder looks for nothing.
    if (d_count == 0) {
        d_lead_ns = ns;
    } else {
        const int c = mfm_interval_to_bits(ns);
        if (c >= 2 && c <= 4) d_cells[c - 2]++;
        if (ns < d_ns_min) { d_ns_min = ns; d_min_at = d_count; }
        if (ns > d_ns_max) d_ns_max = ns;
        if (flux_ns_is_glitch(ns)) d_glitches++;
    }
#if WF_WRITE_DIAG
    // Fill in the "after" neighbours of the odd ones recorded within the last four words.
    for (unsigned i = 0; i < d_odd_n; i++) {
        const uint32_t k = d_count - d_odd[i].at;      // 1..4: this is after-neighbour k
        if (k >= 1u && k <= 4u) d_odd[i].ns[4 + k] = ns;
    }
    if (d_count && (ns < 3000u || ns > 9000u)) {
        if (d_odd_n < FLUX_ODD_MAX) {
            flux_odd_t *o = &d_odd[d_odd_n++];
            o->at = d_count;
            for (unsigned j = 0; j < 4; j++) o->ns[j] = d_hist[j];
            o->ns[4] = ns;
            for (unsigned j = 5; j < 9; j++) o->ns[j] = 0;
        } else {
            d_odd_more++;
        }
    }
    d_hist[0] = d_hist[1]; d_hist[1] = d_hist[2]; d_hist[2] = d_hist[3]; d_hist[3] = ns;
#endif
    d_count++;
    flux_bits_feed(&bits, ns);
}

void flux_capture_init(PIO pio, uint sm) {
    cap_pio = pio;
    cap_sm  = sm;
    cap_dma = dma_claim_unused_channel(true);
    pio_hz  = clock_get_hz(clk_sys);   /* flux_in runs at clkdiv 1.0 */

    dma_channel_config c = dma_channel_get_default_config(cap_dma);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_32);
    channel_config_set_read_increment(&c, false);
    channel_config_set_write_increment(&c, true);
    // Wrap the WRITE address every RING_BYTES, so the channel never finishes
    // and never needs re-arming. The buffer is aligned to its own size
    // because the hardware wrap requires it.
    channel_config_set_ring(&c, true, RING_ORDER);
    channel_config_set_dreq(&c, pio_get_dreq(pio, sm, false));
    cap_cfg = c;
    dma_channel_configure(cap_dma, &c, ring, &pio->rxf[sm], CAP_COUNT, false);

    cq_init(&queue);
    flux_bits_init(&bits, mfm_buf, sizeof mfm_buf);
    cap_pc0 = pio_sm_get_pc(pio, sm);    // flux_in_program_init left it at the program's start
    // flux_in runs from here on, and its enable bit is never written again. pio2's CTRL holds the
    // enable bits of every machine on the block -- the radio's too -- and the radio's SDK driver
    // read-modify-writes that register from core1 with no lock: an enable or disable here racing
    // one of those would undo the other (HANDOFF backlog, "pio2 CTRL"). This runs on core0 before
    // core1 starts. With no capture running, the channel is paused and flux_in's FIFO, which it
    // pushes with `noblock`, fills and then drops: nothing reaches the ring.
    pio_sm_set_enabled(pio, sm, true);
}

/* Stops the capture's channel through the atomic CLR alias of its non-triggering control
 * register: no more words reach the ring. flux_in keeps running. */
static void cap_pause(void) {
    hw_clear_bits(&dma_hw->ch[cap_dma].al1_ctrl, DMA_CH0_CTRL_TRIG_EN_BITS);
}

#if WF_PNET_LOOP
/** Where the DMA has written up to, as a ring index. */
static uint32_t dma_head(void) {
    uintptr_t w = (uintptr_t)dma_hw->ch[cap_dma].write_addr;
    return (uint32_t)(((w - (uintptr_t)ring) / 4u) & (RING_WORDS - 1u));
}
#endif

/* Words written since power-up, modulo 2^32; word w sits at ring[w % RING_WORDS]. In the ISR or with interrupts off:
 * an arm moves the base and the count together. */
static uint32_t words_now(void) {
    return cap_base + (CAP_COUNT - (dma_hw->ch[cap_dma].transfer_count & CAP_COUNT));
}

/* Pauses the channel and lets a transfer already under way land, so the count and the ring agree. */
static void cap_stop(void) {
    cap_pause();
    busy_wait_at_least_cycles(16);
}

/*
 * Starts flux_in and the channel afresh, the next word landing at count `w`. Everything stale goes first: a FIFO
 * still holding intervals from the last write would put another track's flux at the head of this one. flux_in is
 * never disabled (flux_capture_init): the channel stops, the machine restarts at its first instruction
 * (`start: set x, 0`, so word 0 is arm -> first edge), and only THEN is the FIFO emptied -- a word pushed from a
 * stale count before the jump is cleared with the rest. pio_sm_restart writes CTRL's self-clearing SM_RESTART bit
 * through the atomic SET alias. What the ring already holds is not touched: an earlier write may be waiting in it.
 */
static void cap_start(uint32_t w) {
    cap_pause();
    dma_channel_abort(cap_dma);
    pio_sm_restart(cap_pio, cap_sm);
    pio_sm_exec(cap_pio, cap_sm, pio_encode_jmp(cap_pc0));
    pio_sm_clear_fifos(cap_pio, cap_sm);
    cap_base = w;
    // cap_cfg has EN set, and this triggers it.
    dma_channel_configure(cap_dma, &cap_cfg, &ring[w % RING_WORDS], &cap_pio->rxf[cap_sm], CAP_COUNT, true);
}

static void stats_reset(void) {
    d_max_backlog = d_max_gap_ms = 0;
    d_cells[0] = d_cells[1] = d_cells[2] = 0;
    d_ns_min = 0xffffffffu; d_ns_max = 0;
    d_glitches = 0;
#if WF_WRITE_DIAG
    d_odd_n = 0; d_odd_more = 0;
    d_hist[0] = d_hist[1] = d_hist[2] = d_hist[3] = 0;
#endif
    d_count = d_lead_ns = d_min_at = 0;
    d_last_poll_ms = to_ms_since_boot(get_absolute_time());
}

void flux_capture_arm(int track, int32_t token) {
    if (cap_dma < 0) return;
#if WF_PNET_LOOP
    // A raw capture -- a standing pre-arm, a batch under way or one not yet taken -- gives way to a disk write.
    // The Amiga resends a batch; it never resends a track.
    flux_capture_prearm_cancel();
    armed = false;
    ended = false;
#endif
    if (cq_is_open(&queue)) return;          // a glitch inside a write: it goes on as it began
    cap_stop();
    const uint32_t w = words_now();
    if (cq_begin(&queue, w, track, token, to_ms_since_boot(get_absolute_time()), held)) cap_start(w);
}

void flux_capture_disarm(void) {
    // NOT decoded here: this runs in the WGATE ISR. The service loop drains
    // what is left and decides what to do with it.
    if (cq_is_open(&queue)) {
        cap_stop();
        cq_end(&queue, words_now());
        return;
    }
#if WF_PNET_LOOP
    if (!armed) return;
    cap_stop();
    raw_end = dma_head();
    armed = false;
    raw_ended_us = time_us_64();
    ended = true;
#endif
}

#if WF_PNET_LOOP
// Only while flux_capture_idle(): nothing in the ring is anyone's, so it starts again at its first word.
void flux_capture_arm_raw(void) {
    if (cap_dma < 0 || !flux_capture_idle()) return;
    cap_stop();
    // O(1): pnet_rx clears the buffer lazily, from the loop, as its bits land (pnet_rx.h). A 32 KB
    // memset here cost ~55-95 us in this ISR -- against a first sync pulse ~32 us after Paula starts
    // the write (final review, Important 2).
    pnet_rx_init(&raw_rx, mfm_buf, sizeof mfm_buf);
    // The sentinel the pre-arm's edge test reads (flux_capture_prearm_edges): the channel is
    // stopped and not yet re-triggered, so nothing lands before this store.
    ring[0] = 0u;
    raw_read = 0;
    stats_reset();
    armed = true;
    armed_at_ms = to_ms_since_boot(get_absolute_time());
    cap_start(0);
}

static uint32_t raw_poll(void) {
    const uint32_t irq = save_and_disable_interrupts();
    const bool live = armed || ended;
    const uint32_t head = ended ? raw_end : dma_head();
    restore_interrupts(irq);
    if (!live) return 0;
    const uint32_t backlog = (head - raw_read) & (RING_WORDS - 1u);
    if (backlog > d_max_backlog) d_max_backlog = backlog;
    uint32_t n = 0;
    while (raw_read != head && n < 512u) {
        pnet_rx_feed(&raw_rx, flux_counter_to_ns(ring[raw_read], pio_hz));
        raw_read = (raw_read + 1u) & (RING_WORDS - 1u);
        n++;
    }
    return n;
}
#endif

/* Turns up to 512 words of the oldest write into bits. 512 intervals is ~2 ms of flux and a few tens of
 * microseconds of work, so a capture is consumed faster than it arrives without ever owning the loop. */
static uint32_t drain_step(void) {
    uint32_t first = 0;
    bool fresh;
    uint32_t irq = save_and_disable_interrupts();
    const uint32_t w = words_now();
    const uint32_t n = cq_ready(&queue, w, RING_WORDS, 512u, &first, &fresh);
    const bool open = !cq_empty(&queue) && !cq_front_ended(&queue);
    restore_interrupts(irq);
    if (fresh) {
        // Here and not in the ISR: the buffer is one, and an earlier write was in it until it was popped.
        flux_bits_init(&bits, mfm_buf, sizeof mfm_buf);
        stats_reset();
    }
    if (open) {
        const uint32_t now = to_ms_since_boot(get_absolute_time());
        if (now - d_last_poll_ms > d_max_gap_ms) d_max_gap_ms = now - d_last_poll_ms;
        d_last_poll_ms = now;
    }
    if (!n) return 0;
    if (w - first > d_max_backlog) d_max_backlog = w - first;
    for (uint32_t i = 0; i < n; i++) consume(ring[(first + i) % RING_WORDS]);
    irq = save_and_disable_interrupts();
    cq_consumed(&queue, words_now(), RING_WORDS, first, n);
    restore_interrupts(irq);
    return n;
}

uint32_t flux_capture_poll(void) {
    if (cap_dma < 0) return 0;
#if WF_PNET_LOOP
    // A standing pre-arm: whatever is in the ring is no write's (WGATE has not claimed it). Left
    // where it is, for flux_capture_prearm_edges to see, and never fed to the decoder.
    if (prearmed) return 0;
    if (armed || ended) return raw_poll();
#endif
    if (held) return 0;                      // mfm_buf is still the taken write's
    return drain_step();
}

bool flux_capture_timeout(uint32_t now_ms) {
    // The safety clear for `held`: a decode is milliseconds, never FLUX_CAPTURE_MAX_MS.
    if (held && (uint32_t)(now_ms - held_at_ms) > FLUX_CAPTURE_MAX_MS) held = false;
    // Abandoned, NOT completed: no take ever offers it to the decoder. A capture that ran for seconds
    // holds whatever a floating line produced, and handing that to mfm_decode_track would at best
    // waste the work and at worst report sectors that were never written.
    const uint32_t irq = save_and_disable_interrupts();
    bool gone = cq_timeout(&queue, now_ms, FLUX_CAPTURE_MAX_MS);
#if WF_PNET_LOOP
    // A pre-arm is not a write, however long it stands: its timeout starts at the claim.
    if (!gone && armed && !prearmed && (uint32_t)(now_ms - armed_at_ms) > FLUX_CAPTURE_MAX_MS) {
        armed = false;
        gone = true;
    }
#endif
    if (gone) cap_pause();
    restore_interrupts(irq);
    return gone;
}

bool flux_capture_take(flux_capture_result_t *out) {
    if (held) return false;
    uint32_t irq = save_and_disable_interrupts();
    const bool ready = cq_front_ended(&queue);
    restore_interrupts(irq);
    if (!ready) return false;
    // Drain whatever the DMA landed between the last poll and WGATE going
    // away -- the tail of the track, which is where the last sector lives.
    cq_span_t s;
    for (;;) {
        irq = save_and_disable_interrupts();
        const bool done = cq_pop(&queue, &s);
        if (done) {
            // With the pop, so flux_capture_idle() never sees a gap between the two.
            held_at_ms = to_ms_since_boot(get_absolute_time());
            held = true;
        }
        restore_interrupts(irq);
        if (done) break;
        drain_step();
    }

    out->complete     = true;
    out->track        = s.track;
    out->token        = s.token;
    out->intervals    = bits.intervals;
    out->out_of_range = bits.out_of_range;
    out->overflowed   = bits.overflowed || s.overrun;
    out->mfm          = mfm_buf;
    out->mfm_bytes    = (uint32_t)flux_bits_bytes(&bits);
    out->max_backlog  = d_max_backlog;
    out->max_poll_gap_ms = d_max_gap_ms;
    out->cells[0] = d_cells[0]; out->cells[1] = d_cells[1]; out->cells[2] = d_cells[2];
    out->ns_min = d_ns_min; out->ns_max = d_ns_max;
    out->lead_ns = d_lead_ns; out->min_at = d_min_at;
    out->glitches = d_glitches;
    out->overrun = s.overrun;
    return true;
}

void flux_capture_done(void) { held = false; }

flux_capture_counts_t flux_capture_counts(void) {
    const uint32_t irq = save_and_disable_interrupts();
    const flux_capture_counts_t c = { queue.waited, queue.refused, queue.refused_track };
    restore_interrupts(irq);
    return c;
}

#if WF_PNET_LOOP
bool flux_capture_idle(void) { return !armed && !ended && !held && cq_empty(&queue); }

bool flux_capture_prearm_raw(void) {
    if (!flux_capture_idle()) return false;
    flux_capture_arm_raw();
    if (!armed) return false;
    raw_rx.prearmed = true;          // every edge is seen: the measured sync, never implied
    prearmed = true;
    return true;
}

bool flux_capture_prearmed(void) { return prearmed; }

bool flux_capture_prearm_edges(void) {
    if (!prearmed) return false;
    // Anything the DMA has written (ring[0] is the sentinel flux_capture_arm_raw() zeroed; a pushed word is never 0
    // short of a 2^32-iteration count), or still in the FIFO for it.
    const volatile uint32_t *r0 = &ring[0];
    return (uintptr_t)dma_hw->ch[cap_dma].write_addr != (uintptr_t)ring || *r0 != 0u ||
           !pio_sm_is_rx_fifo_empty(cap_pio, cap_sm);
}

bool flux_capture_prearm_claim(void) {
    if (!prearmed) return false;
    prearmed = false;
    // The write starts now: the timeout and the poll-gap statistic count from here.
    const uint32_t now = to_ms_since_boot(get_absolute_time());
    armed_at_ms = now;
    d_last_poll_ms = now;
    return true;
}

bool flux_capture_prearm_cancel(void) {
    if (!prearmed) return false;
    // As the timeout abandons a capture: stopped, and `ended` stays clear, so no take ever sees
    // it; the next arm resets all.
    cap_pause();
    prearmed = false;
    armed = false;
    ended = false;
    return true;
}

bool flux_capture_take_raw(flux_capture_raw_t *out) {
    if (!ended) return false;
    while (raw_poll()) {}                     // the tail, as flux_capture_take does
    ended = false;
    out->bytes        = mfm_buf;
    out->nbytes       = (uint32_t)pnet_rx_bytes(&raw_rx);
    out->words        = raw_rx.words;
    out->lead_ns      = raw_rx.lead_ns;
    out->sync_ns      = raw_rx.sync_ns;
    out->pw_ns        = raw_rx.pw_ns;
    out->hunt_n       = raw_rx.hunt_n;
    out->implied      = raw_rx.implied;
    out->sync_ok      = raw_rx.sync_ok;
    out->overflowed   = raw_rx.overflowed;
    out->out_of_range = raw_rx.out_of_range;
    out->max_backlog  = d_max_backlog;
    out->ended_us     = raw_ended_us;
    out->prearmed     = raw_rx.prearmed;
    return true;
}
#endif
