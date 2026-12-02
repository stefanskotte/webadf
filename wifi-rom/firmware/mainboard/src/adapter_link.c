// The main board's end of the adapter link: see adapter_link.h, and firmware/adapter/src/link.c for the frames.
#include "adapter_link.h"
#include "rom_psram.h"

#include <stdio.h>
#include <string.h>
#include "link_clock.h"
#include "link_frames.h"
#include "link_retry.h"
#include "hardware/adc.h"
#include "hardware/gpio.h"
#include "hardware/sync.h"
#include "hardware/spi.h"
#include "pico/sync.h"
#include "pico/time.h"
#include "pico/platform.h"
#include "romnet_proto.h"

#define FRAME_MAX   1100          // the largest request: WRITE_DATA, 6 + 1024 bytes
_Static_assert(LINK_LIB_PAGE_FRAME <= FRAME_MAX && LINK_LIB_PAGE_FRAME <= LINK_ADAPTER_RX_MAX, "a full LIB_PAGE must fit");
#define RESP_MAX    1100

// The main board: port A on SPI0 on GP4/6/7, nCS GP5, READY GP3; port B on SPI1 on GP12/14/15, nCS GP13, READY GP11;
// RUN/SWDIO/SWCLK on GP0/1/2 and GP8/9/10 (main-board schematic, hardware/README.md).
//
// VSENSE_A/B are on the module's header pins 31 and 32 (main-board parts.json, A1), the Pico's GP26/ADC0 and
// GP27/ADC1. The PIM726 is an RP2350B, whose ADC is on GP40-47 (ADC_BASE_PIN 40), not GP26-29: Pimoroni wires
// GP26 and GP40 to header pin 31, GP27 and GP41 to pin 32 (and GP28/GP42 to pin 34), with 1k between each pair. So
// the ADC reads VSENSE on GP40/GP41 (channels 0 and 1), and GP26/GP27 are kept Hi-Z with no pulls (hiz): an RP2350
// GPIO resets with its pull-down on, which would load the 10k/10k divider through the 1k.
#define VSENSE_A_GPIO 40
#define VSENSE_B_GPIO 41
_Static_assert(ADC_BASE_PIN == 40, "the PIM726 is an RP2350B: its ADC starts at GP40");
_Static_assert(VSENSE_A_GPIO >= ADC_BASE_PIN && VSENSE_B_GPIO < ADC_BASE_PIN + NUM_ADC_CHANNELS,
               "VSENSE must be on ADC pins");
const link_board_t LINK_BOARD_MAINBOARD = {
    .ports = 2,
    .port = {
        {.spi = 0, .run = 0, .swdio = 1, .swclk = 2, .ready = 3, .miso = 4, .ncs = 5, .sck = 6, .mosi = 7,
         .vsense = VSENSE_A_GPIO},
        {.spi = 1, .run = 8, .swdio = 9, .swclk = 10, .ready = 11, .miso = 12, .ncs = 13, .sck = 14, .mosi = 15,
         .vsense = VSENSE_B_GPIO},
    },
    .reset_out = 20,   // high = Q1 pulls the Amiga's /RST low
    .reset_in = 21,    // the Amiga's /RST, through 10k
    .hiz = {26, 27, -1, -1, -1, -1},
};

// Until link_set_board: no ports, no reset line (never the main board's pins on another board by default).
static const link_board_t NO_BOARD = {.ports = 0, .reset_out = -1, .reset_in = -1, .hiz = {-1, -1, -1, -1, -1, -1}};
static const link_board_t *s_b = &NO_BOARD;
void link_set_board(const link_board_t *b) { s_b = b; }
const link_board_t *link_get_board(void) { return s_b; }

static inline const link_port_pins_t *pins(int port) { return &s_b->port[port]; }
static inline spi_inst_t *port_spi(int port) { return spi_get_instance(pins(port)->spi); }

static bool pins_on[LINK_PORTS];
static link_clock_t s_clock[LINK_PORTS];
static uint32_t s_sck_now[LINK_PORTS];   // what the port's SPI was set to
// A port without a 5 V sense: timeouts in a row (LINK_QUIET_MAX or more: quiet, asked HELLO by link_powered). Starts
// quiet: nothing has answered yet.
static uint8_t s_quiet[LINK_PORTS];
// Both cores use the link (core1's console, core0's adapter watch): one exchange, or one whole upload, at a time.
// Recursive, so a sequence (link_upload, or a caller's link_lock) can hold it across its exchanges.
static recursive_mutex_t s_lock;
static ROM_PSRAM_COMBO("lkresp") uint8_t resp[RESP_MAX + 2];   // (read into before each use)

const char *link_status_str(link_status_t s) {
    switch (s) {
    case LINK_OK: return "ok";
    case LINK_E_UNKNOWN: return "unknown command";
    case LINK_E_ARGS: return "bad arguments";
    case LINK_E_SPACE: return "no space";
    case LINK_E_CRC: return "CRC mismatch";
    case LINK_E_ORDER: return "out of order";
    case LINK_E_FLASH: return "flash write failed";
    case LINK_E_BUSY: return "busy compacting";
    case LINK_E_BUSY_LOCAL: return "link in use";
    case LINK_E_BUSY_MENU: return "the banner, start-up check or boot menu is up";
    case LINK_E_UNPOWERED: return "adapter not powered";
    case LINK_E_TIMEOUT: return "no answer from the adapter";
    case LINK_E_PROTOCOL: return "garbled answer";
    case LINK_E_PENDING: return "under way";
    }
    return "?";
}

void link_init(void) {
    recursive_mutex_init(&s_lock);
    if (s_b->reset_out >= 0) {
        gpio_init(s_b->reset_out);
        gpio_put(s_b->reset_out, 0);
        gpio_set_dir(s_b->reset_out, GPIO_OUT);
    }
    if (s_b->reset_in >= 0) {
        gpio_init(s_b->reset_in);
        gpio_set_dir(s_b->reset_in, GPIO_IN);
    }
    bool adc = false;
    for (int p = 0; p < s_b->ports; p++) adc |= pins(p)->vsense >= 0;
    if (adc) adc_init();
    for (int i = 0; i < LINK_HIZ_MAX && s_b->hiz[i] >= 0; i++) {
        gpio_set_function(s_b->hiz[i], GPIO_FUNC_NULL);
        gpio_disable_pulls(s_b->hiz[i]);
        gpio_set_input_enabled(s_b->hiz[i], false);
    }
    for (int p = 0; p < LINK_PORTS; p++) {
        pins_on[p] = false;
        s_quiet[p] = LINK_QUIET_MAX;
        if (p >= s_b->ports) continue;
        const link_port_pins_t *q = pins(p);
        if (q->vsense >= 0) {
            if (q->vsense < ADC_BASE_PIN || q->vsense >= ADC_BASE_PIN + NUM_ADC_CHANNELS)
                panic("link: port %c's VSENSE GPIO %d is not an ADC pin", 'A' + p, q->vsense);
            adc_gpio_init(q->vsense);   // ADC function, digital input off, no pulls
        }
        gpio_init(q->ready);
        gpio_set_dir(q->ready, GPIO_IN);
        gpio_pull_down(q->ready);   // no adapter: not ready
        const uint pp[] = {q->miso, q->sck, q->mosi, q->ncs};
        for (int i = 0; i < 4; i++) { gpio_init(pp[i]); gpio_disable_pulls(pp[i]); }
        // Slow edges on the lines this end drives over the FFC (SCK, MOSI, nCS): the link runs at 4 MHz at most, so
        // nanosecond edges buy nothing and only add crosstalk between the cable's neighbouring wires and ringing on a
        // long cable (operator 2026-12-02: longer FFCs). The adapter does the same for MISO and READY (link.c). The
        // slow slew gives most of that; the drive stays at the default 4 mA, which keeps margin for a 4 MHz edge into a
        // long cable's capacitance (2 mA would not; review 2026-12-02 item 16).
        const uint out[] = {q->sck, q->mosi, q->ncs};
        for (int i = 0; i < 3; i++) {
            gpio_set_slew_rate(out[i], GPIO_SLEW_RATE_SLOW);
            gpio_set_drive_strength(out[i], GPIO_DRIVE_STRENGTH_4MA);
        }
    }
}

// A sequence held across calls (link_seq_begin): its core (-1 none) and depth. Read and written under s_lock.
static int8_t s_seq_core = -1;
static uint32_t s_seq_depth;

// The lock; with seq_too, also no other core's sequence in force (else let go and wait for its end, up to ms).
static bool lock_ms(uint32_t ms, bool seq_too) {
    absolute_time_t end = ms == UINT32_MAX ? at_the_end_of_time : make_timeout_time_ms(ms);
    for (;;) {
        if (ms == UINT32_MAX) recursive_mutex_enter_blocking(&s_lock);
        else if (!recursive_mutex_enter_block_until(&s_lock, end)) return false;
        if (!seq_too || s_seq_core < 0 || s_seq_core == (int8_t)get_core_num()) return true;
        recursive_mutex_exit(&s_lock);
        if (time_reached(end)) return false;
        sleep_ms(1);
    }
}

bool link_lock(uint32_t ms) { return lock_ms(ms, true); }

void link_unlock(void) { recursive_mutex_exit(&s_lock); }

bool link_seq_begin(uint32_t ms) {
    if (!lock_ms(ms, true)) return false;
    s_seq_core = (int8_t)get_core_num();
    s_seq_depth++;
    recursive_mutex_exit(&s_lock);
    return true;
}

void link_seq_end(void) {
    recursive_mutex_enter_blocking(&s_lock);
    if (s_seq_depth && --s_seq_depth == 0) s_seq_core = -1;
    recursive_mutex_exit(&s_lock);
}

// The console's core waits for the link at most this long (the other core may hold it for a whole upload): it answers
// "link in use" rather than going silent (bench 6af5bcd8). A NET frame (romnet's pump) goes between a sequence's
// exchanges (link_seq_begin); anything else waits for its end.
#define CONSOLE_LOCK_MS 1000u
static bool lock_call_for(bool net) { return lock_ms(get_core_num() == 1 ? CONSOLE_LOCK_MS : UINT32_MAX, !net); }

// The port's 5 V, from its sense (vsense >= 0 only). The ADC is the lock's; never waited for: while the other core
// holds the lock, the last reading (at first: powered, so the call itself then reads it under the lock, or waits).
static bool s_vs_last[LINK_PORTS] = {true, true};
static bool vsense_on(int port) {
    if (!lock_ms(0, false)) return s_vs_last[port];
    adc_select_input(pins(port)->vsense - ADC_BASE_PIN);
    bool on = adc_read() > 2482;   // 12 bit, 3.3 V full scale, the port's 5 V halved: above 4.0 V
    s_vs_last[port] = on;
    link_unlock();
    return on;
}

// May the port's pins be driven now: a fitted port whose 5 V is seen, or that has no sense to see it by.
static bool port_live(int port) {
    if (port < 0 || port >= s_b->ports) return false;
    return pins(port)->vsense < 0 || vsense_on(port);
}

bool link_powered(int port) {
    if (port < 0 || port >= s_b->ports) return false;
    if (pins(port)->vsense >= 0) return vsense_on(port);
    if (s_quiet[port] < LINK_QUIET_MAX) return true;
    link_hello_t h;
    return link_hello_ms(port, &h, LINK_PROBE_MS) == LINK_OK;   // (an answer clears s_quiet: call_locked)
}

bool link_power_unsensed(int port) { return port >= 0 && port < s_b->ports && pins(port)->vsense < 0; }

int link_power_state(int port) {
    if (port < 0 || port >= s_b->ports) return 0;
    if (pins(port)->vsense >= 0) return vsense_on(port) ? 1 : 0;
    return s_quiet[port] < LINK_QUIET_MAX ? 1 : -1;
}

static void port_pins(int port, bool on) {
    if (on == pins_on[port]) return;
    const link_port_pins_t *q = pins(port);
    pins_on[port] = on;
    if (on) {
        s_sck_now[port] = lc_sck(&s_clock[port]);
        spi_init(port_spi(port), s_sck_now[port]);
        spi_set_format(port_spi(port), 8, SPI_CPOL_1, SPI_CPHA_1, SPI_MSB_FIRST);
        gpio_set_function(q->miso, GPIO_FUNC_SPI);
        gpio_set_function(q->sck, GPIO_FUNC_SPI);
        gpio_set_function(q->mosi, GPIO_FUNC_SPI);
        gpio_init(q->ncs);
        gpio_put(q->ncs, 1);
        gpio_set_dir(q->ncs, GPIO_OUT);
    } else {
        spi_deinit(port_spi(port));
        const uint pins[] = {q->miso, q->sck, q->mosi, q->ncs};
        for (int i = 0; i < 4; i++) { gpio_init(pins[i]); gpio_disable_pulls(pins[i]); }
    }
}

static bool wait_ready(const link_port_pins_t *q, bool level, uint32_t ms) {
    absolute_time_t end = make_timeout_time_ms(ms);
    while (gpio_get(q->ready) != level)
        if (time_reached(end)) return false;
    return true;
}

// A response the adapter raised READY for that nobody read (an exchange given up on after its timeout, the adapter
// answering late) holds READY high until it is read: read it now, so the adapter starts over (link.c idle()).
// The blocking calls wait here for READY to drop (200 ms at most); the non-blocking ones note it (s_drop) and look at the
// port's next request.
// The command byte of a request given up on per port (0: none; no command is 0x00): an exchange that timed out or was
// cancelled after its request went out. The adapter may still answer it (late); any answer read on the port clears it
// (the adapter holds at most one request: once an answer is read it owes none). Only the first is kept until then: a
// request sent while the adapter still holds one is dropped by it, so the one it may still answer is the first.
// While it is set the port is unsure: before any request but a HELLO, a HELLO resync (resync_locked, x_send) whose
// answer, whichever request it belongs to, proves the adapter owes nothing more, so a late answer to the abandoned
// request is never taken as the next request's own, even under the same command byte (review 2026-12-02 round 2 item 2).
static volatile uint8_t s_abandoned[LINK_PORTS];
static void abandon(int port, uint8_t cmd) { if (!s_abandoned[port]) s_abandoned[port] = cmd; }
#define HELLO_CMD 0x01
static bool s_drop[LINK_PORTS];         // an answer was read, READY not yet seen low: no request until it is ...
static uint32_t s_drop_due[LINK_PORTS]; // ... or until this time (time_us_32), when a READY still high is a stale answer
#define DROP_US 200000u
static void read_dropped(int port, const link_port_pins_t *q) {
    uint32_t t = time_us_32();
    while (gpio_get(q->ready))   // (the adapter drops it within tens of us of the read: link.c idle())
        if (time_us_32() - t >= 100u) { s_drop[port] = true; s_drop_due[port] = time_us_32() + DROP_US; return; }
    s_drop[port] = false;
}
static void drain_stale_port(int port, const link_port_pins_t *q, spi_inst_t *spi, bool wait) {
    gpio_put(q->ncs, 0);
    spi_read_blocking(spi, 0, resp, 2);
    uint32_t len = resp[0] | resp[1] << 8;
    spi_read_blocking(spi, 0, resp + 2, len > RESP_MAX ? RESP_MAX : len);
    gpio_put(q->ncs, 1);
    s_abandoned[port] = 0;
    if (wait) { wait_ready(q, false, 200); s_drop[port] = false; }
    else read_dropped(port, q);
}

// The blocking calls' resync (s_abandoned): a HELLO, again every LINK_X_RESYNC_MS (one lost to the adapter, which
// drops a request while it holds the abandoned one, or takes it as the read of an answer it raised that instant), until
// an answer comes, whichever request's: then the adapter owes nothing. LINK_E_TIMEOUT after ready_ms: each HELLO's wait
// bounded by the time left of it, so the call never overshoots its own ready_ms (romnet's pump POLL at 200 ms; review
// 2026-12-02 round 3 item 3).
static link_status_t resync_locked(int port, const link_port_pins_t *q, spi_inst_t *spi, uint32_t ready_ms) {
    const uint8_t hello = HELLO_CMD;
    const uint32_t t0 = time_us_32();
    for (;;) {
        uint32_t used_ms = (time_us_32() - t0) / 1000u;
        if (used_ms >= ready_ms) return LINK_E_TIMEOUT;
        uint32_t wait = ready_ms - used_ms;
        if (wait > LINK_X_RESYNC_MS) wait = LINK_X_RESYNC_MS;
        gpio_put(q->ncs, 0);
        spi_write_blocking(spi, &hello, 1);
        gpio_put(q->ncs, 1);
        if (wait_ready(q, true, wait)) break;
    }
    drain_stale_port(port, q, spi, true);   // (clears s_abandoned)
    return LINK_OK;
}

// ready_ms bounds each wait for READY: LINK_WAIT_LONG for a command that may erase or CRC flash, less for a quick
// question (the watch's HELLO and LIST) so a dead adapter can't hold the caller long.
static link_status_t exchange_locked(int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got,
                                     uint32_t ready_ms) {
    const link_port_pins_t *q = pins(port);
    spi_inst_t *spi = port_spi(port);
    if (!port_live(port)) { port_pins(port, false); lc_unpowered(&s_clock[port]); return LINK_E_UNPOWERED; }
    port_pins(port, true);
    uint32_t want = lc_sck(&s_clock[port]);
    if (want != s_sck_now[port]) { spi_set_baudrate(spi, want); s_sck_now[port] = want; }
    // The last answer's READY still dropping (a non-blocking exchange read it): wait for it, as after our own reads.
    if (s_drop[port]) {
        int32_t left = (int32_t)(s_drop_due[port] - time_us_32());
        if (left > 0) wait_ready(q, false, (uint32_t)left / 1000u + 1);
        s_drop[port] = false;
    }
    if (gpio_get(q->ready)) drain_stale_port(port, q, spi, true);
    // Still busy with the last one (a restart).
    if (!wait_ready(q, false, ready_ms < 3000 ? ready_ms : 3000)) return LINK_E_TIMEOUT;
    if (s_abandoned[port] && req[0] != HELLO_CMD) {
        link_status_t r = resync_locked(port, q, spi, ready_ms);
        if (r != LINK_OK) return r;
    }
    gpio_put(q->ncs, 0);
    spi_write_blocking(spi, req, n);
    gpio_put(q->ncs, 1);
    if (!wait_ready(q, true, ready_ms)) {   // erases and CRCs over flash take a while
        abandon(port, req[0]);
        return LINK_E_TIMEOUT;
    }
    gpio_put(q->ncs, 0);
    spi_read_blocking(spi, 0, resp, 2);
    uint32_t len = resp[0] | resp[1] << 8;
    bool fits = len >= 2 && len <= RESP_MAX;
    if (!fits) len = len > RESP_MAX ? RESP_MAX : len;
    spi_read_blocking(spi, 0, resp + 2, len);
    gpio_put(q->ncs, 1);
    s_abandoned[port] = 0;
    wait_ready(q, false, 200);
    if (!fits || resp[2] != req[0]) return LINK_E_PROTOCOL;
    if (resp[3]) return (link_status_t)resp[3];
    size_t pl = len - 2;
    if (pl > max) pl = max;
    if (out) memcpy(out, resp + 4, pl);
    if (got) *got = pl;
    return LINK_OK;
}

// ready_ms bounds each wait for READY: LINK_WAIT_LONG for a command that may erase or CRC flash, less for a quick
// question (the watch's HELLO and LIST) so a dead adapter can't hold the caller long. A port without a 5 V sense counts
// its timeouts in a row (s_quiet: link_powered); any answer at all (READY came) clears them.
static void count_quiet(int port, link_status_t s) {
    if (port >= 0 && port < s_b->ports && pins(port)->vsense < 0) {
        if (s == LINK_E_TIMEOUT) { if (s_quiet[port] < 255) s_quiet[port]++; }
        else if (s != LINK_E_UNPOWERED) s_quiet[port] = 0;
    }
}
static link_status_t call_locked(int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got,
                                 uint32_t ready_ms) {
    link_status_t s = exchange_locked(port, req, n, out, max, got, ready_ms);
    count_quiet(port, s);
    return s;
}

// --- the exchange in flight per port (link_x_*) ---
// Its owner (ORPHAN: given up, the adapter may still answer: read and dropped before the next request), its core, its
// command byte, and when its answer is due. An owner that never comes back for its answer frees the port STALE_GRACE_US
// after that, its command given up on (port_free).
#define ORPHAN ((link_x_t *)1)
#define STALE_GRACE_US 1000000u
static link_x_t *volatile s_fly[LINK_PORTS];
static int8_t s_fly_core[LINK_PORTS];
static uint8_t s_fly_cmd[LINK_PORTS];
static uint32_t s_fly_due[LINK_PORTS];
static bool us_passed(uint32_t t) { return (int32_t)(time_us_32() - t) >= 0; }
// The moments the other core may act between (host tests only: test_link_x runs the other core's call there).
#ifndef LINK_X_TEST_HOOK
#define LINK_X_TEST_HOOK(port) ((void)0)
#endif

// The port's exchange `from` let go (to NULL, or ORPHAN), its command given up on FIRST, a barrier between: the other
// core, once it sees the port let go (port_free, its own barrier after the look), sees it unsure too (s_abandoned), so
// its next request goes after a HELLO resync and a late answer under the same command byte is never taken as its own
// (review 2026-12-02 round 3 item 1). Without the lock (x_await, link_x_cancel): a compare-and-swap, never over another
// owner the port went to meanwhile (port_free's stale release, then x_send). False: `from` no longer held it.
static bool fly_release(int port, link_x_t *from, link_x_t *to, uint8_t cmd) {
    abandon(port, cmd);
    __dmb();
    link_x_t *o = from;
    return __atomic_compare_exchange_n(&s_fly[port], &o, to, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}

// Under s_lock: the port free for a new request (me: the asker's own exchange, NULL for a blocking call): no other
// exchange in flight (an orphan's answer, come, read and dropped; past its due, let go), and READY dropped after the
// last answer (or its wait over). False: not yet.
static bool port_free(int port, const link_x_t *me) {
    link_x_t *o = s_fly[port];
    __dmb();   // (what was given up on before the port was let go, seen with it: fly_release)
    if (o == ORPHAN) {
        const link_port_pins_t *q = pins(port);
        if (pins_on[port] && gpio_get(q->ready)) { drain_stale_port(port, q, port_spi(port), false); s_fly[port] = NULL; }
        else if (us_passed(s_fly_due[port])) s_fly[port] = NULL;
        else return false;
    } else if (o && o != me) {
        // An owner that never came back: let go, its command given up on (the adapter may still answer it late).
        if (!us_passed(s_fly_due[port] + STALE_GRACE_US)) return false;
        if (!fly_release(port, o, NULL, s_fly_cmd[port])) return false;   // (it came back meanwhile: look again)
    }
    if (s_drop[port]) {
        if (pins_on[port] && gpio_get(pins(port)->ready) && !us_passed(s_drop_due[port])) return false;
        s_drop[port] = false;
    }
    return true;
}

// A blocking call's wait for its port (lock held on entry and on a true return): an exchange in flight there on the
// other core is waited for, up to ms; one on this core can't end meanwhile: false at once.
static bool wait_port_blocking(int port, bool net, uint32_t ms) {
    absolute_time_t end = ms == UINT32_MAX ? at_the_end_of_time : make_timeout_time_ms(ms);
    for (;;) {
        if (port_free(port, NULL)) return true;
        link_x_t *o = s_fly[port];
        bool mine = o && o != ORPHAN && s_fly_core[port] == (int8_t)get_core_num();
        recursive_mutex_exit(&s_lock);
        if (mine || time_reached(end)) return false;
        sleep_us(500);
        if (!lock_ms(ms == UINT32_MAX ? UINT32_MAX : 1000u, !net)) return false;
    }
}

// An UP the adapter holds for a NET POLL, taken by one and let go (link_call_drained, link_retry.h): the first POLL's
// answer carries it, the second acknowledges it (its sequence + 1). No DOWN in either; the data dropped.
typedef struct { int port; const uint8_t *req; size_t n; uint8_t *out; size_t max, *got; uint32_t ready_ms; } one_call_t;
static link_status_t one_attempt(void *ctx) {
    one_call_t *c = ctx;
    return call_locked(c->port, c->req, c->n, c->out, c->max, c->got, c->ready_ms);
}
static void one_drain(void *ctx) {
    one_call_t *c = ctx;
    uint8_t q[6] = {RN_LINK_CMD, RN_LINK_POLL, 0, 0, 0, 0};
    static ROM_PSRAM_COMBO("lka") uint8_t a[8 + RN_MTU];
    size_t got = 0;
    if (call_locked(c->port, q, sizeof q, a, sizeof a, &got, 200) != LINK_OK || got < 4 || !(a[0] & RN_NF_UP)) return;
    q[2] = (uint8_t)(a[1] + 1);
    (void)call_locked(c->port, q, sizeof q, a, sizeof a, &got, 200);
}

static link_status_t call_ms(int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got,
                             uint32_t ready_ms) {
    if (got) *got = 0;
    if (port < 0 || port >= LINK_PORTS || n == 0 || n > FRAME_MAX) return LINK_E_ARGS;
    if (!lock_call_for(req[0] == RN_LINK_CMD)) return LINK_E_BUSY_LOCAL;
    if (!wait_port_blocking(port, req[0] == RN_LINK_CMD, get_core_num() == 1 ? CONSOLE_LOCK_MS : UINT32_MAX))
        return LINK_E_BUSY_LOCAL;   // (the lock let go there)
    one_call_t c = {port, req, n, out, max, got, ready_ms};
    link_status_t s = link_call_drained(one_attempt, one_drain, &c, req[0] == RN_LINK_CMD);
    if (lc_result(&s_clock[port], s))
        printf("link %c: %u failures in a row at SCK %u kHz (last: %s): back to %u kHz for this adapter\n", 'A' + port,
               LC_FALLBACK_AFTER, LINK_SCK_FAST / 1000u, link_status_str(s), LINK_SCK_SLOW / 1000u);
    link_unlock();
    return s;
}

link_status_t link_call(int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got) {
    return call_ms(port, req, n, out, max, got, LINK_WAIT_LONG);
}

link_status_t link_call_ms(int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got, uint32_t ready_ms) {
    return call_ms(port, req, n, out, max, got, ready_ms);
}

// --- the non-blocking exchange (adapter_link.h link_x_*) ---

// The request out, if the port can take it now. LINK_OK sent (x in flight), LINK_E_PENDING not yet, else final.
static link_status_t x_send(link_x_t *x, int port, const uint8_t *req, size_t n, uint32_t ready_ms) {
    if (!lock_ms(0, req[0] != RN_LINK_CMD)) return LINK_E_PENDING;   // the other core's exchange or sequence
    link_status_t s = LINK_E_PENDING;
    if (!port_free(port, x)) goto out;
    const link_port_pins_t *q = pins(port);
    spi_inst_t *spi = port_spi(port);
    if (!port_live(port)) { port_pins(port, false); lc_unpowered(&s_clock[port]); s = LINK_E_UNPOWERED; goto out; }
    port_pins(port, true);
    uint32_t want = lc_sck(&s_clock[port]);
    if (want != s_sck_now[port]) { spi_set_baudrate(spi, want); s_sck_now[port] = want; }
    if (gpio_get(q->ready)) { drain_stale_port(port, q, spi, false); goto out; }   // an answer nobody read: dropped first
    // The port unsure (s_abandoned): a HELLO resync goes first, its answer (any) proving the adapter owes nothing; the
    // request itself at the next call after it. Each HELLO waits LINK_X_RESYNC_MS at most, then another (x_await).
    static const uint8_t hello = HELLO_CMD;
    bool resync = s_abandoned[port] && req[0] != HELLO_CMD;
    if (resync) { req = &hello; n = 1; }
    gpio_put(q->ncs, 0);
    spi_write_blocking(spi, req, n);
    gpio_put(q->ncs, 1);
    x->state = 2;
    x->cmd = req[0];
    x->resync = resync;
    uint32_t ms = ready_ms > 4000000u ? 4000000u : ready_ms;
    if (resync && ms > LINK_X_RESYNC_MS) ms = LINK_X_RESYNC_MS;
    x->due = time_us_32() + ms * 1000u;
    s_fly_due[port] = x->due;
    s_fly_core[port] = (int8_t)get_core_num();
    s_fly_cmd[port] = x->cmd;
    s_fly[port] = x;
    s = LINK_OK;
out:
    link_unlock();
    return s;
}

// The exchange's end, whichever way: the port's clock and quiet count told, x idle.
static link_status_t x_end(link_x_t *x, link_status_t s) {
    int port = x->port;
    x->state = 0;
    count_quiet(port, s);
    if (lc_result(&s_clock[port], s))
        printf("link %c: %u failures in a row at SCK %u kHz (last: %s): back to %u kHz for this adapter\n", 'A' + port,
               LC_FALLBACK_AFTER, LINK_SCK_FAST / 1000u, link_status_str(s), LINK_SCK_SLOW / 1000u);
    return s;
}

// The answer, if READY is up within spin_us: read (LINK_OK or the adapter's status), else LINK_E_PENDING, or
// LINK_E_TIMEOUT once x->due has passed.
static link_status_t x_await(link_x_t *x, uint8_t *out, size_t max, size_t *got, uint32_t spin_us) {
    const int port = x->port;
    const link_port_pins_t *q = pins(port);
    if (s_fly[port] != x)   // (let go as stale: its owner never came back in time; port_free gave its command up)
        return x_end(x, LINK_E_TIMEOUT);
    uint32_t t0 = time_us_32();
    while (!gpio_get(q->ready)) {
        if (us_passed(x->due)) {
            // (a late answer is a stale one: the next request resyncs first and drops it)
            if (s_fly[port] == x) fly_release(port, x, NULL, x->cmd);
            LINK_X_TEST_HOOK(port);
            // A resync HELLO unanswered (the adapter still busy, or it dropped the HELLO): another, within the request's
            // own time (link_x_call).
            if (x->resync) { x->resync = 0; x->state = 1; return LINK_E_PENDING; }
            return x_end(x, LINK_E_TIMEOUT);
        }
        if (time_us_32() - t0 >= spin_us) return LINK_E_PENDING;
    }
    if (!lock_ms(0, false)) return LINK_E_PENDING;   // (the other core's exchange on the other port: next call)
    spi_inst_t *spi = port_spi(port);
    gpio_put(q->ncs, 0);
    spi_read_blocking(spi, 0, resp, 2);
    uint32_t len = resp[0] | resp[1] << 8;
    bool fits = len >= 2 && len <= RESP_MAX;
    if (!fits) len = len > RESP_MAX ? RESP_MAX : len;
    spi_read_blocking(spi, 0, resp + 2, len);
    gpio_put(q->ncs, 1);
    s_fly[port] = NULL;
    read_dropped(port, q);
    uint8_t abandoned = s_abandoned[port];
    s_abandoned[port] = 0;   // (an answer read: the adapter owes none now)
    if (x->resync) {   // the resync's answer, whichever request's: the port sure again, the request out at the next call
        x->resync = 0;
        x->state = 1;
        link_unlock();
        return LINK_E_PENDING;
    }
    link_status_t s = LINK_OK;
    if (fits && resp[2] != x->cmd) {
        // Another command byte. A stale answer (adapter_link.h LINK_X_RESENDS) only under a command the adapter can
        // still owe: a NET POLL (the one it defers) or the one given up on here; then ours was dropped by the adapter:
        // read and let go (READY's drop is waited for by port_free), the request out again at the next call. Any other
        // byte is a garbled answer to a request that may well have run (frames carry no check): LINK_E_PROTOCOL, never
        // sent again (a DELETE i twice deletes another image, the adapter re-indexes after a delete).
        bool stale = resp[2] == RN_LINK_CMD || (abandoned && resp[2] == abandoned);
        if (stale && x->resends < LINK_X_RESENDS) {
            x->resends++;
            x->state = 1;
            x->t0 = time_us_32();
            link_unlock();
            return LINK_E_PENDING;
        }
        s = LINK_E_PROTOCOL;
    } else if (!fits) s = LINK_E_PROTOCOL;
    else if (resp[3]) s = (link_status_t)resp[3];
    else {
        size_t pl = len - 2;
        if (pl > max) pl = max;
        if (out) memcpy(out, resp + 4, pl);
        if (got) *got = pl;
    }
    link_unlock();
    return x_end(x, s);
}

link_status_t link_x_call(link_x_t *x, int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got,
                          uint32_t ready_ms) {
    if (x->state == 2) return x_await(x, out, max, got, 0);
    if (got) *got = 0;
    if (port < 0 || port >= LINK_PORTS || n == 0 || n > FRAME_MAX) { x->state = 0; return LINK_E_ARGS; }
    if (x->state == 0) { x->state = 1; x->port = (int8_t)port; x->t0 = time_us_32(); x->resends = 0; x->resync = 0; }
    uint32_t wait = ready_ms > LINK_X_SEND_MS ? ready_ms : LINK_X_SEND_MS;
    // (the port never came free, or never came sure: its resync HELLOs unanswered)
    if (time_us_32() - x->t0 >= wait * 1000u) return x_end(x, LINK_E_TIMEOUT);
    link_status_t s = x_send(x, port, req, n, ready_ms);
    if (s == LINK_E_PENDING) return LINK_E_PENDING;
    if (s != LINK_OK) return x_end(x, s);
    return x_await(x, out, max, got, LINK_X_SPIN_US);
}

void link_x_cancel(link_x_t *x) {
    if (x->state == 2) {
        // (given up on before let go, by compare-and-swap: fly_release; the lock if free, not waited for)
        bool locked = lock_ms(0, false);
        if (s_fly[x->port] == x) fly_release(x->port, x, ORPHAN, x->cmd);
        LINK_X_TEST_HOOK(x->port);
        if (locked) link_unlock();
    }
    x->state = 0;
}

link_status_t link_x_hello(link_x_t *x, int port, link_hello_t *h, uint32_t ready_ms) {
    uint8_t c = 0x01, b[LINK_HELLO_MAX + 1];   // one more: an answer clipped to the buffer is refused, not misread
    size_t n = 0;
    link_status_t s = link_x_call(x, port, &c, 1, b, sizeof b, &n, ready_ms);
    if (s) return s;
    if (n > LINK_HELLO_MAX || !link_parse_hello(b, n, h)) return LINK_E_PROTOCOL;
    if (lock_ms(0, false)) {   // proto 8: the fast clock from the next exchange (not now if the other core has the lock)
        lc_hello(&s_clock[port], h->proto);
        link_unlock();
    }
    return LINK_OK;
}

link_status_t link_x_list(link_x_t *x, int port, link_list_t *l, uint32_t ready_ms) {
    static ROM_PSRAM_COMBO("lklist") uint8_t b[LINK_LIST_MAX];   // (one core's: the network core's step machines)
    size_t n = 0;
    link_status_t s = link_x_call(x, port, (const uint8_t[]){0x02}, 1, b, sizeof b, &n, ready_ms);
    if (s) return s;
    return link_parse_list(b, n, l) ? LINK_OK : LINK_E_PROTOCOL;
}

uint32_t link_set_sck(int port, uint32_t hz) {
    if (port < 0 || port >= LINK_PORTS) return 0;
    if (hz > LINK_SCK_FAST_MAX) hz = LINK_SCK_FAST_MAX;
    link_lock(UINT32_MAX);
    lc_override(&s_clock[port], hz);
    uint32_t want = lc_sck(&s_clock[port]), real = want;
    if (pins_on[port]) { real = spi_set_baudrate(port_spi(port), want); s_sck_now[port] = want; }
    link_unlock();
    return real;
}

void link_clock_info(int port, uint32_t *sck_hz, bool *fell_back) {
    *sck_hz = 0;
    *fell_back = false;
    if (port < 0 || port >= s_b->ports) return;
    *sck_hz = lc_sck(&s_clock[port]);   // (the policy's clock: the rate the port runs at from its next exchange)
    *fell_back = s_clock[port].fell_back;
}

// The BUSY retry (link_retry.h) around one exchange: the commands that change the store, the table or the settings
// answer BUSY while the banner, the start-up check or the boot menu is up (adapter link.c), and WRITE_BEGIN while it
// compacts. HELLO tells which (its phase); the wait for a menu is bounded (LINK_BUSY_WAIT_MS, LINK_BUSY_UPLOAD_MS).
static link_wait_note_t s_wait_note;
void link_set_wait_note(link_wait_note_t f) { s_wait_note = f; }

typedef struct {
    int port;
    const uint8_t *req;
    size_t n;
    uint8_t *out;
    size_t max, *got;
    uint32_t ready_ms;
} busy_call_t;

static link_status_t busy_attempt(void *ctx) {
    busy_call_t *c = ctx;
    return call_ms(c->port, c->req, c->n, c->out, c->max, c->got, c->ready_ms);
}
static bool busy_held(void *ctx) {
    busy_call_t *c = ctx;
    link_hello_t h;
    return link_hello_ms(c->port, &h, LINK_WAIT_QUICK) == LINK_OK && h.phase != 0;
}
static void busy_sleep(void *ctx, uint32_t ms) { (void)ctx; sleep_ms(ms); }
static void busy_waiting(void *ctx, uint32_t waited_ms) {
    if (s_wait_note) s_wait_note(((busy_call_t *)ctx)->port, waited_ms);
}

static link_status_t call_busy_for(int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got,
                                   uint32_t ready_ms, uint32_t max_wait_ms) {
    busy_call_t c = {port, req, n, out, max, got, ready_ms};
    link_retry_t r = {busy_attempt, busy_held, busy_sleep, busy_waiting, max_wait_ms, &c};
    return link_retry_busy(&r);
}

static link_status_t call_busy(int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got,
                               uint32_t ready_ms) {
    return call_busy_for(port, req, n, out, max, got, ready_ms, LINK_BUSY_WAIT_MS);
}

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

link_status_t link_hello(int port, link_hello_t *h) { return link_hello_ms(port, h, LINK_WAIT_LONG); }
link_status_t link_list(int port, link_list_t *l) { return link_list_ms(port, l, LINK_WAIT_LONG); }

link_status_t link_hello_ms(int port, link_hello_t *h, uint32_t ready_ms) {
    uint8_t c = 0x01, b[LINK_HELLO_MAX + 1];   // one more: an answer clipped to the buffer is refused, not misread
    size_t n;
    link_status_t s = call_ms(port, &c, 1, b, sizeof b, &n, ready_ms);
    if (s) return s;
    if (n > LINK_HELLO_MAX) return LINK_E_PROTOCOL;
    if (!link_parse_hello(b, n, h)) return LINK_E_PROTOCOL;
    link_lock(UINT32_MAX);
    lc_hello(&s_clock[port], h->proto);   // proto 8: the fast clock from the next exchange (link_clock.h)
    link_unlock();
    return LINK_OK;
}

link_status_t link_list_ms(int port, link_list_t *l, uint32_t ready_ms) {
    uint8_t c = 0x02, b[LINK_LIST_MAX];
    size_t n;
    link_status_t s = call_ms(port, &c, 1, b, sizeof b, &n, ready_ms);
    if (s) return s;
    return link_parse_list(b, n, l) ? LINK_OK : LINK_E_PROTOCOL;
}

static link_status_t one_arg(int port, uint8_t cmd, int a) {
    if (a < 0 || a > 255) return LINK_E_ARGS;
    uint8_t r[2] = {cmd, (uint8_t)a};
    return call_busy(port, r, 2, NULL, 0, NULL, LINK_WAIT_LONG);
}
link_status_t link_select(int port, int i) { return one_arg(port, 0x03, i); }
link_status_t link_role(int port, int role) { return one_arg(port, 0x04, role); }
link_status_t link_delete(int port, int i) { return one_arg(port, 0x05, i); }
link_status_t link_restart(int port, int i) { return one_arg(port, 0x07, i < 0 ? 0xff : i); }
link_status_t link_netspike(int port, int kb) {
    if (kb < 1 || kb > LINK_NETSPIKE_KB_MAX) return LINK_E_ARGS;
    uint8_t r[4] = {0x07, 0xfb, (uint8_t)kb, (uint8_t)(kb >> 8)};
    return call_busy(port, r, 4, NULL, 0, NULL, LINK_WAIT_LONG);
}

link_status_t link_log(int port, char *buf, size_t max, size_t *got) {
    uint8_t c = 0x06;
    size_t n = 0;
    link_status_t s = link_call(port, &c, 1, (uint8_t *)buf, max ? max - 1 : 0, &n);
    if (max) buf[n] = 0;
    if (got) *got = n;
    return s;
}

link_status_t link_arrange(int port, const link_ref_t *order, int n, const link_ref_t *def) {
    uint8_t r[LINK_ARRANGE_FRAME_MAX];
    size_t k = link_frame_arrange(r, order, n, def);
    if (!k) return LINK_E_ARGS;
    return call_busy(port, r, k, NULL, 0, NULL, LINK_WAIT_LONG);
}

link_status_t link_read(int port, link_ref_t img, uint32_t pos, uint8_t *buf, uint16_t len) {
    if (len == 0 || len > LINK_READ_MAX) return LINK_E_ARGS;
    uint8_t r[LINK_READ_FRAME];
    size_t got;
    link_status_t s = link_call(port, r, link_frame_read(r, img, pos, len), buf, len, &got);
    if (s) return s;
    return got == len ? LINK_OK : LINK_E_PROTOCOL;
}

link_status_t link_lib_page(int port, uint32_t total, uint32_t offset, const link_lib_entry_t *e, int n) {
    static ROM_PSRAM_COMBO("lkpage") uint8_t r[LINK_LIB_PAGE_FRAME];   // (static: core0's stack; the lock keeps the console's core out of it)
    link_lock(UINT32_MAX);
    size_t k = link_frame_lib_page(r, total, offset, e, n);
    link_status_t s = k ? call_ms(port, r, k, NULL, 0, NULL, LINK_WAIT_LONG) : LINK_E_ARGS;   // once: BUSY is the want gone
    link_unlock();
    return s;
}

// An upload's frames (link_frames.c link_upload_frames) through one of these. The adapter may first compact its store
// to make room: WRITE_BEGIN answers "busy" once a step would take it past its 15 s budget (adapter link.c
// COMPACT_BUDGET_US), keeping the work done, until there is room; each try waits up to LINK_WAIT_WRITE_BEGIN for READY,
// as the step it is in always finishes. A 15 MB store compacts in well under 30 tries. Or the menu is open:
// WRITE_BEGIN waits LINK_BUSY_WAIT_MS for it (call_busy) and fails, nothing is lost yet; the pieces after it wait up to
// LINK_BUSY_UPLOAD_MS, the upload being under way.
static link_status_t send_waiting(void *ctx, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got) {
    int port = *(const int *)ctx;
    uint32_t ready_ms, max_wait_ms;
    link_upload_waits(req[0], &ready_ms, &max_wait_ms);
    return call_busy_for(port, req, n, out, max, got, ready_ms, max_wait_ms);
}

// The boot menu's fetch: one try per frame, BUSY included (the want is gone: link_upload_fetch).
static link_status_t send_once(void *ctx, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got) {
    int port = *(const int *)ctx;
    return call_ms(port, req, n, out, max, got, req[0] == 0x10 ? LINK_WAIT_WRITE_BEGIN : LINK_WAIT_LONG);
}

static ROM_PSRAM_COMBO("lkup") uint8_t s_upload_req[LINK_UPLOAD_FRAME];   // (built before each send)

link_status_t link_fw_call(int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got,
                           uint32_t busy_ms) {
    if (port < 0 || port >= LINK_PORTS || n == 0) return LINK_E_ARGS;
    uint32_t ready_ms, max_wait_ms;
    link_upload_waits(req[0], &ready_ms, &max_wait_ms);
    return call_busy_for(port, req, n, out, max, got, ready_ms, busy_ms < max_wait_ms ? busy_ms : max_wait_ms);
}

link_status_t link_menu_set(int port, const uint8_t *blob, uint16_t len) {
    static ROM_PSRAM_COMBO("lkmenu") uint8_t req[LINK_MENU_SET_FRAME];
    if (len == 0 || len > LINK_MENU_BLOB_MAX) return LINK_E_ARGS;
    link_lock(UINT32_MAX);
    link_status_t s = LINK_OK;
    for (uint32_t pos = 0; pos < len && !s; pos += LINK_MENU_PIECE) {
        uint32_t k = len - pos < LINK_MENU_PIECE ? len - pos : LINK_MENU_PIECE;
        size_t n = link_frame_menu_set(req, (uint16_t)pos, len, blob + pos, k);
        s = call_busy(port, req, n, NULL, 0, NULL, LINK_WAIT_LONG);   // the last piece commits: a flash write
    }
    link_unlock();
    return s;
}

link_status_t link_menu_get(int port, uint8_t *buf, uint16_t cap, uint16_t *len) {
    uint8_t req[LINK_MENU_GET_FRAME], b[2 + LINK_MENU_PIECE];
    *len = 0;
    link_lock(UINT32_MAX);
    link_status_t s = LINK_OK;
    uint32_t total = 0;
    for (uint32_t pos = 0;; ) {
        size_t n = link_frame_menu_get(req, (uint16_t)pos), got = 0;
        if ((s = link_call(port, req, n, b, sizeof b, &got))) break;
        if (got < 2) { s = LINK_E_PROTOCOL; break; }
        uint32_t t = le16(b), k = got - 2;
        if (pos == 0) total = t;
        if (t != total || t > cap || k > total - pos) { s = LINK_E_PROTOCOL; break; }   // changed meanwhile, or no room
        memcpy(buf + pos, b + 2, k);
        pos += k;
        if (pos >= total) break;
        if (k == 0) { s = LINK_E_PROTOCOL; break; }
    }
    if (!s) *len = (uint16_t)total;
    link_unlock();
    return s;
}

link_status_t link_upload(int port, const uint8_t *img, uint32_t size, int *index,
                          void (*progress)(uint32_t done, uint32_t total)) {
    return link_upload_flags(port, img, size, 0, index, progress);
}

link_status_t link_upload_flags(int port, const uint8_t *img, uint32_t size, uint8_t flags, int *index,
                                void (*progress)(uint32_t done, uint32_t total)) {
    link_lock(UINT32_MAX);
    link_status_t s = link_upload_frames(send_waiting, &port, s_upload_req, img, size, flags, index, progress);
    link_unlock();
    return s;
}

link_status_t link_upload_fetch(int port, const uint8_t *img, uint32_t size, int *index,
                                void (*progress)(uint32_t done, uint32_t total)) {
    if (port < 0 || port >= LINK_PORTS) return LINK_E_ARGS;
    link_lock(UINT32_MAX);
    link_status_t s = link_upload_frames(send_once, &port, s_upload_req, img, size, LINK_UPLOAD_ONCE, index, progress);
    link_unlock();
    return s;
}

void link_amiga_reset(uint32_t ms) {
    if (s_b->reset_out < 0) return;
    gpio_put(s_b->reset_out, 1);
    sleep_ms(ms);
    gpio_put(s_b->reset_out, 0);
}

bool link_amiga_in_reset(void) { return s_b->reset_in >= 0 && !gpio_get(s_b->reset_in); }
