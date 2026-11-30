// The main board's end of the adapter link: see adapter_link.h, and firmware/adapter/src/link.c for the frames.
#include "adapter_link.h"

#include <stdio.h>
#include <string.h>
#include "link_clock.h"
#include "link_frames.h"
#include "link_retry.h"
#include "hardware/adc.h"
#include "hardware/gpio.h"
#include "hardware/spi.h"
#include "pico/sync.h"
#include "pico/time.h"
#include "pico/platform.h"
#include "romnet_proto.h"

#define FRAME_MAX   1100          // the largest request: WRITE_DATA, 6 + 1024 bytes
_Static_assert(LINK_LIB_PAGE_FRAME <= FRAME_MAX && LINK_LIB_PAGE_FRAME <= LINK_ADAPTER_RX_MAX, "a full LIB_PAGE must fit");
#define RESP_MAX    1100

typedef struct {
    spi_inst_t *spi;
    uint8_t miso, ncs, sck, mosi, ready, vsense_gpio, vsense_twin;
} port_pins_t;

// Port A: SPI0 on GP4/6/7, nCS GP5, READY GP3. Port B: SPI1 on GP12/14/15, nCS GP13, READY GP11 (main-board
// schematic, hardware/README.md).
//
// VSENSE_A/B are on the module's header pins 31 and 32 (main-board parts.json, A1), the Pico's GP26/ADC0 and
// GP27/ADC1. The PIM726 is an RP2350B, whose ADC is on GP40-47 (ADC_BASE_PIN 40), not GP26-29: Pimoroni wires
// GP26 and GP40 to header pin 31, GP27 and GP41 to pin 32 (and GP28/GP42 to pin 34), with 1k between each pair. So
// the ADC reads VSENSE on GP40/GP41 (channels 0 and 1), and GP26/GP27 are kept Hi-Z with no pulls ("twin"): an RP2350
// GPIO resets with its pull-down on, which would load the 10k/10k divider through the 1k.
#define VSENSE_A_GPIO 40
#define VSENSE_B_GPIO 41
_Static_assert(ADC_BASE_PIN == 40, "the PIM726 is an RP2350B: its ADC starts at GP40");
_Static_assert(VSENSE_A_GPIO >= ADC_BASE_PIN && VSENSE_B_GPIO < ADC_BASE_PIN + NUM_ADC_CHANNELS,
               "VSENSE must be on ADC pins");
static const port_pins_t PORTS[LINK_PORTS] = {
    {spi0, 4, 5, 6, 7, 3, VSENSE_A_GPIO, 26},
    {spi1, 12, 13, 14, 15, 11, VSENSE_B_GPIO, 27},
};

#define PIN_RESET_OUT 20   // high = Q1 pulls the Amiga's /RST low
#define PIN_RESET_IN  21   // the Amiga's /RST, through 10k

static bool pins_on[LINK_PORTS];
static link_clock_t s_clock[LINK_PORTS];
static uint32_t s_sck_now[LINK_PORTS];   // what the port's SPI was set to
// Both cores use the link (core1's console, core0's adapter watch): one exchange, or one whole upload, at a time.
// Recursive, so a sequence (link_upload, or a caller's link_lock) can hold it across its exchanges.
static recursive_mutex_t s_lock;
static uint8_t resp[RESP_MAX + 2];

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
    }
    return "?";
}

void link_init(void) {
    recursive_mutex_init(&s_lock);
    gpio_init(PIN_RESET_OUT);
    gpio_put(PIN_RESET_OUT, 0);
    gpio_set_dir(PIN_RESET_OUT, GPIO_OUT);
    gpio_init(PIN_RESET_IN);
    gpio_set_dir(PIN_RESET_IN, GPIO_IN);
    adc_init();
    for (int p = 0; p < LINK_PORTS; p++) {
        const port_pins_t *q = &PORTS[p];
        adc_gpio_init(q->vsense_gpio);   // ADC function, digital input off, no pulls
        gpio_set_function(q->vsense_twin, GPIO_FUNC_NULL);
        gpio_disable_pulls(q->vsense_twin);
        gpio_set_input_enabled(q->vsense_twin, false);
        gpio_init(q->ready);
        gpio_set_dir(q->ready, GPIO_IN);
        gpio_pull_down(q->ready);   // no adapter: not ready
        const uint pins[] = {q->miso, q->sck, q->mosi, q->ncs};
        for (int i = 0; i < 4; i++) { gpio_init(pins[i]); gpio_disable_pulls(pins[i]); }
        pins_on[p] = false;
    }
}

bool link_lock(uint32_t ms) {
    if (ms == UINT32_MAX) { recursive_mutex_enter_blocking(&s_lock); return true; }
    return recursive_mutex_enter_timeout_ms(&s_lock, ms);
}

void link_unlock(void) { recursive_mutex_exit(&s_lock); }

// The console's core waits for the link at most this long (the other core may hold it for a whole upload): it answers
// "link in use" rather than going silent (bench 6af5bcd8).
#define CONSOLE_LOCK_MS 1000u
static bool lock_call(void) { return link_lock(get_core_num() == 1 ? CONSOLE_LOCK_MS : UINT32_MAX); }

bool link_powered(int port) {
    if (!lock_call()) return true;   // (the other core has it: say powered, the call itself then waits or says busy)
    adc_select_input(PORTS[port].vsense_gpio - ADC_BASE_PIN);
    bool on = adc_read() > 2482;   // 12 bit, 3.3 V full scale, the port's 5 V halved: above 4.0 V
    link_unlock();
    return on;
}

static void port_pins(int port, bool on) {
    if (on == pins_on[port]) return;
    const port_pins_t *q = &PORTS[port];
    pins_on[port] = on;
    if (on) {
        s_sck_now[port] = lc_sck(&s_clock[port]);
        spi_init(q->spi, s_sck_now[port]);
        spi_set_format(q->spi, 8, SPI_CPOL_1, SPI_CPHA_1, SPI_MSB_FIRST);
        gpio_set_function(q->miso, GPIO_FUNC_SPI);
        gpio_set_function(q->sck, GPIO_FUNC_SPI);
        gpio_set_function(q->mosi, GPIO_FUNC_SPI);
        gpio_init(q->ncs);
        gpio_put(q->ncs, 1);
        gpio_set_dir(q->ncs, GPIO_OUT);
    } else {
        spi_deinit(q->spi);
        const uint pins[] = {q->miso, q->sck, q->mosi, q->ncs};
        for (int i = 0; i < 4; i++) { gpio_init(pins[i]); gpio_disable_pulls(pins[i]); }
    }
}

static bool wait_ready(const port_pins_t *q, bool level, uint32_t ms) {
    absolute_time_t end = make_timeout_time_ms(ms);
    while (gpio_get(q->ready) != level)
        if (time_reached(end)) return false;
    return true;
}

// A response the adapter raised READY for that nobody read (an exchange given up on after its timeout, the adapter
// answering late) holds READY high until it is read: read it now, so the adapter starts over (link.c idle()).
static void drain_stale(const port_pins_t *q) {
    gpio_put(q->ncs, 0);
    spi_read_blocking(q->spi, 0, resp, 2);
    uint32_t len = resp[0] | resp[1] << 8;
    spi_read_blocking(q->spi, 0, resp + 2, len > RESP_MAX ? RESP_MAX : len);
    gpio_put(q->ncs, 1);
    wait_ready(q, false, 200);
}

// ready_ms bounds each wait for READY: LINK_WAIT_LONG for a command that may erase or CRC flash, less for a quick
// question (the watch's HELLO and LIST) so a dead adapter can't hold the caller long.
static link_status_t call_locked(int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got,
                                 uint32_t ready_ms) {
    const port_pins_t *q = &PORTS[port];
    if (!link_powered(port)) { port_pins(port, false); lc_unpowered(&s_clock[port]); return LINK_E_UNPOWERED; }
    port_pins(port, true);
    uint32_t want = lc_sck(&s_clock[port]);
    if (want != s_sck_now[port]) { spi_set_baudrate(q->spi, want); s_sck_now[port] = want; }
    if (gpio_get(q->ready)) drain_stale(q);
    // Still busy with the last one (a restart).
    if (!wait_ready(q, false, ready_ms < 3000 ? ready_ms : 3000)) return LINK_E_TIMEOUT;
    gpio_put(q->ncs, 0);
    spi_write_blocking(q->spi, req, n);
    gpio_put(q->ncs, 1);
    if (!wait_ready(q, true, ready_ms)) return LINK_E_TIMEOUT;  // erases and CRCs over flash take a while
    gpio_put(q->ncs, 0);
    spi_read_blocking(q->spi, 0, resp, 2);
    uint32_t len = resp[0] | resp[1] << 8;
    bool fits = len >= 2 && len <= RESP_MAX;
    if (!fits) len = len > RESP_MAX ? RESP_MAX : len;
    spi_read_blocking(q->spi, 0, resp + 2, len);
    gpio_put(q->ncs, 1);
    wait_ready(q, false, 200);
    if (!fits || resp[2] != req[0]) return LINK_E_PROTOCOL;
    if (resp[3]) return (link_status_t)resp[3];
    size_t pl = len - 2;
    if (pl > max) pl = max;
    if (out) memcpy(out, resp + 4, pl);
    if (got) *got = pl;
    return LINK_OK;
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
    static uint8_t a[8 + RN_MTU];
    size_t got = 0;
    if (call_locked(c->port, q, sizeof q, a, sizeof a, &got, 200) != LINK_OK || got < 4 || !(a[0] & RN_NF_UP)) return;
    q[2] = (uint8_t)(a[1] + 1);
    (void)call_locked(c->port, q, sizeof q, a, sizeof a, &got, 200);
}

static link_status_t call_ms(int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got,
                             uint32_t ready_ms) {
    if (got) *got = 0;
    if (port < 0 || port >= LINK_PORTS || n == 0 || n > FRAME_MAX) return LINK_E_ARGS;
    if (!lock_call()) return LINK_E_BUSY_LOCAL;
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

uint32_t link_set_sck(int port, uint32_t hz) {
    if (port < 0 || port >= LINK_PORTS) return 0;
    if (hz > LINK_SCK_FAST_MAX) hz = LINK_SCK_FAST_MAX;
    link_lock(UINT32_MAX);
    lc_override(&s_clock[port], hz);
    uint32_t want = lc_sck(&s_clock[port]), real = want;
    if (pins_on[port]) { real = spi_set_baudrate(PORTS[port].spi, want); s_sck_now[port] = want; }
    link_unlock();
    return real;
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

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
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
    uint8_t c = 0x02, b[3 + 17 * LINK_MAX_IMAGES];
    size_t n;
    link_status_t s = call_ms(port, &c, 1, b, sizeof b, &n, ready_ms);
    if (s) return s;
    if (n < 3 || n < 3 + 17u * b[0] || b[0] > LINK_MAX_IMAGES) return LINK_E_PROTOCOL;
    l->count = b[0]; l->selected = (int8_t)b[1]; l->current = (int8_t)b[2];
    for (int i = 0; i < l->count; i++) {
        const uint8_t *e = b + 3 + 17 * i;
        link_image_t *m = &l->img[i];
        m->offset = le32(e); m->size = le32(e + 4); m->crc32 = le32(e + 8);
        m->ver = le16(e + 12); m->rev = le16(e + 14);
        m->kick = e[16] & 1; m->servable = e[16] & 2; m->once = e[16] & 4;
    }
    return LINK_OK;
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
    static uint8_t r[LINK_LIB_PAGE_FRAME];   // (static: core0's stack; the lock keeps the console's core out of it)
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

static uint8_t s_upload_req[LINK_UPLOAD_FRAME];

link_status_t link_fw_call(int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got,
                           uint32_t busy_ms) {
    if (port < 0 || port >= LINK_PORTS || n == 0) return LINK_E_ARGS;
    uint32_t ready_ms, max_wait_ms;
    link_upload_waits(req[0], &ready_ms, &max_wait_ms);
    return call_busy_for(port, req, n, out, max, got, ready_ms, busy_ms < max_wait_ms ? busy_ms : max_wait_ms);
}

link_status_t link_menu_set(int port, const uint8_t *blob, uint16_t len) {
    static uint8_t req[LINK_MENU_SET_FRAME];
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
    gpio_put(PIN_RESET_OUT, 1);
    sleep_ms(ms);
    gpio_put(PIN_RESET_OUT, 0);
}

bool link_amiga_in_reset(void) { return !gpio_get(PIN_RESET_IN); }
