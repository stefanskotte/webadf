// Host tests for rom_report_json: the `rom` object of a status report, checked byte for byte against the shape
// of webadf's src/lib/rom/state.ts. Run: make -C wifi-rom/firmware/mainboard/test
#include <stdio.h>
#include <string.h>
#include "rom_report.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
#define CHECK_STR(got, want) do { if (strcmp((got), (want))) { \
    printf("  FAIL %s:%d:\n    got  %s\n    want %s\n", __FILE__, __LINE__, (got), (want)); failures++; } } while (0)

#define K256 262144u
#define K512 524288u

static void img(link_list_t *l, uint32_t size, uint32_t crc, int ver, int rev) {
    link_image_t *m = &l->img[l->count++];
    memset(m, 0, sizeof *m);
    m->size = size; m->crc32 = crc;
    m->kick = ver >= 0;
    m->ver = (uint16_t)(ver < 0 ? 0 : ver); m->rev = (uint16_t)(rev < 0 ? 0 : rev);
    m->servable = true;
}

// A powered adapter that answered HELLO and LIST: role, free, menu default and running.
static void adapter(rom_port_t *p, int role, uint32_t free, int selected, int current) {
    memset(p, 0, sizeof *p);
    p->powered = true;
    p->hello_st = LINK_OK;
    p->hello.proto = LINK_PROTO;
    p->hello.role = (uint8_t)role;
    p->hello.free = free;
    p->list_st = LINK_OK;
    p->list.selected = (int8_t)selected;
    p->list.current = (int8_t)current;
}

static void two_images(link_list_t *l) {
    img(l, K512, 0x9a15519d, 40, 68);   // a Kickstart 3.1
    img(l, K256, 0x0000beef, -1, -1);   // not a Kickstart: ver/rev null
}

static char out[4096];

static void test_16bit_board(void) {
    rom_board_t b;
    memset(&b, 0, sizeof b);
    adapter(&b.port[0], 0, 7340032, 1, 0);
    two_images(&b.port[0].list);
    int n = rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK(n == (int)strlen(out));
    CHECK_STR(out, "{\"bus\":16,\"adapters\":[\"ok\"],\"free\":7340032,\"running\":0,\"default\":1,\"images\":["
                   "{\"size\":524288,\"crc\":\"9a15519d\",\"ver\":40,\"rev\":68},"
                   "{\"size\":262144,\"crc\":\"0000beef\",\"ver\":null,\"rev\":null}],\"jobAck\":0,\"job\":null}");
    CHECK(rom_board_bus(&b) == 16);
}

// A once image (Boot once) carries "o":1; a kept one nothing (old servers' parsers see the shape they know).
static void test_once_image(void) {
    rom_board_t b;
    memset(&b, 0, sizeof b);
    adapter(&b.port[0], 0, 7340032, 0, 1);
    two_images(&b.port[0].list);
    b.port[0].list.img[1].once = true;
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK_STR(out, "{\"bus\":16,\"adapters\":[\"ok\"],\"free\":7340032,\"running\":1,\"default\":0,\"images\":["
                   "{\"size\":524288,\"crc\":\"9a15519d\",\"ver\":40,\"rev\":68},"
                   "{\"size\":262144,\"crc\":\"0000beef\",\"ver\":null,\"rev\":null,\"o\":1}],\"jobAck\":0,\"job\":null}");
    // a Kickstart once image: after ver/rev
    b.port[0].list.img[1].once = false;
    b.port[0].list.img[0].once = true;
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK(strstr(out, "{\"size\":524288,\"crc\":\"9a15519d\",\"ver\":40,\"rev\":68,\"o\":1},"
                      "{\"size\":262144,\"crc\":\"0000beef\",\"ver\":null,\"rev\":null}]") != NULL);
    int count = 0;
    for (const char *q = out; (q = strstr(q, "\"o\":")); q++) count++;
    CHECK(count == 1);
}

static void test_16bit_on_port_b(void) {
    rom_board_t b;
    memset(&b, 0, sizeof b);
    adapter(&b.port[1], 0, 1000, 0, 0);
    img(&b.port[1].list, K256, 0x12345678, 34, 5);
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK_STR(out, "{\"bus\":16,\"adapters\":[\"ok\"],\"free\":1000,\"running\":0,\"default\":0,\"images\":["
                   "{\"size\":262144,\"crc\":\"12345678\",\"ver\":34,\"rev\":5}],\"jobAck\":0,\"job\":null}");
}

static void test_empty_board(void) {
    rom_board_t b;
    memset(&b, 0, sizeof b);
    adapter(&b.port[0], 0, 15728640, -1, -1);
    rom_report_json(out, sizeof out, &b, 7, NULL);
    CHECK_STR(out, "{\"bus\":16,\"adapters\":[\"ok\"],\"free\":15728640,\"running\":-1,\"default\":-1,\"images\":[],"
                   "\"jobAck\":7,\"job\":null}");
}

static void test_pair_matching(void) {
    rom_board_t b;
    memset(&b, 0, sizeof b);
    adapter(&b.port[0], 1, 5000000, 0, 1);
    adapter(&b.port[1], 2, 4000000, 0, 1);
    two_images(&b.port[0].list);
    two_images(&b.port[1].list);
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK_STR(out, "{\"bus\":32,\"adapters\":[\"ok\",\"ok\"],\"free\":4000000,\"running\":1,\"default\":0,\"images\":["
                   "{\"size\":524288,\"crc\":\"9a15519d\",\"ver\":40,\"rev\":68},"
                   "{\"size\":262144,\"crc\":\"0000beef\",\"ver\":null,\"rev\":null}],\"jobAck\":0,\"job\":null}");
    CHECK(rom_board_bus(&b) == 32);
}

static void test_pair_mismatch(void) {
    rom_board_t b;
    memset(&b, 0, sizeof b);
    adapter(&b.port[0], 1, 5000000, 0, 0);
    adapter(&b.port[1], 2, 5000000, 0, 0);
    two_images(&b.port[0].list);
    img(&b.port[1].list, K512, 0x9a15519d, 40, 68);   // only the first image
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK(strstr(out, "\"adapters\":[\"error\",\"error\"]") != NULL);
    CHECK(strstr(out, "\"bus\":32") != NULL);

    // Same images in another order: a mismatch too.
    memset(&b.port[1].list, 0, sizeof b.port[1].list);
    img(&b.port[1].list, K256, 0x0000beef, -1, -1);
    img(&b.port[1].list, K512, 0x9a15519d, 40, 68);
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK(strstr(out, "\"adapters\":[\"error\",\"error\"]") != NULL);

    // Same list, different defaults.
    memset(&b.port[1].list, 0, sizeof b.port[1].list);
    two_images(&b.port[1].list);
    b.port[1].list.selected = 1;
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK(strstr(out, "\"adapters\":[\"error\",\"error\"]") != NULL);

    // Two adapters with the same half.
    b.port[1].list.selected = 0;
    b.port[1].hello.role = 1;
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK(strstr(out, "\"adapters\":[\"error\",\"error\"]") != NULL);
}

static void test_unpowered(void) {
    rom_board_t b;
    memset(&b, 0, sizeof b);   // nothing powered, bus never seen
    rom_report_json(out, sizeof out, &b, 3, NULL);
    CHECK_STR(out, "{\"bus\":16,\"adapters\":[\"unpowered\"],\"free\":0,\"running\":-1,\"default\":-1,\"images\":[],"
                   "\"jobAck\":3,\"job\":null}");
    b.last_bus = 32;           // a pair, the Amiga off
    rom_report_json(out, sizeof out, &b, 3, NULL);
    CHECK_STR(out, "{\"bus\":32,\"adapters\":[\"unpowered\",\"unpowered\"],\"free\":0,\"running\":-1,\"default\":-1,"
                   "\"images\":[],\"jobAck\":3,\"job\":null}");
}

static void test_absent(void) {
    rom_board_t b;
    memset(&b, 0, sizeof b);
    adapter(&b.port[0], 1, 5000000, 0, 0);   // a high half; the low half's port has no power
    two_images(&b.port[0].list);
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK(strstr(out, "{\"bus\":32,\"adapters\":[\"ok\",\"absent\"],\"free\":5000000,\"running\":0,\"default\":0,") == out);
}

static void test_errors(void) {
    rom_board_t b;
    memset(&b, 0, sizeof b);
    b.port[0].powered = true;               // powered, no answer
    b.port[0].hello_st = LINK_E_TIMEOUT;
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK_STR(out, "{\"bus\":16,\"adapters\":[\"error\"],\"free\":0,\"running\":-1,\"default\":-1,\"images\":[],"
                   "\"jobAck\":0,\"job\":null}");

    adapter(&b.port[0], 0, 1000, 0, 0);     // an adapter on the old link protocol: its list shows, jobs can't run
    b.port[0].hello.proto = 1;
    img(&b.port[0].list, K256, 0x12345678, 34, 5);
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK(strstr(out, "\"adapters\":[\"error\"]") != NULL);
    CHECK(strstr(out, "\"crc\":\"12345678\"") != NULL);

    adapter(&b.port[0], 0, 1000, 0, 0);     // HELLO answered, LIST didn't
    b.port[0].list_st = LINK_E_PROTOCOL;
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK(strstr(out, "\"adapters\":[\"error\"]") != NULL);
    CHECK(strstr(out, "\"images\":[]") != NULL);

    memset(&b, 0, sizeof b);                // two 16-bit adapters on one board: neither is trusted
    adapter(&b.port[0], 0, 1000, 0, 0);
    adapter(&b.port[1], 0, 1000, 0, 0);
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK(strstr(out, "{\"bus\":16,\"adapters\":[\"error\",\"error\"]") == out);

    memset(&b, 0, sizeof b);                // a pair where one half is set to 16-bit
    adapter(&b.port[0], 1, 1000, 0, 0);
    adapter(&b.port[1], 0, 1000, 0, 0);
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK(strstr(out, "{\"bus\":32,\"adapters\":[\"ok\",\"error\"]") == out);
}

static void test_odd_sizes_left_out(void) {
    rom_board_t b;
    memset(&b, 0, sizeof b);
    adapter(&b.port[0], 0, 0, 2, 2);
    img(&b.port[0].list, 1048576, 0x11111111, -1, -1);   // 1 MB: the web can't take it
    img(&b.port[0].list, K256, 0x22222222, 34, 5);
    img(&b.port[0].list, K512, 0x33333333, 40, 68);
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK_STR(out, "{\"bus\":16,\"adapters\":[\"ok\"],\"free\":0,\"running\":1,\"default\":1,\"images\":["
                   "{\"size\":262144,\"crc\":\"22222222\",\"ver\":34,\"rev\":5},"
                   "{\"size\":524288,\"crc\":\"33333333\",\"ver\":40,\"rev\":68}],\"jobAck\":0,\"job\":null}");
    b.port[0].list.selected = 0;   // the default is the left-out one: none
    b.port[0].list.current = 5;    // past the list: unknown
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK(strstr(out, "\"running\":-1,\"default\":-1,") != NULL);
}

static void test_job_result(void) {
    rom_board_t b;
    memset(&b, 0, sizeof b);
    adapter(&b.port[0], 0, 0, -1, -1);
    rc_job_result_t r = {.seq = 12, .ok = true, .error = "", .index = 4};
    rom_report_json(out, sizeof out, &b, 12, &r);
    CHECK(strstr(out, ",\"jobAck\":12,\"job\":{\"seq\":12,\"ok\":true,\"error\":null,\"index\":4}}") != NULL);
    rc_job_result_t f = {.seq = 13, .ok = false, .error = "no \"room\"\\\n", .index = -1};
    rom_report_json(out, sizeof out, &b, 13, &f);
    CHECK(strstr(out, ",\"jobAck\":13,\"job\":{\"seq\":13,\"ok\":false,\"error\":\"no \\\"room\\\"\\\\\\u000a\","
                      "\"index\":null}}") != NULL);
}

// jobGo (review 2026-12-02 round 2 item 4a): a Boot once taken after its wait; never beside jobWait.
static void test_job_go(void) {
    rom_board_t b;
    memset(&b, 0, sizeof b);
    b.job_go_seq = 52;
    int n = rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK(n > 0 && strstr(out, ",\"jobGo\":{\"seq\":52},\"jobAck\":0") != NULL && !strstr(out, "jobWait"));
    b.job_go_seq = 0;
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK(!strstr(out, "jobGo") && !strstr(out, "jobWait"));
}

static void test_full_board_fits_and_overflow(void) {
    rom_board_t b;
    memset(&b, 0, sizeof b);
    adapter(&b.port[0], 1, 0xffffffffu, 31, 31);
    adapter(&b.port[1], 2, 0xffffffffu, 31, 31);
    // the longest version the report carries (FW_VERSION_MAX - 1 = 31 characters), on both ports: adapterFw in the worst case
    strcpy(b.port[0].hello.fw, "romserve 0.2.0+g1a2b3c4d5e6f7a8b9c0d1e-d x");
    strcpy(b.port[1].hello.fw, "romserve 0.2.0+g1a2b3c4d5e6f7a8b9c0d1e-d x");
    for (int i = 0; i < LINK_MAX_IMAGES; i++) {
        img(&b.port[0].list, K512, 0xf0000000u + (uint32_t)i, 65535, 65535);
        img(&b.port[1].list, K512, 0xf0000000u + (uint32_t)i, 65535, 65535);
        b.port[0].list.img[i].once = true;   // more than an adapter ever holds (one, or two while one runs)
    }
    // the longest update states (adapter_update.h: "failed: " and a why of AU_WHY_MAX - 1), and the field filled up
    for (int p = 0; p < LINK_PORTS; p++) memset(b.fw_state[p], '"', ROM_FW_STATE_MAX - 1);   // each escaped: 2 bytes
    rc_job_result_t f = {.seq = 4000000000u, .ok = false, .index = -1};
    memset(f.error, 'x', sizeof f.error - 1);
    f.error[sizeof f.error - 1] = 0;
    b.net = (rom_net_state_t){.known = true, .on = true, .live = false, .port = 1, .ack = 4294967295u};   // romnet's "net"
    b.job_wait_seq = 4000000000u;   // (the longer of jobWait and jobGo, which never come together)
    b.job_go_seq = 4000000000u;
    int n = rom_report_json(out, sizeof out, &b, 4000000000u, &f);
    CHECK(strstr(out, ",\"jobWait\":{\"seq\":4000000000,\"why\":\"memory\"},\"jobAck\"") != NULL && !strstr(out, "jobGo"));
    CHECK(strstr(out, ",\"net\":{\"on\":true,\"port\":\"B\",\"ack\":4294967295,\"live\":false},\"jobWait\"") != NULL);
    CHECK(strstr(out, "\"adapterFw\":[\"0.2.0+g1a2b3c4d5e6f7a8b9c0d1e-d\",\"0.2.0+g1a2b3c4d5e6f7a8b9c0d1e-d\"]") != NULL);
    CHECK(strstr(out, "\"adapterFwState\":[\"\\\"\\\"") != NULL);
    CHECK(n > 0 && n < 2816);   // net_main's s_rom_json has room for the worst case
    // ... and the status around it, with the diag object a status adds (rom_host.c s_rom_out: 2816 + ROM_DIAG_JSON_MAX;
    // rom_client.h RC_STATUS_MAX: the update tail, the rest)
    CHECK(n + 9 + ROM_DIAG_JSON_MAX < 2816 + ROM_DIAG_JSON_MAX);
    CHECK(n + 9 + ROM_DIAG_JSON_MAX + 512 + 200 < 4096);
    printf("  worst case: %d bytes\n", n);
    CHECK(rom_report_json(out, n, &b, 4000000000u, &f) == -1);   // one byte short (the NUL)
    CHECK(rom_report_json(out, n + 1, &b, 4000000000u, &f) == n);
    CHECK(rom_report_json(out, 10, &b, 0, NULL) == -1);
}

// The watch LISTs only when HELLO says the list may have changed (LIST walks the store: ~0.5 s+ on real flash).
static void test_list_needed(void) {
    rom_port_t last;
    adapter(&last, 0, 7340032, 1, 0);
    two_images(&last.list);
    last.hello.count = 2;
    last.hello.current = 0;
    last.hello.selected = 1;
    last.hello.serving_crc = 0x9a15519d;
    link_hello_t h = last.hello;
    CHECK(!rom_list_needed(&last, &h));
    // counters and the firmware string don't matter
    h.reads += 1000; h.late = 3; h.switches = 9; h.phase = 2; h.fw[0] = 'x';
    CHECK(!rom_list_needed(&last, &h));
    // each field that goes with a list change does
    h = last.hello; h.count = 3;                 CHECK(rom_list_needed(&last, &h));   // an add
    h = last.hello; h.free -= 262144;            CHECK(rom_list_needed(&last, &h));   // an add or a remove
    h = last.hello; h.selected = 0;              CHECK(rom_list_needed(&last, &h));   // a default from the menu
    h = last.hello; h.current = 1;               CHECK(rom_list_needed(&last, &h));   // a restart
    h = last.hello; h.serving_crc = 1;           CHECK(rom_list_needed(&last, &h));
    h = last.hello; h.role = 1;                  CHECK(rom_list_needed(&last, &h));
    h = last.hello; h.proto = LINK_PROTO + 1;    CHECK(rom_list_needed(&last, &h));
    // no good list yet
    h = last.hello;
    last.list_st = LINK_E_TIMEOUT;
    CHECK(rom_list_needed(&last, &h));
    last.list_st = LINK_OK;
    last.hello_st = LINK_E_TIMEOUT;
    CHECK(rom_list_needed(&last, &h));
    last.hello_st = LINK_OK;
    last.powered = false;
    CHECK(rom_list_needed(&last, &h));
}

static void test_poll_path(void) {
    char p[96];
    CHECK(rom_poll_path(p, sizeof p, 7, 3, 0x0a1b2c3du, NULL) > 0);
    CHECK_STR(p, "/api/device/poll?since=7&romAck=3&romBoot=0a1b2c3d");
    // the largest: still fits the 96 bytes rc_poll gives it; zero-padded, lowercase (the server's /^[0-9a-f]{8}$/)
    // (romAck: the largest job seq there is, rc_take_job's 0x7fffffff; 0xffffffff is ROM_ACK_NONE)
    int n = rom_poll_path(p, sizeof p, 4294967295u, 2147483647u, 0xABCDEF01u, NULL);
    CHECK_STR(p, "/api/device/poll?since=4294967295&romAck=2147483647&romBoot=abcdef01");
    CHECK(n == (int)strlen(p));
    // a run under way: neither romAck nor romBoot (the server sends no job meanwhile)
    n = rom_poll_path(p, sizeof p, 12, ROM_ACK_NONE, 0xABCDEF01u, NULL);
    CHECK_STR(p, "/api/device/poll?since=12");
    CHECK(n == (int)strlen(p));
    rom_poll_path(p, sizeof p, 0, 0, 0, NULL);
    CHECK_STR(p, "/api/device/poll?since=0&romAck=0&romBoot=00000000");
    CHECK(rom_poll_path(p, 20, 0, 0, 0, NULL) == -1);
}

// adapterFw: each reported adapter's version from its HELLO string; null where not known; the key left out when none is.
static void test_adapter_fw(void) {
    rom_board_t b;
    memset(&b, 0, sizeof b);
    adapter(&b.port[0], 0, 7340032, 1, 0);
    strcpy(b.port[0].hello.fw, "romserve 0.2.0+g1a2b3c4 Nov 29 2026");
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK(strstr(out, "{\"bus\":16,\"adapters\":[\"ok\"],\"adapterFw\":[\"0.2.0+g1a2b3c4\"],\"free\":7340032,") == out);

    // a 16-bit adapter on port B: its slot is the one reported
    memset(&b, 0, sizeof b);
    adapter(&b.port[1], 0, 100, 0, 0);
    strcpy(b.port[1].hello.fw, "romserve 0.2.0 Nov 29 2026");
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK(strstr(out, "\"adapters\":[\"ok\"],\"adapterFw\":[\"0.2.0\"],") != NULL);

    // a pair: one old (no version in its string), one new; the key follows the ports, null for the old one
    memset(&b, 0, sizeof b);
    adapter(&b.port[0], 1, 4000000, 0, 0);
    adapter(&b.port[1], 2, 5000000, 0, 0);
    strcpy(b.port[0].hello.fw, "romserve Nov 29 2026 12:00:00");
    strcpy(b.port[1].hello.fw, "romserve 0.2.0 Nov 29 2026");
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK(strstr(out, "\"adapters\":[\"ok\",\"ok\"],\"adapterFw\":[null,\"0.2.0\"],") != NULL);

    // none known (old adapters, nothing answered, the Amiga off): no key, the report as before
    strcpy(b.port[1].hello.fw, "romserve Nov 29 2026 12:00:00");
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK(strstr(out, "adapterFw") == NULL);
    memset(&b, 0, sizeof b);
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK(strstr(out, "adapterFw") == NULL);
    // an unpowered port keeps no version from its last answer
    adapter(&b.port[0], 1, 1, 0, 0);
    adapter(&b.port[1], 2, 1, 0, 0);
    strcpy(b.port[0].hello.fw, "romserve 0.2.0 x");
    strcpy(b.port[1].hello.fw, "romserve 0.2.0 x");
    b.port[1].powered = false;
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK(strstr(out, "\"adapterFw\":[\"0.2.0\",null]") != NULL);
}

// romnet's switch in the `rom` object: left out until the host fills it, then on/port/ack/live.
static void test_net_state(void) {
    rom_board_t b;
    memset(&b, 0, sizeof b);
    adapter(&b.port[0], 0, 0, -1, -1);
    rom_report_json(out, sizeof out, &b, 0, NULL);
    CHECK(strstr(out, "\"net\"") == NULL);
    b.net = (rom_net_state_t){.known = true, .on = true, .live = true, .port = 0, .ack = 7};
    rom_report_json(out, sizeof out, &b, 3, NULL);
    CHECK(strstr(out, "\"images\":[],\"net\":{\"on\":true,\"port\":\"A\",\"ack\":7,\"live\":true},\"jobAck\":3,") != NULL);
    b.net.on = false; b.net.live = false; b.net.ack = 0;
    rom_report_json(out, sizeof out, &b, 3, NULL);
    CHECK(strstr(out, "\"net\":{\"on\":false,\"port\":\"A\",\"ack\":0,\"live\":false}") != NULL);
}

// The diag object (Board settings' ROM link details): its shape, a port not fitted, and the worst case's size.
static void test_diag(void) {
    rom_diag_t d;
    memset(&d, 0, sizeof d);
    d.port[0] = (rom_diag_port_t){.fitted = true, .powered = true, .have_hello = true, .hello_st = 0, .list_st = 0,
                                  .miss = 0, .sck_hz = 4000000, .reads = 12345, .late = 2, .switches = 3};
    int n = rom_diag_json(out, sizeof out, &d);
    CHECK(n == (int)strlen(out));
    CHECK_STR(out, "{\"ports\":[{\"fit\":true,\"pw\":true,\"hello\":0,\"list\":0,\"miss\":0,\"sck\":4000000,\"fb\":false,"
                   "\"reads\":12345,\"late\":2,\"sw\":3},{\"fit\":false}]}");
    d.port[0] = (rom_diag_port_t){.fitted = true, .powered = true, .hello_st = 101, .list_st = 101, .miss = 2,
                                  .sck_hz = 1000000, .fell_back = true};
    d.net = (rom_diag_net_t){.known = true, .on = true, .open = false, .port = 0, .polls = 9, .ups = 1, .downs = 2,
                             .dropped = 3, .refused = 4, .errors = 5, .nat_out = 6, .nat_in = 7, .nat_drops = 8, .live = 1};
    rom_diag_json(out, sizeof out, &d);
    CHECK_STR(out, "{\"ports\":[{\"fit\":true,\"pw\":true,\"hello\":101,\"list\":101,\"miss\":2,\"sck\":1000000,\"fb\":true},"
                   "{\"fit\":false}],\"rn\":{\"on\":true,\"open\":false,\"port\":\"A\",\"polls\":9,\"up\":1,\"down\":2,"
                   "\"drop\":3,\"refused\":4,\"err\":5,\"natOut\":6,\"natIn\":7,\"natDrop\":8,\"live\":1}}");
    // the worst case: both ports fitted, every number at its widest
    for (int p = 0; p < LINK_PORTS; p++)
        d.port[p] = (rom_diag_port_t){.fitted = true, .powered = true, .have_hello = true, .fell_back = true,
                                      .hello_st = -2147483647 - 1, .list_st = -2147483647 - 1, .miss = 255,
                                      .sck_hz = 4294967295u, .reads = 4294967295u, .late = 4294967295u,
                                      .switches = 4294967295u};
    d.net = (rom_diag_net_t){.known = true, .on = true, .open = true, .port = 1, .polls = 4294967295u,
                             .ups = 4294967295u, .downs = 4294967295u, .dropped = 4294967295u, .refused = 4294967295u,
                             .errors = 4294967295u, .nat_out = 4294967295u, .nat_in = 4294967295u,
                             .nat_drops = 4294967295u, .live = -2147483647 - 1};
    n = rom_diag_json(out, sizeof out, &d);
    printf("  diag worst case: %d bytes\n", n);
    CHECK(n > 0 && n < ROM_DIAG_JSON_MAX);
    CHECK(rom_diag_json(out, n, &d) == -1);
    CHECK(rom_diag_json(out, n + 1, &d) == n);
}

// The OLED ROM page's names: the adapter's table, short.
static void test_kick_short(void) {
    char s[24];
    link_image_t m;
    memset(&m, 0, sizeof m);
    m.kick = true; m.size = K512;
    m.ver = 40; m.rev = 68;  CHECK_STR(rom_kick_short(&m, s, sizeof s), "3.1 (40.068)");
    m.ver = 34; m.rev = 5;   CHECK_STR(rom_kick_short(&m, s, sizeof s), "1.3 (34.005)");
    m.ver = 37; m.rev = 350; CHECK_STR(rom_kick_short(&m, s, sizeof s), "2.05 (37.350)");
    m.ver = 47; m.rev = 111; CHECK_STR(rom_kick_short(&m, s, sizeof s), "3.2.2 (47.111)");
    m.ver = 41; m.rev = 12;  CHECK_STR(rom_kick_short(&m, s, sizeof s), "KS 41.012");
    m.kick = false; m.size = K256;
    CHECK_STR(rom_kick_short(&m, s, sizeof s), "ROM 256K");
    m.kick = true; m.ver = 47; m.rev = 115;
    CHECK(strlen(rom_kick_short(&m, s, sizeof s)) <= 16);   // the longest: "3.2.3 (47.115)" -- the OLED's 16
    m.ver = 65535; m.rev = 65535;
    CHECK(strlen(rom_kick_short(&m, s, sizeof s)) <= 16);   // "KS 65535.65535"
}

int main(void) {
    test_poll_path();
    test_list_needed();
    test_16bit_board();
    test_16bit_on_port_b();
    test_once_image();
    test_empty_board();
    test_pair_matching();
    test_pair_mismatch();
    test_unpowered();
    test_absent();
    test_errors();
    test_odd_sizes_left_out();
    test_job_result();
    test_adapter_fw();
    test_full_board_fits_and_overflow();
    test_job_go();
    test_net_state();
    test_diag();
    test_kick_short();
    if (failures) { printf("%d failure(s)\n", failures); return 1; }
    printf("all passed\n");
    return 0;
}
