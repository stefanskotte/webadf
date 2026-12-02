// Host tests for rom_host.c's runs (a job, the boot menu's fetch) as the poll loops drive them (net_main.c poll_loop,
// the combined board's rom_combo.c): started, stepped between polls, instead of the poll (a network step) and inside a
// held poll (the hold hook), the polls without romAck meanwhile, the result owed once at the end, the image buffer lent
// for the run's length and given back whichever way it ends -- a re-pairing (rom_host_cancel) too.
// Run: make -C wifi-rom/firmware/mainboard/test
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "adapter_fw.h"
#include "crc32.h"
#include "link_frames.h"
#include "rom_host.h"
#include "rom_jobs.h"
#include "rom_xfer.h"
#include "sha256.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

uint32_t s_clock = 1000;

// --- what rom_host.c links against, stood in ---
const uint8_t adapter_fw[4] = {1, 2, 3, 4};
const uint32_t adapter_fw_len = 4;
const uint8_t adapter_fw_sha256[32] = {0};
const char adapter_fw_version[] = "0.2.2+gtest";
void wf_logf(int level, const char *fmt, ...) { (void)level; (void)fmt; }
bool tls_release_if_unreusable(void) { return false; }
bool rom_xfer_reconnect_due(void) { return false; }
const char *rom_xfer_up_key(void) { return NULL; }
void rom_xfer_tick(void) {}
bool rom_xfer_has_work(void) { return false; }
bool rom_xfer_step(void) { return false; }
const rom_poll_xfer_t *rom_xfer_poll(void) { return NULL; }
void rom_xfer_body_take(char *body) { (void)body; }
// romnet's switch and router (net_setting.c, romnet_router.c): off, nothing from the web app
bool net_setting_on(int *port) { if (port) *port = 0; return false; }
uint32_t net_setting_ack(void) { return 0; }
bool net_setting_web(uint32_t seq, bool on, int port) { (void)seq; (void)on; (void)port; return false; }
bool romnet_router_on(void) { return false; }
void rc_take_job(char *body, rc_job_t *job) { (void)body; memset(job, 0, sizeof *job); }
rc_result_t rc_get_rom_part(rom_client_t *c, const char *token, const char *sha256, uint32_t crc, uint32_t size,
                            uint32_t offset, uint32_t length, uint8_t *buf, uint32_t cap, uint32_t *got,
                            char sha_out[65]) { return RC_RETRY; }
rc_result_t rc_put_rom(rom_client_t *c, const char *token, const uint8_t *wrom, uint32_t len) { return RC_RETRY; }
rc_result_t rc_put_rom_part(rom_client_t *c, const char *token, const uint8_t *part, uint32_t off, uint32_t len,
                            uint32_t total, const char *sha_hex) { return RC_RETRY; }
rc_result_t rc_get_library(rom_client_t *c, const char *token, uint32_t offset, uint32_t limit, const char **body) {
    return RC_RETRY;
}

// --- one adapter on port A (a 16-bit board), current firmware, taking frames as link.c does ---
typedef struct { uint32_t crc, size; uint8_t *bytes; } img_t;
static img_t s_imgs[LINK_MAX_IMAGES];
static int s_count;
static uint8_t s_phase;            // the banner / the menu: store commands BUSY until s_phase_until
static bool s_want_page;           // the menu's ROM: folder wants a page (HELLO's kind-2 want, proto 5)
static uint32_t s_want_offset;
static int s_pages_more;           // after a page is taken: the menu wants the next one (offset + 20), this many times
static int s_lib_frames;           // LIB_PAGE frames that came
static uint32_t s_phase_until;
static int s_lock, s_seq, s_exchanges, s_in_hook_exchanges;
static uint8_t *s_up;
static uint32_t s_up_size, s_up_pos;
static bool s_up_open;
static int s_write_begins;   // WRITE_BEGINs that came (an add's or a Boot once's upload begun)
static int s_restarts;       // RESTARTs (the Amiga restarted)

bool link_lock(uint32_t ms) { (void)ms; s_lock++; return true; }
void link_unlock(void) { s_lock--; }
bool link_seq_begin(uint32_t ms) { (void)ms; s_seq++; return true; }
void link_seq_end(void) { s_seq--; }
bool link_powered(int port) { return port == 0; }
bool link_power_unsensed(int port) { (void)port; return false; }
static const link_board_t s_link_board = {.ports = 2, .reset_out = -1, .reset_in = -1, .hiz = {-1, -1, -1, -1, -1, -1}};
const link_board_t *link_get_board(void) { return &s_link_board; }
void link_clock_info(int port, uint32_t *sck_hz, bool *fell_back) { (void)port; *sck_hz = 0; *fell_back = false; }
static int s_hellos[LINK_PORTS];   // HELLOs asked per port
link_status_t link_hello_ms(int port, link_hello_t *h, uint32_t ms) {
    (void)ms;
    if (port >= 0 && port < LINK_PORTS) s_hellos[port]++;
    if (port) return LINK_E_UNPOWERED;
    s_exchanges++;
    s_clock += 1;   // (an exchange takes about a millisecond)
    if (s_phase && (int32_t)(s_clock - s_phase_until) >= 0) s_phase = 0;
    memset(h, 0, sizeof *h);
    h->proto = LINK_PROTO_STAGE;
    h->count = (uint8_t)s_count;
    if (s_want_page) { h->want_page = true; h->want_offset = s_want_offset; h->want_limit = 20; h->phase = 6; }
    h->phase = s_phase;
    h->free = 4u << 20;
    snprintf(h->fw, sizeof h->fw, "romserve %s Dec 2 2026", adapter_fw_version);
    h->fw_known = true;
    return LINK_OK;
}
link_status_t link_hello(int port, link_hello_t *h) { return link_hello_ms(port, h, LINK_WAIT_LONG); }
static int s_lists;   // LISTs asked
link_status_t link_list_ms(int port, link_list_t *l, uint32_t ms) {
    (void)ms;
    if (port) return LINK_E_UNPOWERED;
    s_lists++;
    s_exchanges++;
    s_clock += 1;
    memset(l, 0, sizeof *l);
    l->count = s_count;
    l->selected = l->current = -1;
    for (int i = 0; i < s_count; i++) { l->img[i].crc32 = s_imgs[i].crc; l->img[i].size = s_imgs[i].size; }
    return LINK_OK;
}
link_status_t link_list(int port, link_list_t *l) { return link_list_ms(port, l, LINK_WAIT_LONG); }
link_status_t link_lib_page(int port, uint32_t total, uint32_t offset, const link_lib_entry_t *e, int n) {
    return LINK_E_BUSY;
}
static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
link_status_t link_call_ms(int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got, uint32_t ms) {
    (void)ms;
    if (got) *got = 0;
    if (port) return LINK_E_UNPOWERED;
    s_exchanges++;
    s_clock += 1;
    if (s_phase && (int32_t)(s_clock - s_phase_until) >= 0) s_phase = 0;
    if (s_phase && (req[0] == 0x05 || req[0] == 0x10 || req[0] == 0x11 || req[0] == 0x12)) return LINK_E_BUSY;
    switch (req[0]) {
    case 0x0C:   // LIB_PAGE: taken while the menu waits for that offset (link.c), else BUSY
        s_lib_frames++;
        if (!s_want_page || le32(req + 5) != s_want_offset) return LINK_E_BUSY;
        s_want_page = false;
        if (s_pages_more > 0) { s_pages_more--; s_want_page = true; s_want_offset += 20; }   // the person pages on
        return LINK_OK;
    case 0x05:
        if (req[1] >= s_count) return LINK_E_ARGS;
        free(s_imgs[req[1]].bytes);
        memmove(&s_imgs[req[1]], &s_imgs[req[1] + 1], sizeof *s_imgs * (size_t)(s_count - req[1] - 1));
        s_count--;
        return LINK_OK;
    case 0x10:
        s_write_begins++;
        free(s_up);
        s_up_size = le32(req + 1);
        s_up = malloc(s_up_size);
        s_up_pos = 0;
        s_up_open = true;
        if (got) *got = 4;
        return LINK_OK;
    case 0x11:
        if (!s_up_open || le32(req + 1) != s_up_pos) return LINK_E_ORDER;
        memcpy(s_up + s_up_pos, req + 5, n - 5);
        s_up_pos += (uint32_t)(n - 5);
        return LINK_OK;
    case 0x12:
        if (!s_up_open || s_up_pos != s_up_size) return LINK_E_ORDER;
        s_up_open = false;
        s_imgs[s_count] = (img_t){crc32_update(0, s_up, s_up_size), s_up_size, s_up};
        s_up = NULL;
        if (max) out[0] = (uint8_t)s_count;
        if (got) *got = 1;
        s_count++;
        return LINK_OK;
    case 0x07:   // RESTART (a Boot once's end)
        s_restarts++;
        return LINK_OK;
    }
    return LINK_E_UNKNOWN;
}

#include "link_x_fake.h"

// --- the board's env: a server with one ROM, the image buffer counted out and back ---
static uint8_t s_wrom[WROM_HEADER + 524288];
static uint32_t s_wrom_len;
static char s_sha[65];
static int s_parts, s_taken, s_given, s_net_in_hook;
static bool s_in_hook, s_no_buffer;
static uint8_t s_buf[ROM_WROM_MAX];

static bool part(void *ctx, const char *sha256, link_ref_t ref, uint32_t off, uint32_t len, uint8_t *buf, uint32_t cap,
                 uint32_t *got, char sha_out[65]) {
    s_parts++;
    s_clock += 100;   // (a slice's request)
    if (s_in_hook) s_net_in_hook++;   // never: a held poll has the connection
    if (!sha256 || strcmp(sha256, s_sha) || off >= s_wrom_len) return false;
    uint32_t k = s_wrom_len - off < len ? s_wrom_len - off : len;
    if (k > cap) return false;
    memcpy(buf, s_wrom + off, k);
    *got = k;
    return true;
}
static bool upload(void *ctx, const uint8_t *w, uint32_t len) { return true; }
static int s_lib_gets, s_lib_in_hook;
static const char *library(void *ctx, uint32_t offset, uint8_t limit) {
    s_lib_gets++;
    if (s_in_hook) s_lib_in_hook++;   // never: a held poll has the connection
    s_clock += 50;
    return "{\"total\":22,\"items\":[{\"c\":\"1a2b3c4d\",\"s\":524288,\"n\":\"Kickstart\"}]}";
}
static uint32_t now(void *ctx) { return s_clock; }
static bool s_buffer_busy;   // an update or a quick boot store holds the stage for now (env->image_busy)
static bool image_busy(void *ctx) { return s_buffer_busy; }
static uint8_t *image(void *ctx, uint32_t *cap) {
    if (s_no_buffer || s_buffer_busy) return NULL;
    s_taken++;
    *cap = sizeof s_buf;
    return s_buf;
}
static void image_done(void *ctx) { s_given++; }

static void serve(void) {
    uint8_t *p = s_wrom + WROM_HEADER;
    for (uint32_t i = 0; i < 524288; i++) p[i] = (uint8_t)(i * 7 + (i >> 10));
    uint32_t crc = crc32_update(0, p, 524288);
    uint8_t h[16] = {'W', 'R', 'O', 'M', 1, 0, 0, 0, 0, 0, 8, 0};
    memcpy(s_wrom, h, 12);
    s_wrom[12] = (uint8_t)crc; s_wrom[13] = (uint8_t)(crc >> 8); s_wrom[14] = (uint8_t)(crc >> 16);
    s_wrom[15] = (uint8_t)(crc >> 24);
    s_wrom_len = sizeof s_wrom;
    sha256_t s;
    uint8_t d[32];
    sha256_init(&s);
    sha256_update(&s, p, 524288);
    sha256_final(&s, d);
    sha256_hex(d, s_sha);
}

// --- the board's rescue over SWD (rom_host.h env->rescue_*): a step machine of RSC_SLICES steps, every other one a
// 3 ms wait (a ROM call under way), each 12 ms of the clock (a slice of SWD); what was asked and when ---
#define RSC_SLICES 40
static int s_rsc_begins, s_rsc_steps, s_rsc_cancels, s_rsc_port = -1, s_rsc_hello0, s_rsc_hello_during;
static int s_rsc_steps_this_hook, s_rsc_max_steps_a_hook, s_rsc_steps_in_hook;
static bool s_rsc_on, s_rsc_auto, s_rsc_due;
static const char *s_rsc_answer;
static bool rsc_begin(void *ctx, int port, bool automatic, const char **err) {
    s_rsc_begins++;
    if (port != 0) { *err = "adapter not powered"; return false; }
    s_rsc_on = true;
    s_rsc_port = port;
    s_rsc_auto = automatic;
    s_rsc_steps = 0;
    s_rsc_hello0 = s_hellos[port];
    return true;
}
static bool rsc_step(void *ctx, const char **err, uint32_t *wait_ms) {
    CHECK(s_rsc_on);
    s_rsc_steps++;
    s_rsc_steps_this_hook++;
    if (s_in_hook) s_rsc_steps_in_hook++;
    s_clock += 12;
    s_rsc_hello_during += s_hellos[s_rsc_port] - s_rsc_hello0;   // nobody asked the held port meanwhile
    s_rsc_hello0 = s_hellos[s_rsc_port];
    rom_host_rescue_progress(s_rsc_steps * 100 / RSC_SLICES);   // (the board's machine says its progress as it goes)
    if (s_rsc_steps >= RSC_SLICES) { s_rsc_on = false; *err = s_rsc_answer; return true; }
    *wait_ms = s_rsc_steps % 2 ? 3 : 0;
    return false;
}
static void rsc_cancel(void *ctx) { s_rsc_cancels++; s_rsc_on = false; }
static bool rsc_due(void *ctx, int *port) {
    if (!s_rsc_due) return false;
    s_rsc_due = false;   // (once: the gate's rule)
    *port = 0;
    return true;
}

static rc_job_t s_job;
static void job(int seq, const char *kind, const char *args) {
    memset(&s_job, 0, sizeof s_job);
    s_job.seq = seq;
    snprintf(s_job.kind, sizeof s_job.kind, "%s", kind);
    snprintf(s_job.args, sizeof s_job.args, "%s", args);
}

// A held poll: the hook every ms until it ends the hold (or the server answers after 25 s). True when the hook ended it.
static int s_holds, s_hold_ends;
static bool held_poll(void) {
    s_holds++;
    rom_host_hold_begin();
    s_in_hook = true;
    bool ended = false;
    for (int ms = 0; ms < 25000; ms++) {
        int x0 = s_exchanges;
        s_rsc_steps_this_hook = 0;
        const bool end = rom_host_hold_hook();
        if (s_rsc_steps_this_hook > s_rsc_max_steps_a_hook) s_rsc_max_steps_a_hook = s_rsc_steps_this_hook;
        if (end) { ended = true; break; }
        if (s_exchanges - x0 > s_in_hook_exchanges) s_in_hook_exchanges = s_exchanges - x0;
        s_clock += 1;
    }
    s_in_hook = false;
    if (ended) s_hold_ends++;
    return ended;
}

// The main board's poll loop, its ROM side (net_main.c poll_loop), until the job's result is in and acked; how many polls
// carried no romAck meanwhile.
static int s_polls_without_ack, s_polls;
static void loop_until_result(int max_passes, bool *result) {
    *result = false;
    for (int pass = 0; pass < max_passes; pass++) {
        rom_host_between_polls();
        if (rom_host_take_result()) { *result = true; return; }
        bool owe = false;
        if (rom_host_instead_of_poll(&owe)) continue;
        uint32_t ack, boot;
        const rom_poll_xfer_t *x;
        rom_host_poll_params(&ack, &boot, &x);
        s_polls++;
        if (ack == ROM_ACK_NONE) s_polls_without_ack++;
        bool ended = held_poll();
        rom_host_hold_end(ended);
    }
}

static void init_host_steps(bool first_look_in_steps) {
    rom_host_env_t env;
    memset(&env, 0, sizeof env);
    env.part = part;
    env.upload = upload;
    env.library = library;
    env.now_ms = now;
    env.image = image;
    env.image_done = image_done;
    env.image_busy = image_busy;
    env.rescue_begin = rsc_begin;
    env.rescue_step = rsc_step;
    env.rescue_cancel = rsc_cancel;
    env.rescue_due = rsc_due;
    env.first_look_in_steps = first_look_in_steps;
    rom_host_init(&env);
    rom_host_boot_hello();
}
// Review 2026-12-02 item 18: the boot hello only says HELLO (no LIST: a slow adapter's look must not hold the Wi-Fi
// up); the first whole look comes with the first status -- waited for on the main board, as on master.
static void init_host(void) {
    const int lists = s_lists;
    init_host_steps(false);
    CHECK(s_lists == lists);                       // no look at boot
    CHECK(rom_host_status_json()[0] == '{');       // the first status takes it
    CHECK(s_lists == lists + 1);
}
// ... and in steps on the combined board: no `rom` object until the look is whole, which owes a status.
static void test_first_look_in_steps(void) {
    const int lists = s_lists;
    init_host_steps(true);
    CHECK(s_lists == lists);
    CHECK(rom_host_status_json()[0] == 0);         // nothing to say yet: left out of the status
    CHECK(s_lists == lists);                       // and no waiting for it there
    bool owe = false;
    for (int i = 0; i < 20 && rom_host_status_json()[0] == 0; i++) owe |= rom_host_sleep(10);
    CHECK(owe && rom_host_status_json()[0] == '{' && s_lists == lists + 1);
}

static void test_add_through_the_loop(void) {
    serve();
    char args[160];
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":16}", s_sha);
    uint32_t ack, boot;
    const rom_poll_xfer_t *x;
    rom_host_poll_params(&ack, &boot, &x);
    CHECK(ack == 0 && boot == 0x0a1b2c3du);
    job(5, "add", args);
    CHECK(rom_host_run_job(&s_job) && rom_host_job_busy() && s_taken == 1 && s_given == 0);
    rom_host_poll_params(&ack, &boot, &x);
    CHECK(ack == ROM_ACK_NONE);
    job(6, "remove", "{\"crc\":\"12345678\",\"size\":262144}");
    CHECK(!rom_host_run_job(&s_job));   // one run at a time (never: no romAck meanwhile)
    bool result;
    loop_until_result(2000, &result);
    CHECK(result && !rom_host_job_busy() && s_count == 1 && s_imgs[0].size == 524288);
    CHECK(memcmp(s_imgs[0].bytes, s_wrom + WROM_HEADER, 524288) == 0);
    CHECK(s_taken == 1 && s_given == 1 && s_seq == 0);
    CHECK(s_parts == 17 && s_net_in_hook == 0);   // the slices between polls, never inside one
    CHECK(s_polls > 0 && s_polls == s_polls_without_ack);   // the polls went on, without romAck
    CHECK(s_in_hook_exchanges <= 2);   // a held poll's hook: one exchange at most a call (two: a watch's HELLO, LIST)
    CHECK(strstr(rom_host_status_json(), "\"ok\":true") != NULL);
    rom_host_poll_params(&ack, &boot, &x);
    CHECK(ack == 5);   // once the result is taken (the caller reports it, then polls with the ack)
}

// A re-pairing mid-job: the run given up, the image buffer back, the link let go, no result, the old ack stands.
static void test_cancel_mid_job(void) {
    char args[160];
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":16}", s_sha);
    for (int i = 0; i < s_count; i++) free(s_imgs[i].bytes);
    s_count = 0;   // (gone from the adapter: the add uploads it again)
    job(7, "add", args);
    int taken = s_taken, given = s_given;
    CHECK(rom_host_run_job(&s_job));
    bool result;
    // into the upload (between polls: the slices instead of the poll, then the frames ~10 ms a call)
    for (int i = 0; i < 200 && !(s_up_open && s_up_pos > 0); i++) {
        rom_host_between_polls();
        bool owe = false;
        rom_host_instead_of_poll(&owe);
    }
    result = rom_host_take_result();
    CHECK(s_up_open && s_up_pos > 0 && s_up_pos < 524288 && s_seq == 1 && !result);
    rom_host_cancel();
    CHECK(!rom_host_job_busy() && s_seq == 0 && s_taken == taken + 1 && s_given == given + 1);
    CHECK(!rom_host_take_result());
    uint32_t ack, boot;
    const rom_poll_xfer_t *x;
    rom_host_poll_params(&ack, &boot, &x);
    CHECK(ack == 5);   // job 7 never acked: it comes again (or expires)
    rom_host_cancel();   // nothing under way: nothing
    CHECK(s_given == given + 1);
    // and again, given up during the download (between the slices)
    job(8, "add", args);
    CHECK(rom_host_run_job(&s_job));
    bool owe = false;
    rom_host_between_polls();
    CHECK(rom_host_instead_of_poll(&owe));   // a slice
    rom_host_cancel();
    CHECK(s_given == given + 2 && s_seq == 0 && !rom_host_job_busy());
    // no buffer to lend (the floppy's stage busy): "no memory", nothing to give back
    s_no_buffer = true;
    job(9, "add", args);
    CHECK(rom_host_run_job(&s_job));
    loop_until_result(10, &result);
    CHECK(result && s_given == given + 2 && strstr(rom_host_status_json(), "no memory"));
    s_no_buffer = false;
}

// A job that meets the boot menu (BUSY) waits with timers inside the held polls: the polls go on, the hook returns at
// once while the timer runs, the job carries on when the menu closes.
static void test_menu_wait_in_polls(void) {
    char args[160];
    for (int i = 0; i < s_count; i++) free(s_imgs[i].bytes);
    s_count = 1;
    s_imgs[0] = (img_t){0x11223344u, 524288, malloc(1)};
    snprintf(args, sizeof args, "{\"crc\":\"%08lx\",\"size\":524288}", (unsigned long)s_imgs[0].crc);
    s_phase = 6;
    s_phase_until = s_clock + 8000;
    job(10, "remove", args);
    CHECK(rom_host_run_job(&s_job));
    int polls0 = s_polls;
    bool result;
    loop_until_result(50, &result);
    CHECK(result && s_count == 0 && strstr(rom_host_status_json(), "\"ok\":true"));
    CHECK(s_polls > polls0 && s_seq == 0);
}


// The rescue job ("Rescue adapter") through the loop: a run in the one slot, the board's SWD machine stepped a bounded
// step at a time (one a hook call inside a held poll; between polls for ~10 ms), its waits as timers; the polls go on
// without romAck; the held port asked nothing meanwhile (the watch leaves it alone); then the adapters looked at and the
// result owed.
static void test_rescue_job_in_slices(void) {
    s_rsc_answer = NULL;
    s_rsc_begins = s_rsc_cancels = s_rsc_hello_during = s_rsc_max_steps_a_hook = s_rsc_steps_in_hook = 0;
    int polls0 = s_polls, without0 = s_polls_without_ack, taken = s_taken;
    job(20, "rescue", "{\"port\":\"a\"}");
    CHECK(rom_host_run_job(&s_job) && rom_host_job_busy() && s_rsc_begins == 1 && !s_rsc_auto && s_rsc_port == 0);
    CHECK(s_taken == taken);   // a rescue borrows no image buffer
    bool result;
    loop_until_result(200, &result);
    CHECK(result && !rom_host_job_busy() && s_rsc_steps == RSC_SLICES && s_rsc_cancels == 0);
    CHECK(s_rsc_hello_during == 0);          // the held port: no HELLO while the rescue ran
    CHECK(s_rsc_max_steps_a_hook <= 1);      // inside a held poll: one step a hook call
    CHECK(s_rsc_steps_in_hook > 0);          // ... and it did step there (the poll went on meanwhile)
    CHECK(s_polls > polls0 && s_polls - polls0 == s_polls_without_ack - without0);
    CHECK(strstr(rom_host_status_json(), "\"ok\":true") != NULL);
    CHECK(s_hellos[0] > s_rsc_hello0);       // looked at again once it was over
    uint32_t ack, boot;
    const rom_poll_xfer_t *x;
    rom_host_poll_params(&ack, &boot, &x);
    CHECK(ack == 20);
    // refused at its start (port B: no 5 V): over at once, its word
    job(21, "rescue", "{\"port\":\"b\"}");
    CHECK(rom_host_run_job(&s_job));
    loop_until_result(10, &result);
    CHECK(result && strstr(rom_host_status_json(), "adapter not powered") != NULL && s_rsc_steps == RSC_SLICES);
}

// Given up mid-rescue (a re-pairing): the board's machine cancelled (the core let go, the adapter reset), no result, the
// port the watch's again.
static void test_rescue_cancel(void) {
    s_rsc_cancels = 0;
    job(22, "rescue", "{\"port\":\"a\"}");
    CHECK(rom_host_run_job(&s_job));
    for (int i = 0; i < 3; i++) { rom_host_between_polls(); s_clock += 5; }
    CHECK(s_rsc_on && s_rsc_steps > 0 && s_rsc_steps < RSC_SLICES);
    rom_host_cancel();
    CHECK(!s_rsc_on && s_rsc_cancels == 1 && !rom_host_job_busy() && !rom_host_take_result());
    rom_host_cancel();
    CHECK(s_rsc_cancels == 1);
    const int h = s_hellos[0];
    s_clock += ROM_HOST_WATCH_MS;
    rom_host_sleep(0);   // the watch, due: port A asked again
    CHECK(s_hellos[0] > h);
}

// The automatic rescue (a blank adapter: env->rescue_due) is a run too: started between polls when the slot is free,
// stepped to its end, no job result (nothing to ack), a status owed at its end.
static void test_rescue_automatic(void) {
    s_rsc_begins = s_rsc_hello_during = 0;
    s_rsc_answer = "not blank";
    s_rsc_due = true;
    rom_host_between_polls();
    CHECK(s_rsc_begins == 1 && s_rsc_auto && rom_host_job_busy());
    uint32_t ack, boot;
    const rom_poll_xfer_t *x;
    rom_host_poll_params(&ack, &boot, &x);
    CHECK(ack == ROM_ACK_NONE);   // no job comes while it runs
    bool owed = false;
    for (int i = 0; i < 400 && rom_host_job_busy(); i++) {
        owed |= rom_host_between_polls();
        bool o = false;
        if (!rom_host_instead_of_poll(&o)) { bool ended = held_poll(); owed |= rom_host_hold_end(ended); }
        owed |= o;
    }
    owed |= rom_host_between_polls();
    CHECK(!rom_host_job_busy() && s_rsc_steps == RSC_SLICES && s_rsc_hello_during == 0 && owed);
    CHECK(!rom_host_take_result());   // (no job: nothing to ack)
    rom_host_poll_params(&ack, &boot, &x);
    CHECK(ack == 22 || ack == 21);    // the last job's ack stands
    rom_host_between_polls();
    CHECK(s_rsc_begins == 1);         // once (the gate's)
}

// A rescue's progress is the card's: "rescuing NN%" in the held port's adapterFwState while it runs, a status owed at
// each quarter; gone once it is over.
static void test_rescue_progress_reported(void) {
    s_rsc_answer = NULL;
    job(23, "rescue", "{\"port\":\"a\"}");
    CHECK(rom_host_run_job(&s_job));
    CHECK(strstr(rom_host_status_json(), "\"rescuing 0%\"") != NULL);
    int owed = 0;
    bool seen_half = false;
    for (int i = 0; i < 400 && rom_host_job_busy(); i++) {
        owed += rom_host_between_polls();
        s_clock += 5;
        if (strstr(rom_host_status_json(), "\"rescuing 50%\"")) seen_half = true;
    }
    CHECK(seen_half && owed >= 3);
    bool result = rom_host_take_result();
    (void)result;
    CHECK(strstr(rom_host_status_json(), "rescuing") == NULL);
    rom_host_rescue_progress(40);   // none under way: nothing
    CHECK(strstr(rom_host_status_json(), "rescuing") == NULL);
}

// Every exchange's answer slow (link_x_*: "not in yet" three times first, as an adapter answering after the spin): an
// add through the loop ends as before; inside a held poll at most one exchange a hook call, a call that found its
// answer not in made none; the adapters looked at again after it a step at a time.
static void test_add_link_pending(void) {
    char args[160];
    for (int i = 0; i < s_count; i++) free(s_imgs[i].bytes);
    s_count = 0;
    s_phase = 0;
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":16}", s_sha);
    s_x_pend = 1 << 20;
    s_x_pend_each = 3;
    s_in_hook_exchanges = 0;
    int busy0 = s_x_busy_calls;
    job(30, "add", args);
    CHECK(rom_host_run_job(&s_job));
    bool result;
    loop_until_result(20000, &result);
    CHECK(result && s_count == 1 && memcmp(s_imgs[0].bytes, s_wrom + WROM_HEADER, 524288) == 0);
    CHECK(strstr(rom_host_status_json(), "\"ok\":true") != NULL && s_seq == 0);
    CHECK(s_in_hook_exchanges <= 1 && s_x_busy_calls > busy0);
    s_x_pend = 0;
}

// The watch inside a held poll with slow answers: one exchange (or none: its answer not in) a hook call; the change it
// finds (an image gone) ends the hold at the call after, and is owed.
static void test_watch_pending_in_hook(void) {
    s_x_pend = 1 << 20;
    s_x_pend_each = 2;
    s_in_hook_exchanges = 0;
    (void)rom_host_status_json();
    rom_host_status_sent();
    free(s_imgs[0].bytes);
    s_count = 0;   // the adapter's list changes (HELLO's count with it)
    s_clock += ROM_HOST_WATCH_MS;
    bool ended = held_poll();
    CHECK(ended && rom_host_hold_end(ended) && s_in_hook_exchanges <= 1);
    CHECK(strstr(rom_host_status_json(), "\"images\":[]") != NULL || strstr(rom_host_status_json(), "\"count\":0"));
    s_x_pend = 0;
}

// The boot menu's ROM: folder: a page want is answered through the loop -- its HELLO and LIB_PAGE stepped without
// waiting (in the hook too), the one request between polls (never inside one), the frame sent once; then a fresh look
// before any page want is taken again (the same one is not sent twice).
static void test_page_through_the_loop(void) {
    s_x_pend = 1 << 20;
    s_x_pend_each = 2;
    s_want_page = true;
    s_want_offset = 20;
    s_lib_gets = s_lib_in_hook = s_lib_frames = 0;
    s_clock += ROM_HOST_WATCH_MS;
    rom_host_sleep(50);   // the watch sees the want
    for (int pass = 0; pass < 20 && s_want_page; pass++) {
        rom_host_between_polls();
        bool owe = false;
        if (rom_host_instead_of_poll(&owe)) continue;
        bool ended = held_poll();
        rom_host_hold_end(ended);
    }
    CHECK(!s_want_page && s_lib_gets == 1 && s_lib_in_hook == 0 && s_lib_frames == 1);
    for (int pass = 0; pass < 5; pass++) { rom_host_between_polls(); rom_host_sleep(200); }
    CHECK(s_lib_gets == 1 && s_lib_frames == 1);   // the look after it: no want, nothing sent again
    s_x_pend = 0;
}

// Review 2026-12-02 item 9: a job waiting for the boot menu to close (BUSY, its timer) while the person pages through
// the menu's ROM: folder: every page is served while the job waits -- not just the first (the look that clears a page
// sent used to come only from the watch, which waits for the run's end) -- and the job carries on when the menu closes.
static void test_pages_while_a_job_waits(void) {
    char args[160];
    for (int i = 0; i < s_count; i++) free(s_imgs[i].bytes);
    s_count = 1;
    s_imgs[0] = (img_t){0x55667788u, 524288, malloc(1)};
    snprintf(args, sizeof args, "{\"crc\":\"%08lx\",\"size\":524288}", (unsigned long)s_imgs[0].crc);
    s_phase = 6;
    s_phase_until = s_clock + 1000000;
    s_want_page = true;
    s_want_offset = 20;
    s_pages_more = 3;                  // four pages in all: 20, 40, 60, 80
    s_lib_gets = s_lib_in_hook = s_lib_frames = 0;
    s_clock += ROM_HOST_WATCH_MS;
    rom_host_sleep(50);                // the watch sees the want
    s_phase_until = s_clock + 10000;   // the menu up for 10 s more (the job waits up to LINK_BUSY_WAIT_MS for it)
    job(30, "remove", args);
    CHECK(rom_host_run_job(&s_job));
    const uint32_t t0 = s_clock;
    uint32_t t_pages = 0;
    bool result = false;
    for (int pass = 0; pass < 400 && !result; pass++) {
        rom_host_between_polls();
        if (rom_host_take_result()) { result = true; break; }
        bool owe = false;
        if (rom_host_instead_of_poll(&owe)) continue;
        bool ended = held_poll();
        rom_host_hold_end(ended);
        if (!s_want_page && s_pages_more == 0 && !t_pages) t_pages = s_clock;
    }
    CHECK(!s_want_page && s_pages_more == 0);           // every page went ...
    CHECK(t_pages && t_pages - t0 < 10000);             // ... while the menu was up and the job waited
    CHECK(s_lib_gets == 4 && s_lib_in_hook == 0);       // one request each, never inside a held poll
    CHECK(result && s_count == 0 && strstr(rom_host_status_json(), "\"ok\":true"));   // and the job carried on
    s_phase = 0;
}

// Review 2026-12-02 item 14: a job that can't be run or acked is skipped without a sleep: the polls go on, without
// romAck for ROM_HOST_JOB_PACE_MS (no job comes meanwhile, so one the server keeps sending can't spin them), then with it.
static void test_job_skip_quiets_the_ack(void) {
    uint32_t ack, boot;
    const rom_poll_xfer_t *x;
    rom_host_poll_params(&ack, &boot, &x);
    CHECK(ack != ROM_ACK_NONE);
    const uint32_t before = ack, t0 = s_clock;
    rom_host_job_skip();
    CHECK(s_clock == t0);   // no sleep
    rom_host_poll_params(&ack, &boot, &x);
    CHECK(ack == ROM_ACK_NONE);
    s_clock += ROM_HOST_JOB_PACE_MS - 1;
    rom_host_poll_params(&ack, &boot, &x);
    CHECK(ack == ROM_ACK_NONE);
    s_clock += 1;
    rom_host_poll_params(&ack, &boot, &x);
    CHECK(ack == before);
}

// Review 2026-12-02 item 19: an add while the image buffer is held for now (the trial's stage: an update or a quick
// boot store) waits for it -- "jobWait" in the rom object, the polls going on without romAck, a run that holds nothing
// (rom_host_job_waiting_memory) -- and then runs; one whose buffer never comes fails "no memory" after the cap.
static void test_add_waits_for_the_buffer(void) {
    serve();
    char args[160];
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":16}", s_sha);
    for (int i = 0; i < s_count; i++) free(s_imgs[i].bytes);
    s_count = 0;
    s_phase = 0;
    s_buffer_busy = true;
    const int taken = s_taken, given = s_given;
    job(40, "add", args);
    CHECK(rom_host_run_job(&s_job) && rom_host_job_busy() && rom_host_job_waiting_memory());
    CHECK(strstr(rom_host_status_json(), "\"jobWait\":{\"seq\":40,\"why\":\"memory\"}") != NULL);
    uint32_t ack, boot;
    const rom_poll_xfer_t *x;
    rom_host_poll_params(&ack, &boot, &x);
    CHECK(ack == ROM_ACK_NONE);
    const uint32_t t0 = s_clock;
    bool result = false;
    for (int pass = 0; pass < 200 && !result; pass++) {
        if (s_clock - t0 >= 3000) s_buffer_busy = false;   // the update is over: the stage free
        rom_host_between_polls();
        if (rom_host_take_result()) { result = true; break; }
        bool owe = false;
        if (rom_host_instead_of_poll(&owe)) continue;
        rom_host_sleep(500);
    }
    CHECK(result && s_count == 1 && s_taken == taken + 1 && s_given == given + 1);
    CHECK(strstr(rom_host_status_json(), "\"ok\":true") && !strstr(rom_host_status_json(), "jobWait"));
    // never free: "no memory" once the cap is reached, not before
    s_buffer_busy = true;
    job(41, "add", args);
    CHECK(rom_host_run_job(&s_job) && rom_host_job_waiting_memory());
    const uint32_t t1 = s_clock;
    result = false;
    for (int pass = 0; pass < 2000 && !result; pass++) {
        rom_host_between_polls();
        if (rom_host_take_result()) { result = true; break; }
        rom_host_sleep(500);
    }
    CHECK(result && s_clock - t1 >= ROM_HOST_IMAGE_WAIT_MS && s_clock - t1 < ROM_HOST_IMAGE_WAIT_MS + 5000);
    CHECK(strstr(rom_host_status_json(), "\"seq\":41,\"ok\":false,\"error\":\"no memory\"") != NULL);
    CHECK(!rom_host_job_busy() && s_taken == taken + 1);
    s_buffer_busy = false;
}

// Review 2026-12-02 round 2 item 4a: a Boot once that waited for the buffer starts only once the server has heard a
// report without its "jobWait" (rom_host_status_heard after a report built once the buffer came): the server sends a
// job the board last said it waits for again to a rebooted board, so a start the server hasn't heard of must never be.
// Never heard within the cap: "no memory", never run.
static void test_boot_waits_until_heard(void) {
    serve();
    char args[160];
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":16}", s_sha);
    for (int i = 0; i < s_count; i++) free(s_imgs[i].bytes);
    s_count = 0;
    s_phase = 0;
    s_buffer_busy = true;
    const int taken = s_taken, given = s_given, wb = s_write_begins, rs = s_restarts;
    job(50, "boot", args);
    CHECK(rom_host_run_job(&s_job) && rom_host_job_waiting_memory());
    CHECK(strstr(rom_host_status_json(), "\"jobWait\":{\"seq\":50,\"why\":\"memory\"}") != NULL);
    rom_host_status_sent();    // a report built while it waits, accepted: no go in it
    rom_host_status_heard();
    s_buffer_busy = false;     // the update is over
    bool result = false;
    for (int pass = 0; pass < 10 && !result; pass++) {   // five seconds, no report
        rom_host_between_polls();
        result = rom_host_take_result();
        rom_host_sleep(500);
    }
    CHECK(!result && s_write_begins == wb && s_restarts == rs && s_taken == taken + 1);   // the buffer held, nothing begun
    CHECK(!rom_host_job_waiting_memory() && rom_host_job_busy());      // (a run holding the buffer: the updater waits)
    CHECK(!strstr(rom_host_status_json(), "jobWait") &&                 // the report owed takes the wait back
          strstr(rom_host_status_json(), "\"jobGo\":{\"seq\":50}"));
    rom_host_status_sent();    // built ...
    for (int pass = 0; pass < 4 && !result; pass++) {   // ... not yet accepted (a failed report): still nothing
        rom_host_between_polls();
        result = rom_host_take_result();
        rom_host_sleep(500);
    }
    CHECK(!result && s_write_begins == wb);
    rom_host_status_sent();    // built again, and accepted: now
    rom_host_status_heard();
    for (int pass = 0; pass < 200 && !result; pass++) {
        rom_host_between_polls();
        if (rom_host_take_result()) { result = true; break; }
        bool owe = false;
        if (rom_host_instead_of_poll(&owe)) continue;
        rom_host_sleep(500);
    }
    CHECK(result && s_write_begins > wb && s_restarts == rs + 1 && s_given == given + 1);
    CHECK(strstr(rom_host_status_json(), "\"seq\":50,\"ok\":true") != NULL);
    CHECK(!strstr(rom_host_status_json(), "jobGo") && !strstr(rom_host_status_json(), "jobWait"));
    // never heard: the buffer given back at the cap, "no memory", never begun
    const int wb1 = s_write_begins, taken1 = s_taken, given1 = s_given;
    s_buffer_busy = true;
    job(51, "boot", args);
    CHECK(rom_host_run_job(&s_job) && rom_host_job_waiting_memory());
    s_buffer_busy = false;
    const uint32_t t1 = s_clock;
    result = false;
    for (int pass = 0; pass < 2000 && !result; pass++) {
        rom_host_between_polls();
        rom_host_status_json();
        rom_host_status_sent();   // reports built, none accepted (the server out of reach)
        if (rom_host_take_result()) { result = true; break; }
        rom_host_sleep(500);
    }
    CHECK(result && s_clock - t1 >= ROM_HOST_IMAGE_WAIT_MS && s_clock - t1 < ROM_HOST_IMAGE_WAIT_MS + 5000);
    CHECK(strstr(rom_host_status_json(), "\"seq\":51,\"ok\":false,\"error\":\"no memory\"") != NULL);
    CHECK(s_write_begins == wb1 && s_restarts == rs + 1 && s_taken == taken1 + 1 && s_given == given1 + 1 &&
          !rom_host_job_busy());
    // an add waits for no go (the server sends it again to a rebooted board anyway): it starts when the buffer comes
}

// The go phase has a window of its own: a buffer that comes just before the memory wait's cap (119.5 s) still gets a
// whole ROM_HOST_IMAGE_WAIT_MS for the server to hear jobGo, not the half second left of the first wait.
static void test_boot_go_window_own(void) {
    serve();
    char args[160];
    snprintf(args, sizeof args, "{\"sha256\":\"%s\",\"size\":524288,\"bus\":16}", s_sha);
    for (int i = 0; i < s_count; i++) free(s_imgs[i].bytes);
    s_count = 0;
    s_phase = 0;
    const int wb = s_write_begins, rs = s_restarts;
    s_buffer_busy = true;
    job(52, "boot", args);
    CHECK(rom_host_run_job(&s_job) && rom_host_job_waiting_memory());
    const uint32_t t0 = s_clock;
    bool result = false;
    // The buffer held until 119.5 s; then the reports go unheard (the server out of reach) for 60 s more.
    for (int pass = 0; pass < 4000 && !result; pass++) {
        if (s_clock - t0 >= ROM_HOST_IMAGE_WAIT_MS - 500) s_buffer_busy = false;
        if (s_clock - t0 >= ROM_HOST_IMAGE_WAIT_MS + 60000) break;
        rom_host_between_polls();
        rom_host_status_json();
        rom_host_status_sent();
        if (rom_host_take_result()) { result = true; break; }
        rom_host_sleep(500);
    }
    CHECK(!result && s_write_begins == wb && rom_host_job_busy());   // still holding the buffer for its go
    CHECK(strstr(rom_host_status_json(), "\"jobGo\":{\"seq\":52}") != NULL);
    rom_host_status_sent();
    rom_host_status_heard();   // heard at last: it runs
    for (int pass = 0; pass < 200 && !result; pass++) {
        rom_host_between_polls();
        if (rom_host_take_result()) { result = true; break; }
        bool owe = false;
        if (rom_host_instead_of_poll(&owe)) continue;
        rom_host_sleep(500);
    }
    CHECK(result && s_write_begins > wb && s_restarts == rs + 1);
    CHECK(strstr(rom_host_status_json(), "\"seq\":52,\"ok\":true") != NULL);
    // never heard: "no memory" a whole window after the buffer came, not at the first wait's cap
    s_buffer_busy = true;
    job(53, "boot", args);
    CHECK(rom_host_run_job(&s_job) && rom_host_job_waiting_memory());
    const uint32_t t1 = s_clock;
    uint32_t t_go = 0;
    result = false;
    for (int pass = 0; pass < 4000 && !result; pass++) {
        if (s_clock - t1 >= ROM_HOST_IMAGE_WAIT_MS - 500) s_buffer_busy = false;
        rom_host_between_polls();
        if (!t_go && !rom_host_job_waiting_memory()) t_go = s_clock;
        rom_host_status_json();
        rom_host_status_sent();
        if (rom_host_take_result()) { result = true; break; }
        rom_host_sleep(500);
    }
    CHECK(result && t_go && s_clock - t_go >= ROM_HOST_IMAGE_WAIT_MS && s_clock - t_go < ROM_HOST_IMAGE_WAIT_MS + 5000);
    CHECK(strstr(rom_host_status_json(), "\"seq\":53,\"ok\":false,\"error\":\"no memory\"") != NULL);
    CHECK(!rom_host_job_busy());
    s_buffer_busy = false;
}

int main(void) {
    init_host();
    test_add_through_the_loop();
    test_cancel_mid_job();
    test_menu_wait_in_polls();
    test_rescue_job_in_slices();
    test_rescue_cancel();
    test_rescue_automatic();
    test_rescue_progress_reported();
    test_add_link_pending();
    test_watch_pending_in_hook();
    test_page_through_the_loop();
    test_pages_while_a_job_waits();
    test_job_skip_quiets_the_ack();
    test_add_waits_for_the_buffer();
    test_boot_waits_until_heard();
    test_boot_go_window_own();
    test_first_look_in_steps();
    for (int i = 0; i < s_count; i++) free(s_imgs[i].bytes);
    free(s_up);
    if (failures) { printf("test_host: %d FAILED\n", failures); return 1; }
    printf("test_host: all passed\n");
    return 0;
}
