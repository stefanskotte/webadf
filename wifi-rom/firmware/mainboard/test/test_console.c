// Host tests for rom_console.c's arrange and read commands against a fake link (the test defines link_*).
// Run: make -C wifi-rom/firmware/mainboard/test
#include "romnet_proto.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "adapter_link.h"
#include "crc32.h"
#include "menu_config.h"
#include "rom_console.h"
#include "link_test.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
#define CHECK_HAS(out, want) do { if (!strstr((out), (want))) { \
    printf("  FAIL %s:%d: output lacks \"%s\":\n%s", __FILE__, __LINE__, (want), (out)); failures++; } } while (0)

// ---- the fake link: one adapter per port with a list and the bytes behind each image

#define NIMG 3
#define SZ 4096u
static link_list_t L[LINK_PORTS];
static uint8_t bytes[NIMG][SZ];
static int arranges, arr_n, reads;
static link_ref_t arr_order[LINK_MAX_IMAGES], arr_def;
static bool arr_has_def;
static int corrupt_at = -1;   // a READ answer with one byte flipped at this payload offset

bool link_lock(uint32_t ms) { (void)ms; return true; }
void link_unlock(void) {}
bool link_powered(int port) { (void)port; return true; }
const char *link_status_str(link_status_t s) { return s == LINK_OK ? "ok" : s == LINK_E_ARGS ? "bad arguments" : "error"; }
static uint8_t hello_proto;
// An adapter before the fix of bench c71534f7: an UP held for a POLL makes every other command BUSY; a NET POLL takes it
static bool held_up;
static int net_polls;
link_status_t link_hello(int port, link_hello_t *h) {
    (void)port; memset(h, 0, sizeof *h);
    if (held_up) return LINK_E_BUSY;
    h->proto = hello_proto; return LINK_OK;
}

// LINKTEST as the adapter answers it (link_test.h), enough for the console: a sink that takes everything in order, a
// source, STATS. And the SCK the console asks for.
static uint32_t lt_expected, lt_bytes, sck_set[8], sck_n;
static int lt_calls;
static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> 8 * i); }
link_status_t link_call_ms(int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got, uint32_t ms) {
    (void)port; (void)ms; (void)max;
    lt_calls++;
    *got = 0;
    if (n >= 2 && req[0] == RN_LINK_CMD && req[1] == RN_LINK_STATS) {   // the whole answer, as adapter link.c builds it
        uint8_t a[84 + 2 * RN_INFO_MAX + 4 + 8];
        memset(a, 0, sizeof a);
        wr32(a + 4, 2);                               // sessions
        wr32(a + 84 + 2 * RN_INFO_MAX + 4, 7);        // ref_badsum
        wr32(a + 84 + 2 * RN_INFO_MAX + 8, 9);        // ref_aborted
        size_t k = sizeof a < max ? sizeof a : max;   // (the link clips an answer to the caller's buffer)
        memcpy(out, a, k);
        *got = k;
        return LINK_OK;
    }
    if (n >= 2 && req[0] == RN_LINK_CMD) { net_polls++; held_up = false; memset(out, 0, 4); *got = 4; return LINK_OK; }
    if (n < 2 || req[0] != 0x18) return LINK_E_UNKNOWN;
    if (req[1] == 0) { lt_expected = lt_bytes = 0; return LINK_OK; }
    if (req[1] == 1) {
        uint32_t len = req[6] | req[7] << 8;
        lt_expected++;
        lt_bytes += len;
        out[0] = 0; wr32(out + 1, lt_expected); wr32(out + 5, lt_bytes); *got = 9;
        return LINK_OK;
    }
    if (req[1] == 2) {
        uint32_t seq = rd32(req + 2), len = req[6] | req[7] << 8;
        memcpy(out, req + 2, 6);
        for (uint32_t i = 0; i < len; i++) out[6 + i] = lt_byte(seq, i);
        wr32(out + 6 + len, crc32_update(0, out, 6 + len));
        *got = 10 + len;
        return LINK_OK;
    }
    memset(out, 0, 24); wr32(out, lt_expected); wr32(out + 4, lt_bytes); *got = 24;
    return LINK_OK;
}
// The router (romnet_router.c is the board's lwIP glue): its switch, as the console sets it.
#include "romnet_router.h"
#include "net_setting.h"
static bool router_on;
void romnet_router_set(bool on) { router_on = on; }
bool romnet_router_on(void) { return router_on; }
bool romnet_router_up(void *ctx, const uint8_t *d, size_t n) { (void)ctx; (void)d; (void)n; return true; }
size_t romnet_router_down(void *ctx, uint8_t *d) { (void)ctx; (void)d; return 0; }
void romnet_router_driver_seen(void) {}
void romnet_router_stats(romnet_router_stats_t *st) { memset(st, 0, sizeof *st); st->live = 3; }
void romnet_router_counts(uint32_t *o, uint32_t *i, uint32_t *d, int *live) { *o = 1; *i = 2; *d = 0; *live = 3; }
uint32_t link_set_sck(int port, uint32_t hz) { (void)port; if (sck_n < 8) sck_set[sck_n++] = hz; return hz; }
link_status_t link_hello_ms(int port, link_hello_t *h, uint32_t ms) { (void)ms; return link_hello(port, h); }
link_status_t link_list(int port, link_list_t *l) { *l = L[port]; return LINK_OK; }
link_status_t link_list_ms(int port, link_list_t *l, uint32_t ms) { (void)ms; return link_list(port, l); }
link_status_t link_select(int port, int i) { (void)port; (void)i; return LINK_OK; }
link_status_t link_role(int port, int r) { (void)port; (void)r; return LINK_OK; }
link_status_t link_delete(int port, int i) { (void)port; (void)i; return LINK_OK; }
link_status_t link_restart(int port, int i) { (void)port; (void)i; return LINK_OK; }
// The adapter's log: the pieces LOG answers with, in turn (then empty). before[]: what it held before the RESTART.
static const char *log_piece[8];
static int log_at, log_n;
static int netspikes, netspike_kb, netspike_port;
static link_status_t netspike_status;
link_status_t link_log(int port, char *b, size_t max, size_t *got) {
    (void)port;
    const char *t = log_at < log_n ? log_piece[log_at++] : "";
    size_t n = strlen(t) < max - 1 ? strlen(t) : max - 1;
    memcpy(b, t, n);
    b[n] = 0;
    *got = n;
    return LINK_OK;
}
link_status_t link_netspike(int port, int kb) {
    netspikes++;
    netspike_kb = kb;
    netspike_port = port;
    return netspike_status;
}
void link_amiga_reset(uint32_t ms) { (void)ms; }
bool link_amiga_in_reset(void) { return false; }

link_status_t link_arrange(int port, const link_ref_t *order, int n, const link_ref_t *def) {
    (void)port;
    arranges++;
    arr_n = n;
    memcpy(arr_order, order, sizeof *order * (size_t)n);
    arr_has_def = def != NULL;
    if (def) arr_def = *def;
    return LINK_OK;
}

link_status_t link_read(int port, link_ref_t img, uint32_t pos, uint8_t *buf, uint16_t len) {
    reads++;
    for (int i = 0; i < L[port].count; i++) {
        if (L[port].img[i].crc32 != img.crc || L[port].img[i].size != img.size) continue;
        if (len == 0 || len > LINK_READ_MAX || pos + len > img.size) return LINK_E_ARGS;
        memcpy(buf, bytes[i] + pos, len);
        if (corrupt_at >= 0 && (uint32_t)corrupt_at >= pos && (uint32_t)corrupt_at < pos + len) buf[corrupt_at - pos] ^= 1;
        return LINK_OK;
    }
    return LINK_E_ARGS;
}

static uint8_t menu_blob[LINK_MENU_BLOB_MAX];
static uint16_t menu_len;
static link_status_t menu_status;
link_status_t link_menu_set(int port, const uint8_t *b, uint16_t len) { (void)port; (void)b; (void)len; return LINK_OK; }
link_status_t link_menu_get(int port, uint8_t *buf, uint16_t cap, uint16_t *len) {
    (void)port;
    *len = 0;
    if (menu_status) return menu_status;
    if (menu_len > cap) return LINK_E_PROTOCOL;
    memcpy(buf, menu_blob, menu_len);
    *len = menu_len;
    return LINK_OK;
}

static void setup(void) {
    hello_proto = 8;
    lt_calls = 0;
    sck_n = 0;
    log_at = log_n = netspikes = netspike_kb = 0;
    netspike_port = -1;
    netspike_status = LINK_OK;
    menu_len = 0;
    menu_status = LINK_OK;
    memset(L, 0, sizeof L);
    arranges = arr_n = reads = 0;
    arr_has_def = false;
    corrupt_at = -1;
    L[0].count = NIMG;
    for (int i = 0; i < NIMG; i++) {
        for (uint32_t k = 0; k < SZ; k++) bytes[i][k] = (uint8_t)(k * 7 + i * 31);
        L[0].img[i] = (link_image_t){.offset = 0x100000u + 0x2000u * (uint32_t)i, .size = SZ,
                                     .crc32 = crc32_update(0, bytes[i], SZ), .servable = true};
    }
}

// Runs one console line, its output captured into out.
static char out[8192];
static void run(const char *line) {
    fflush(stdout);
    FILE *f = tmpfile();
    int saved = dup(fileno(stdout));
    dup2(fileno(f), fileno(stdout));
    CHECK(rom_console_line(line));
    fflush(stdout);
    dup2(saved, fileno(stdout));
    close(saved);
    rewind(f);
    size_t n = fread(out, 1, sizeof out - 1, f);
    out[n] = 0;
    fclose(f);
}

static void test_arrange(void) {
    setup();
    run("rom arrange 2 0 1 --default 1");
    CHECK(arranges == 1 && arr_n == 3);
    CHECK(arr_order[0].crc == L[0].img[2].crc32 && arr_order[1].crc == L[0].img[0].crc32 &&
          arr_order[2].crc == L[0].img[1].crc32);
    CHECK(arr_order[0].size == SZ);
    CHECK(arr_has_def && arr_def.crc == L[0].img[1].crc32);
    CHECK_HAS(out, "rom A: menu order 2 0 1, default 1");

    setup();
    run("rom b arrange 1");   // port B has no images
    CHECK(arranges == 0);
    CHECK_HAS(out, "no image 1");

    setup();
    run("rom arrange 1 2");   // no default: the default stays
    CHECK(arranges == 1 && arr_n == 2 && !arr_has_def);
    CHECK_HAS(out, "menu order 1 2");

    setup();
    run("rom arrange 1 1");   // an index named twice
    CHECK(arranges == 0);
    CHECK_HAS(out, "named twice");

    setup();
    run("rom arrange 0 --default 7");
    CHECK(arranges == 0);
    CHECK_HAS(out, "no image 7");

    setup();
    run("rom arrange 0 x");
    CHECK(arranges == 0);
    CHECK_HAS(out, "rom [a|b] arrange");   // the usage line

    setup();
    run("rom arrange --default 0");   // the order cleared (store order), a new default
    CHECK(arranges == 1 && arr_n == 0 && arr_has_def && arr_def.crc == L[0].img[0].crc32);
}

static void test_read(void) {
    setup();
    run("rom read 1");
    CHECK(reads == (int)(SZ / LINK_READ_MAX));
    CHECK_HAS(out, "rom A: image 1: 4 KB (4096 bytes) read, crc32");
    CHECK_HAS(out, "matches");

    setup();
    corrupt_at = 1000;
    run("rom read 1");
    CHECK_HAS(out, "MISMATCH");

    setup();
    run("rom read 3");
    CHECK(reads == 0);
    CHECK_HAS(out, "no image 3");
}

static void test_menu_get(void) {
    setup();
    run("rom menu-get");
    CHECK_HAS(out, "no menu settings stored");

    menu_config_t m;
    menu_config_defaults(&m);
    snprintf(m.title, sizeof m.title, "My Amiga");
    m.countdown = 20;
    m.trigger = MENU_TRIGGER_EITHER;
    m.n = 1;
    m.item[0] = (menu_item_t){.crc = 0xdeadbeef, .size = 524288, .flags = MENU_FLAG_HIDDEN};
    snprintf(m.item[0].name, sizeof m.item[0].name, "Kickstart 3.2");
    snprintf(m.item[0].note, sizeof m.item[0].note, "A1200");
    menu_len = (uint16_t)menu_config_build(&m, menu_blob, sizeof menu_blob);
    CHECK(menu_len > 0);
    run("rom b menu-get");
    CHECK_HAS(out, "rom B: menu settings");
    CHECK_HAS(out, "title \"My Amiga\", countdown on, start-up trigger right mouse button or Help, 1 item(s)");
    CHECK_HAS(out, "countdown 20 s");
    CHECK_HAS(out, "crc32 deadbeef  512 KB  hidden  \"Kickstart 3.2\"  \"A1200\"");
    CHECK_HAS(out, "look: list layout, notes on, key hints on, colours $AAA $000 $FFF $68B (the default)");

    // a look (WMN4)
    m.look.layout = MENU_LAYOUT_ICONS;
    menu_look_set_shows(&m.look, MENU_SHOW_HINTS);
    static const uint16_t wb13[4] = {0x005a, 0x0fff, 0x0002, 0x0f80};
    for (int i = 0; i < 4; i++) menu_look_set_colour(&m.look, i, wb13[i]);
    menu_len = (uint16_t)menu_config_build(&m, menu_blob, sizeof menu_blob);
    CHECK(menu_len > 0 && menu_blob[3] == '4');
    run("rom menu-get");
    CHECK_HAS(out, "look: icon layout, notes off, key hints on, colours $05A $FFF $002 $F80\n");
    menu_len = (uint16_t)menu_config_build(&m, menu_blob, sizeof menu_blob);

    menu_blob[10] ^= 0xff;   // damaged
    run("rom menu-get");
    CHECK_HAS(out, "don't parse");

    menu_status = LINK_E_UNKNOWN;
    run("rom menu-get");
    CHECK_HAS(out, "rom A: error");
}

static void test_netspike(void) {
    setup();
    // what the log held before (an earlier run's last line among it) is read away; the run's lines come split
    log_piece[0] = "netspike  done: 64 KB each way, no errors; late 0, 1 reads, 0 stray\nswitch    restarted entry 0\n";
    log_piece[1] = "";
    log_piece[2] = "switch    trap: restarting into romnet's transport spike (64 KB each way)\nnetspike  running, 6";
    log_piece[3] = "4 KB each way (entry seen at word 3f000)\nnetspike  send: 32768 of 32768 words in 208000 us\nnetspike  rec";
    log_piece[4] = "eive: 32768 words (32 chunks) in 161000 us: PASS\nnetspike  done: 64 KB each way, no errors; late 0\n";
    log_piece[5] = "netspike  done: NOT THIS ONE\n";
    log_n = 6;
    run("rom netspike");
    CHECK(netspikes == 1 && netspike_kb == 64 && netspike_port == 0);
    CHECK_HAS(out, "rom A: netspike: 64 KB each way");
    CHECK_HAS(out, "rom A| switch    trap: restarting into romnet's transport spike (64 KB each way)");
    CHECK_HAS(out, "rom A| netspike  running, 64 KB each way (entry seen at word 3f000)");
    CHECK_HAS(out, "rom A| netspike  receive: 32768 words (32 chunks) in 161000 us: PASS");
    CHECK_HAS(out, "rom A| netspike  done: 64 KB each way, no errors; late 0");
    CHECK(!strstr(out, "1 reads") && !strstr(out, "NOT THIS ONE") && !strstr(out, "restarted entry"));
    CHECK(log_at == 5);   // stopped at its done line

    setup();
    run("rom b netspike 128");
    CHECK(netspikes == 1 && netspike_kb == 128 && netspike_port == 1);
    CHECK_HAS(out, "no result in 15 s");   // (the fake's log never says done)

    setup();
    run("rom netspike 512");
    CHECK(netspikes == 1 && netspike_kb == 512);
    static const char *const bad[] = {"rom netspike 0", "rom netspike 513", "rom netspike x", "rom netspike 64x",
                                      "rom netspike 64 1", "rom netspike -4"};
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        setup();
        run(bad[i]);
        CHECK(netspikes == 0);
        CHECK_HAS(out, "usage: rom [a|b] netspike [kb]");
    }

    setup();
    netspike_status = LINK_E_ARGS;   // a 32-bit pair, or an adapter without the spike
    run("rom netspike");
    CHECK(netspikes == 1);
    CHECK_HAS(out, "rom A: bad arguments");
    CHECK(!strstr(out, "each way"));

    setup();
    run("rom help");
    CHECK_HAS(out, "rom [a|b] netspike [kb]");
}

static void test_linkspeed(void) {
    setup();
    run("rom linkspeed");
    CHECK_HAS(out, "rom A: linkspeed: 256 KB each way at SCK 4000 kHz");
    CHECK_HAS(out, "rom A: linkspeed to the adapter: ok, 262144 bytes in 256 frames");
    CHECK_HAS(out, "rom A: linkspeed from the adapter: ok, 262144 bytes in 452 frames");
    CHECK(sck_n == 2 && sck_set[0] == 4000000u && sck_set[1] == 0);   // then back to the port's own clock
    setup();
    run("rom b linkspeed 16 12");
    CHECK_HAS(out, "rom B: linkspeed: 16 KB each way at SCK 12000 kHz");
    CHECK_HAS(out, "16384 bytes in 16 frames");
    static const char *const bad[] = {"rom linkspeed 0", "rom linkspeed 4097", "rom linkspeed 64 0", "rom linkspeed 64 17",
                                      "rom linkspeed x", "rom linkspeed 64 8 1"};
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        setup();
        run(bad[i]);
        CHECK(lt_calls == 0 && sck_n == 0);
        CHECK_HAS(out, "usage: rom [a|b] linkspeed");
    }
    setup();
    hello_proto = 7;   // an adapter without LINKTEST: nothing sent, the clock untouched
    run("rom linkspeed");
    CHECK(lt_calls == 0 && sck_n == 0);
    CHECK_HAS(out, "has no LINKTEST (link protocol 7, needs 8)");
}

static void test_netecho(void) {
    setup();
    hello_proto = 9;
    run("rom netecho on");
    CHECK_HAS(out, "rom A: netecho on");
    CHECK(rom_console_busy());
    run("rom netecho stats");
    CHECK_HAS(out, "rom A: netecho on: 0 polls");
    lt_calls = 0;
    rom_console_idle();
    CHECK(lt_calls == 1);   // one NET POLL per turn while on
    run("rom netecho off");
    CHECK(!rom_console_busy());
    lt_calls = 0;
    for (int i = 0; i < 5; i++) rom_console_idle();
    CHECK(lt_calls == 0);   // off: no more polls
    hello_proto = 8;
    run("rom b netecho on");
    CHECK_HAS(out, "has no NET (link protocol 8, needs 9)");
    CHECK(!rom_console_busy());
    run("rom netecho maybe");
    CHECK_HAS(out, "usage: rom [a|b] netecho on|off|stats");
}

// rom xfer stats: the adapter's whole STATS answer (164 bytes) is read, so its last two refusals are shown (it was read
// into 160 bytes: clipped, they always read 0).
static void test_xfer_stats(void) {
    setup();
    hello_proto = 9;
    run("rom xfer stats");
    CHECK_HAS(out, "rom A: sessions: 2");
    CHECK_HAS(out, "7 the Amiga's check, 9 read when its session ended without a LOCK");
}

static void test_net(void) {
    setup();
    hello_proto = 9;
    run("rom net on");
    CHECK_HAS(out, "rom A: net on: the Amiga is 10.42.0.2");
    CHECK(router_on && rom_console_busy());
    run("rom net stats");
    CHECK_HAS(out, "rom A: net on: link 0 up");
    CHECK_HAS(out, "3 live");
    run("rom netecho on");   // the echo instead: the router off
    CHECK(!router_on && rom_console_busy());
    run("rom net on");
    run("rom net off");
    CHECK(!router_on && !rom_console_busy());
    hello_proto = 8;
    run("rom net on");
    CHECK_HAS(out, "has no NET (link protocol 8, needs 9)");
    CHECK(!router_on);
    run("rom net bridge");
    CHECK_HAS(out, "usage: rom [a|b] net on|off|stats");
    run("rom netspike 0");   // (netspike, netecho and net stay apart)
    CHECK_HAS(out, "usage: rom [a|b] netspike");
}

// `rom net on` kept across restarts, and an adapter BUSY with an UP no POLL takes (bench c71534f7) drained first
static void test_net_saved(void) {
    setup();
    hello_proto = 9;
    held_up = true; net_polls = 0;
    run("rom net on");
    CHECK_HAS(out, "rom A: net on: the Amiga is 10.42.0.2");
    CHECK(router_on && net_polls >= 1);
    int port = -1;
    CHECK(net_setting_on(&port) && port == 0);
    // a restart: the router off, the adapter BUSY again; the console's idle pass turns it on by itself
    run("rom net off");
    CHECK(!router_on && !net_setting_on(&port));
    net_setting_want(true, 0);
    held_up = true;
    rom_console_idle();
    CHECK(router_on && rom_console_busy());
    run("rom net off");
}

// The web app's romnet switch (net_setting.h, 2026-12-02): a seq other than the ack applies; the console's word keeps the
// seq; seq 0 resets the ack only; the record reads the first format as seq 0; and the console's pump follows it.
static void test_net_web(void) {
    setup();
    net_setting_host_reset();
    int port = -1;
    CHECK(!net_setting_on(&port) && net_setting_ack() == 0);
    CHECK(!net_setting_web(0, true, -1));                       // never chosen, nothing held: nothing to do
    CHECK(net_setting_web(3, true, -1));                        // saved as on
    CHECK(net_setting_on(&port) && port == 0 && net_setting_ack() == 3);
    CHECK(!net_setting_web(3, false, -1));                      // the same seq again: handled (the console's word stands)
    net_setting_want(false, 0);                             // `rom net off`
    CHECK(!net_setting_on(&port) && net_setting_ack() == 3);
    CHECK(!net_setting_web(3, true, -1));                       // ... and is not overridden by the same body
    CHECK(net_setting_web(4, true, -1) && net_setting_on(&port));   // the web app saves again
    net_setting_want(true, 1);                              // `rom b net on`: the port is the console's
    CHECK(net_setting_web(5, false, -1) && !net_setting_on(&port) && port == 1);
    CHECK(net_setting_web(6, true, -1) && net_setting_on(&port) && port == 1);   // on again keeps port B
    CHECK(net_setting_web(0, false, -1) && net_setting_on(&port) && net_setting_ack() == 0);   // re-paired: ack reset only
    CHECK(net_setting_web(9, true, 0) && net_setting_on(&port) && port == 0);   // the web app names port A
    CHECK(net_setting_web(10, true, 1) && net_setting_on(&port) && port == 1);  // ... and B
    CHECK(net_setting_web(0, false, 0) && net_setting_on(&port) && port == 1);  // seq 0 names nothing: port kept too
    net_setting_want(true, 0);                                                    // `rom a net on`: the console's port
    CHECK(net_setting_ack() == 0 && net_setting_on(&port) && port == 0);
    // the record: the first format ("RNET", no seq) reads as seq 0; a torn seq refuses the record
    uint8_t r[NET_SETTING_BYTES];
    memset(r, 0xFF, sizeof r);
    r[0] = 'R'; r[1] = 'N'; r[2] = 'E'; r[3] = 'T'; r[4] = 1; r[5] = 1; r[6] = (uint8_t)~1; r[7] = (uint8_t)~1;
    bool on = false; uint32_t seq = 9; port = -1;
    CHECK(net_setting_decode(r, &on, &port, &seq) && on && port == 1 && seq == 0);
    net_setting_encode(true, 0, 0x12345678u, r);
    CHECK(net_setting_decode(r, &on, &port, &seq) && on && port == 0 && seq == 0x12345678u);
    r[11] ^= 1;
    CHECK(!net_setting_decode(r, &on, &port, &seq));
    // the console's pump: on by the web app's word, off by it (not netecho, which is the bench's)
    net_setting_host_reset();
    hello_proto = 9;
    CHECK(net_setting_web(7, true, -1));
    rom_console_idle();
    CHECK(router_on && rom_console_busy());
    CHECK(net_setting_web(8, false, -1));
    rom_console_idle();   // ("rom A: net off (the web app's setting)" on the console)
    CHECK(!router_on && !rom_console_busy());
    // another port from the web app: off on A, then on again on B
    CHECK(net_setting_web(11, true, 0));
    rom_console_idle();
    CHECK(router_on && rom_console_busy());
    CHECK(net_setting_web(12, true, 1));
    rom_console_idle();
    CHECK(!router_on && !rom_console_busy());
    rom_console_idle();
    CHECK(router_on && rom_console_busy());
    CHECK(net_setting_web(13, false, -1));
    rom_console_idle();
    CHECK(!router_on && !rom_console_busy());
    run("rom netecho on");
    rom_console_idle();
    CHECK(rom_console_busy());   // netecho is left alone
    run("rom netecho off");
    // the status's diag: the pump's counters and the router's NAT
    rom_diag_net_t d;
    rom_console_net_diag(NULL, &d);
    CHECK(d.known && !d.on && d.live == 3);
}

int main(void) {
    test_arrange();
    test_read();
    test_menu_get();
    test_netspike();
    test_linkspeed();
    test_netecho();
    test_xfer_stats();
    test_net();
    test_net_saved();
    test_net_web();
    printf("%s (%d failures)\n", failures ? "FAIL" : "ok", failures);
    return failures != 0;
}
