// The link's streaming self-test end to end: the main board's side (mainboard/src/link_stream.c) driving the adapter's
// (link.c's LINKTEST, on the host stand-ins for DMA/SPI/GPIO), with faults put in between them: frames lost, answers
// lost, bytes damaged either way, the adapter's sink starting over. Every byte must get through once, in order, and the
// counters must say what happened. Run: make -C wifi-rom/firmware/sim/test
#include <stdlib.h>
#include <string.h>
#include "crc32.h"
#include "flash_host.h"
#include "harness.h"
#include "link.h"
#include "link_stream.h"
#include "link_test.h"
#include "linkstub/link_stub.h"
#include "rom_bus.h"
#include "romswitch.h"

static uint16_t table[ROM_TABLE_WORDS];
uint16_t *wifirom_sim_table = table;
int wifirom_sim_role_cache = -1;
static uint64_t now_us;
uint64_t time_us_64(void) { return now_us; }
uint32_t wifirom_sim_fine_us(void) { return (uint32_t)now_us; }
void wifirom_sim_menu_event(int ev) { (void)ev; }
uint32_t rom_bus_reads(void) { return 0; }
uint32_t rom_bus_last_word_index(void) { return 0; }
uint32_t rom_bus_late(void) { return 0; }
void fw_hw_watchdog_start(uint32_t ms) { (void)ms; }
void fw_hw_watchdog_feed(void) {}
void fw_hw_watchdog_stop(void) {}
int fw_hw_reboot_flash_update(uint32_t off, uint32_t ms) { (void)off; (void)ms; return 0; }

static link_buf_t lb;
link_stub_dma_t link_stub_dma;
bool link_stub_ncs = true, link_stub_ready;
static romswitch_t sw;

// ---- the wire between the two, with faults

typedef struct {
    int drop_req_every;    // every n-th request never reaches the adapter (a timeout)
    int drop_ans_every;    // every n-th answer is lost after the adapter handled it (a timeout)
    int bad_req_every;     // every n-th request arrives with a byte flipped
    int bad_ans_every;     // every n-th answer arrives with a byte flipped
    int sink_restart_at;   // the adapter's sink starts over (RESET by itself: a restarted adapter) before this exchange
    int n;                 // exchanges so far
} wire_t;

static link_status_t xfer(void *ctx, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got) {
    wire_t *w = ctx;
    w->n++;
    *got = 0;
    if (w->sink_restart_at == w->n) lb.lt_expected = lb.lt_bytes = 0;
    if (w->drop_req_every && w->n % w->drop_req_every == 0) return LINK_E_TIMEOUT;
    memcpy(lb.rx, req, n);
    if (w->bad_req_every && w->n % w->bad_req_every == 0 && n > 12) lb.rx[n / 2] ^= 0x10;
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - (uint32_t)n;
    link_poll();
    if (!link_stub_ready) return LINK_E_TIMEOUT;
    uint32_t len = lb.tx[0] | lb.tx[1] << 8;
    uint8_t cmd = lb.tx[2], st = lb.tx[3];
    static uint8_t ans[LINK_TX_MAX];
    memcpy(ans, lb.tx + 4, len - 2);
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - (2 + len);
    link_poll();
    if (w->drop_ans_every && w->n % w->drop_ans_every == 0) return LINK_E_TIMEOUT;
    if (w->bad_ans_every && w->n % w->bad_ans_every == 0 && len > 20) ans[len / 2] ^= 0x01;
    if (cmd != req[0]) return LINK_E_PROTOCOL;
    if (st) return (link_status_t)st;
    size_t pl = len - 2 < max ? len - 2 : max;
    memcpy(out, ans, pl);
    *got = pl;
    return LINK_OK;
}

static void setup(void) {
    host_reset_flash();
    memset(&sw, 0, sizeof sw);
    link_init(&lb, &sw);
}

// ---- tests

static void t_frames(void) {   // the bytes on the wire, as link_test.h has them
    uint8_t f[LT_SINK_FRAME(4)], d[4] = {1, 2, 3, 4};
    CHECK(ls_frame_sink(f, 0x01020304, d, 4) == 16);
    CHECK(f[0] == 0x18 && f[1] == 1 && f[2] == 4 && f[5] == 1 && f[6] == 4 && f[7] == 0 && f[8] == 1 && f[11] == 4);
    uint32_t crc = crc32_update(0, f + 2, 10);
    CHECK(f[12] == (uint8_t)crc && f[15] == (uint8_t)(crc >> 24));
    CHECK(ls_frame_sink(f, 0, d, LT_SINK_MAX + 1) == 0);
    uint8_t s[8];
    CHECK(ls_frame_source(s, 7, 580) == 8 && s[1] == 2 && s[2] == 7 && s[6] == (580 & 0xff) && s[7] == 580 >> 8);
}

static void t_clean(void) {
    setup();
    wire_t w = {0};
    ls_stats_t st;
    CHECK(ls_sink(xfer, &w, 256 * 1024, LT_SINK_MAX, &st) == LINK_OK);
    CHECK(st.bytes == 256 * 1024 && st.frames == 256 && st.sent == 256 && st.lost + st.crc + st.gaps + st.dups == 0);
    CHECK(lb.lt_bytes == 256 * 1024 && lb.lt_expected == 256 && lb.lt_crc == 0);
    CHECK(ls_source(xfer, &w, 256 * 1024, LT_SOURCE_MAX, &st) == LINK_OK);
    CHECK(st.bytes == 256 * 1024 && st.frames == (256 * 1024 + 579) / 580 && st.lost + st.crc == 0);
    CHECK(lb.lt_sourced == st.frames);
    // a length that isn't a whole number of frames: the last one shorter
    CHECK(ls_sink(xfer, &w, 3000, 1000, &st) == LINK_OK && st.frames == 3 && lb.lt_bytes == 3000);
    CHECK(ls_sink(xfer, &w, 3001, 1000, &st) == LINK_OK && st.frames == 4 && lb.lt_bytes == 3001);
    CHECK(ls_source(xfer, &w, 1001, 500, &st) == LINK_OK && st.frames == 3 && st.bytes == 1001);
}

static void t_requests_lost(void) {   // a frame that never arrives: the same again, nothing doubled
    setup();
    wire_t w = {.drop_req_every = 7};
    ls_stats_t st;
    CHECK(ls_sink(xfer, &w, 64 * 1024, LT_SINK_MAX, &st) == LINK_OK);
    CHECK(st.bytes == 64 * 1024 && lb.lt_bytes == 64 * 1024 && st.lost > 0 && st.dups == 0);
    CHECK(ls_source(xfer, &w, 64 * 1024, LT_SOURCE_MAX, &st) == LINK_OK && st.bytes == 64 * 1024 && st.lost > 0);
}

static void t_answers_lost(void) {   // taken, its answer lost: sent again, the sink says DUP, taken once
    setup();
    wire_t w = {.drop_ans_every = 5};
    ls_stats_t st;
    CHECK(ls_sink(xfer, &w, 64 * 1024, LT_SINK_MAX, &st) == LINK_OK);
    CHECK(st.bytes == 64 * 1024 && lb.lt_bytes == 64 * 1024 && lb.lt_expected == 64 && st.dups > 0 && lb.lt_dups == st.dups);
    CHECK(ls_source(xfer, &w, 64 * 1024, LT_SOURCE_MAX, &st) == LINK_OK && st.bytes == 64 * 1024 && st.lost > 0);
}

static void t_damaged(void) {   // a byte flipped either way: the CRC finds it, the frame goes again
    setup();
    wire_t w = {.bad_req_every = 3};
    ls_stats_t st;
    CHECK(ls_sink(xfer, &w, 64 * 1024, LT_SINK_MAX, &st) == LINK_OK);
    CHECK(st.bytes == 64 * 1024 && lb.lt_bytes == 64 * 1024 && st.crc > 0 && lb.lt_crc == st.crc);
    w = (wire_t){.bad_ans_every = 3};
    CHECK(ls_source(xfer, &w, 64 * 1024, LT_SOURCE_MAX, &st) == LINK_OK && st.bytes == 64 * 1024 && st.crc > 0);
    // a source answer from the wrong place, good CRC and all: refused by its pattern
    uint8_t ans[LT_SOURCE_ANSWER(16)];
    ans[0] = 5; ans[1] = ans[2] = ans[3] = 0; ans[4] = 16; ans[5] = 0;
    ls_pattern(ans + 6, 6, 16);
    uint32_t c = crc32_update(0, ans, 22);
    for (int i = 0; i < 4; i++) ans[22 + i] = (uint8_t)(c >> 8 * i);
    CHECK(!ls_source_check(ans, sizeof ans, 5, 16));
    ls_pattern(ans + 6, 5, 16);
    c = crc32_update(0, ans, 22);
    for (int i = 0; i < 4; i++) ans[22 + i] = (uint8_t)(c >> 8 * i);
    CHECK(ls_source_check(ans, sizeof ans, 5, 16) && !ls_source_check(ans, sizeof ans, 4, 16));
}

static void t_resync(void) {   // the sink starts over mid-run (GAP, expected 0): back there, every byte through once
    setup();
    wire_t w = {.sink_restart_at = 20};
    ls_stats_t st;
    CHECK(ls_sink(xfer, &w, 64 * 1024, LT_SINK_MAX, &st) == LINK_OK);
    CHECK(st.gaps == 1 && st.bytes == 64 * 1024 && lb.lt_bytes == 64 * 1024 && lb.lt_expected == 64);
    // the adapter answering nothing at all: given up after LS_TRIES, not forever
    w = (wire_t){.drop_req_every = 1};
    CHECK(ls_sink(xfer, &w, 4096, LT_SINK_MAX, &st) == LINK_E_TIMEOUT && st.sent <= LS_TRIES);
    CHECK(ls_source(xfer, &w, 4096, LT_SOURCE_MAX, &st) == LINK_E_TIMEOUT && st.sent == LS_TRIES);
}

static void t_adapter_refuses_bad_frames(void) {
    setup();
    wire_t w = {0};
    uint8_t ans[32];
    size_t got;
    CHECK(xfer(&w, (const uint8_t[]){0x18}, 1, ans, sizeof ans, &got) == LINK_E_ARGS);
    CHECK(xfer(&w, (const uint8_t[]){0x18, 9}, 2, ans, sizeof ans, &got) == LINK_E_ARGS);
    CHECK(xfer(&w, (const uint8_t[]){0x18, 1, 0, 0, 0, 0, 4, 0, 1, 2}, 10, ans, sizeof ans, &got) == LINK_E_ARGS);   // short
    CHECK(xfer(&w, (const uint8_t[]){0x18, 2, 0, 0, 0, 0, 0x45, 0x02}, 8, ans, sizeof ans, &got) == LINK_E_ARGS);    // 581
    CHECK(xfer(&w, (const uint8_t[]){0x01}, 1, ans, sizeof ans, &got) == LINK_OK && ans[0] == 9);   // HELLO: proto 9 (8: LINKTEST)
}

int main(void) {
    static const harness_test_t tests[] = {
        {"linktest: the frames' bytes", t_frames},
        {"linktest: 256 KB each way, clean; short last frames", t_clean},
        {"linktest: frames lost on the way: sent again, nothing doubled", t_requests_lost},
        {"linktest: answers lost: sent again, the sink says DUP, taken once", t_answers_lost},
        {"linktest: bytes damaged either way, a frame from the wrong place", t_damaged},
        {"linktest: the sink starting over (resync); an adapter that never answers", t_resync},
        {"linktest: malformed frames refused; HELLO says proto 9", t_adapter_refuses_bad_frames},
    };
    return run_tests(tests, sizeof tests / sizeof tests[0]);
}
