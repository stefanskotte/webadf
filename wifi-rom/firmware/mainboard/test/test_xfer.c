// Transfer over romnet (romnet spec phase 5): the HTTPS half of amiga_send.c's ops on this board's client
// (rom_xfer_ops.c, rom_client.c), against the floppy's fake transport: the floppy's requests (paths, methods, bodies)
// and its return conventions; the poll's Transfer parameters; the poll body's cursors.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "rom_xfer_ops.h"
#include "rom_report.h"
#include "transport_fake.h"
#include "token_store.h"
#include "wf_log.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

// (rom_client.c's link to the rest of the board, stubbed)
bool token_store_save(const char *t) { (void)t; return true; }
void wf_logf(wf_level_t level, const char *fmt, ...) { (void)level; (void)fmt; }

static rom_client_t C;
static const char *TOKEN = "tok123";
static as_ops_t ops;

static void setup(void) {
    fake_reset();
    rc_init(&C, fake_transport(), "example.test", 443, "example.test");
    memset(&ops, 0, sizeof ops);
    rom_xfer_http_ops(&ops, &C, &TOKEN);
}
static bool starts(const char *s, const char *p) { return !strncmp(s, p, strlen(p)); }

static void t_queue_and_requests(void) {
    setup();
    fake_push_response("HTTP/1.1 200 OK\r\nContent-Length: 13\r\n\r\nNEXT -\nLIST\n.");
    char buf[64];
    CHECK(ops.fetch_queue(NULL, buf, sizeof buf) == 13 && !memcmp(buf, "NEXT -\nLIST\n.", 13));
    CHECK(starts(fake_last_request(), "GET /api/device/send/queue HTTP/1.1\r\n"));
    CHECK(strstr(fake_last_request(), "Authorization: Bearer tok123\r\n") != NULL);
    // a body over cap, or not a 200: -1
    fake_push_response("HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\n0123456789");
    CHECK(ops.fetch_queue(NULL, buf, 4) == -1);
    fake_push_response("HTTP/1.1 500 Oops\r\nContent-Length: 2\r\n\r\n{}");
    CHECK(ops.fetch_queue(NULL, buf, sizeof buf) == -1);
    // the request queue: read once only (the server marks its lines sent): a kept connection that died is not retried
    fake_reset();
    fake_set_reused(true);
    fake_kill_kept_connection();
    fake_push_response("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nR1");
    CHECK(ops.fetch_req(NULL, buf, sizeof buf) == -1 && fake_request_count() == 1);
    // ... while the send queue (a plain read) is asked again on a fresh connection
    fake_reset();
    fake_set_reused(true);
    fake_kill_kept_connection();
    fake_push_response("HTTP/1.1 200 OK\r\nContent-Length: 6\r\n\r\nNEXT -");
    CHECK(ops.fetch_queue(NULL, buf, sizeof buf) == 6 && fake_request_count() == 2 && !fake_last_reused());
}

static void t_chunk(void) {
    setup();
    static uint8_t body[16];
    for (int i = 0; i < 16; i++) body[i] = (uint8_t)(i * 17);
    static char raw[256];
    int h = snprintf(raw, sizeof raw, "HTTP/1.1 200 OK\r\nContent-Length: 16\r\n\r\n");
    memcpy(raw + h, body, 16);
    fake_push_response_bytes((const uint8_t *)raw, h + 16);
    uint8_t buf[16];
    CHECK(ops.fetch_chunk(NULL, "abc", 16384, 16, buf) == 16 && !memcmp(buf, body, 16));
    CHECK(starts(fake_last_request(), "GET /api/device/send/abc?offset=16384&length=16 HTTP/1.1\r\n"));
    // a status: its negative; another length: -1, and never written past buf
    fake_push_response("HTTP/1.1 404 Not Found\r\nContent-Length: 2\r\n\r\n{}");
    CHECK(ops.fetch_chunk(NULL, "abc", 0, 16, buf) == -404);
    fake_push_response("HTTP/1.1 200 OK\r\nContent-Length: 20\r\n\r\n01234567890123456789");
    uint8_t guard[24];
    memset(guard, 0xEE, sizeof guard);
    CHECK(ops.fetch_chunk(NULL, "abc", 0, 16, guard) == -1 && guard[16] == 0xEE && guard[23] == 0xEE);
    fake_push_response("HTTP/1.1 200 OK\r\nContent-Length: 8\r\n\r\n01234567");
    CHECK(ops.fetch_chunk(NULL, "abc", 0, 16, buf) == -1);
}

static void t_posts(void) {
    setup();
    fake_push_response("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}");
    CHECK(ops.post_done(NULL, "f1", "{\"ok\":true}") == 200);
    const char *r = fake_last_request();
    CHECK(starts(r, "POST /api/device/send/f1/done HTTP/1.1\r\n") && strstr(r, "\r\n\r\n{\"ok\":true}") != NULL);
    fake_push_response("HTTP/1.1 201 Created\r\nContent-Length: 18\r\n\r\n{\"id\":\"u1\",\"at\":0}");
    char resp[64];
    CHECK(ops.upload_open(NULL, "{\"size\":5}", resp, sizeof resp) == 201 && !strcmp(resp, "{\"id\":\"u1\",\"at\":0}"));
    CHECK(starts(fake_last_request(), "POST /api/device/upload HTTP/1.1\r\n"));
    CHECK(strstr(fake_last_request(), "Content-Type: application/json\r\n") != NULL);
    static const uint8_t data[5] = {0, 1, 2, 0, 4};   // (binary: a NUL inside)
    fake_push_response("HTTP/1.1 200 OK\r\nContent-Length: 11\r\n\r\n{\"at\":16389}");
    CHECK(ops.upload_chunk(NULL, "u1", 16384, data, 5, resp, sizeof resp) == 200);
    r = fake_last_request();
    int rl = fake_last_request_len();
    CHECK(starts(r, "POST /api/device/upload/u1?offset=16384 HTTP/1.1\r\n") &&
          strstr(r, "Content-Type: application/octet-stream\r\n") && strstr(r, "Content-Length: 5\r\n"));
    CHECK(rl > 5 && !memcmp(r + rl - 5, data, 5));
    fake_push_response("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}");
    CHECK(ops.upload_close(NULL, "u1", "{\"crc\":1}", resp, sizeof resp) == 200);
    CHECK(starts(fake_last_request(), "POST /api/device/upload/u1/close HTTP/1.1\r\n"));
    fake_push_response("HTTP/1.1 204 No Content\r\nContent-Length: 0\r\n\r\n");
    CHECK(ops.post_req(NULL, "r9", "{\"a\":1}", 7) == 204);
    CHECK(starts(fake_last_request(), "POST /api/device/req/r9 HTTP/1.1\r\n"));
    // a post is never sent twice: a kept connection that died is a failure, not a second request
    fake_reset();
    fake_set_reused(true);
    fake_kill_kept_connection();
    fake_push_response("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}");
    CHECK(ops.post_done(NULL, "f1", "{}") == -1 && fake_request_count() == 1);
    // a re-pairing changes the token: read at each request
    setup();
    TOKEN = "tok456";
    fake_push_response("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}");
    CHECK(ops.post_done(NULL, "f1", "{}") == 200 && strstr(fake_last_request(), "Bearer tok456\r\n"));
    TOKEN = "tok123";
}

static void t_poll(void) {
    char p[ROM_POLL_PATH_MAX];
    rom_poll_xfer_t x = {.xfer_ack = 7, .rx = 'c'};
    CHECK(rom_poll_path(p, sizeof p, 1, 2, 3, &x) > 0 &&
          !strcmp(p, "/api/device/poll?since=1&romAck=2&romBoot=00000003&xferAck=7&rx=c&xferStandby=0"));
    x.req_on = true; x.req_ack = 9;
    rom_poll_path(p, sizeof p, 1, 2, 3, &x);
    CHECK(!strcmp(p, "/api/device/poll?since=1&romAck=2&romBoot=00000003&xferAck=7&rx=c&xferStandby=0&reqAck=9"));
    x.proto = 5; x.browse = true; x.write = false;
    rom_poll_path(p, sizeof p, 1, 2, 3, &x);
    CHECK(!strcmp(p, "/api/device/poll?since=1&romAck=2&romBoot=00000003&xferAck=7&rx=c&xferStandby=0&reqAck=9&rxv=5&browse=1&write=0"));
    x.rx = 'x';   // (anything else is unknown)
    rom_poll_path(p, sizeof p, 1, 2, 3, &x);
    CHECK(strstr(p, "&rx=-&") != NULL);
    x.rx = 'c'; x.standby = true;
    rom_poll_path(p, sizeof p, 1, 2, 3, &x);
    CHECK(strstr(p, "&rx=c&xferStandby=1&reqAck=9") != NULL);   // standing by, echoed
    rom_poll_xfer_t w = {.xfer_ack = 4294967295u, .rx = 'u', .req_on = true, .req_ack = 4294967295u, .proto = 255, .browse = true, .write = true, .standby = true};
    int n = rom_poll_path(p, sizeof p, 4294967295u, 4294967294u, 0xffffffffu, &w);   // (the longest romAck there is)
    CHECK(n > 0 && n < ROM_POLL_PATH_MAX && strstr(p, "&romAck=4294967294&romBoot=ffffffff&"));
    // a job under way: no romAck, no romBoot (the server sends no job and isn't woken by one meanwhile)
    rom_poll_xfer_t z = {.xfer_ack = 7, .rx = 'c'};
    CHECK(rom_poll_path(p, sizeof p, 1, ROM_ACK_NONE, 3, &z) > 0 &&
          !strcmp(p, "/api/device/poll?since=1&xferAck=7&rx=c&xferStandby=0"));
    CHECK(rom_poll_path(p, sizeof p, 9, ROM_ACK_NONE, 3, NULL) > 0 && !strcmp(p, "/api/device/poll?since=9"));
    CHECK(rom_poll_path(p, 80, 1, 2, 3, &w) == -1);
}

static void t_body(void) {
    char body[] = "{\"version\":12,\"xfer\":{\"v\":34,\"ip\":\"10.42.0.2\"},\"req\":{\"v\":5}}";
    uint32_t xv = 0, rv = 0;
    bool xs = false, rs = false, sb = true;
    CHECK(rom_xfer_body(body, &xv, &xs, &rv, &rs, &sb) && xs && xv == 34 && rs && rv == 5 && !sb);
    char stand[] = "{\"version\":12,\"xfer\":{\"v\":35,\"standby\":1}}";   // one Amiga, two boards: the other serves
    CHECK(rom_xfer_body(stand, &xv, &xs, &rv, &rs, &sb) && xv == 35 && sb);
    char none[] = "{\"version\":12}";
    xs = rs = false;
    CHECK(!rom_xfer_body(none, &xv, &xs, &rv, &rs, &sb) && !xs && !rs && xv == 35 && sb);   // (no xfer: standing unchanged)
}

// rc_take_job (rom_client.c): the romJob of a poll body, as rc_poll takes it and another board's poll (rom_host_take_job)
// does: lifted out and blanked, so the flat lookups after it can't see keys inside its args.
static void t_take_job(void) {
    static rc_job_t j;
    char b1[] = "{\"version\":3}";
    memset(&j, 0x55, sizeof j);
    rc_take_job(b1, &j);
    CHECK(j.seq == 0 && !j.kind[0] && !j.args_too_big);
    char b2[] = "{\"version\":3,\"romJob\":null}";
    rc_take_job(b2, &j);
    CHECK(j.seq == 0);
    char b3[] = "{\"romJob\":{\"seq\":7,\"kind\":\"remove\",\"args\":{\"crc\":\"0badf00d\",\"version\":99}},\"version\":4}";
    rc_take_job(b3, &j);
    CHECK(j.seq == 7 && !strcmp(j.kind, "remove") && strstr(j.args, "0badf00d") && !j.args_too_big);
    CHECK(strstr(b3, "\"version\":4") != NULL && strstr(b3, "99") == NULL && strstr(b3, "0badf00d") == NULL);   // blanked
    char b4[] = "{\"romJob\":{\"kind\":\"remove\",\"args\":{}},\"version\":4}";
    rc_take_job(b4, &j);
    CHECK(j.seq == -1);   // no seq: still a job (comes again at once)
    char b5[] = "{\"romJob\":{\"seq\":9,\"kind\":\"remove\"},\"version\":4}";
    rc_take_job(b5, &j);
    CHECK(j.seq == 9 && !j.kind[0]);   // no args: the runner refuses it, acked like any other
}

// A ROM's WROM container in slices (rc_get_rom_part: rom_jobs.c's download a slice a step): the paths with the offset and
// length, the bytes into the buffer, the X-Rom-Sha256 of a by-ref slice; a server from before the slices answers the
// whole container (got says so).
static void t_rom_part(void) {
    setup();
    static uint8_t buf[64];
    uint32_t got = 0;
    char sha[65] = "x";
    const char *s64 = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    fake_push_response("HTTP/1.1 200 OK\r\nContent-Length: 8\r\n\r\nWROMabcd");
    CHECK(rc_get_rom_part(&C, TOKEN, s64, 0, 0, 0, 8, buf, sizeof buf, &got, sha) == RC_OK && got == 8 &&
          !memcmp(buf, "WROMabcd", 8));
    CHECK(starts(fake_last_request(), "GET /api/device/rom/0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef?offset=0&length=8 HTTP/1.1\r\n"));
    fake_push_response("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nX-Rom-Sha256: 0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\r\n\r\nefgh");
    CHECK(rc_get_rom_part(&C, TOKEN, NULL, 0x00c0ffee, 524288, 32768, 4, buf, sizeof buf, &got, sha) == RC_OK && got == 4);
    CHECK(starts(fake_last_request(), "GET /api/device/rom/by-ref/00c0ffee-524288?offset=32768&length=4 HTTP/1.1\r\n"));
    CHECK(!strcmp(sha, s64));
    // the whole container from an older server: all of it (up to cap), got its length
    fake_push_response("HTTP/1.1 200 OK\r\nContent-Length: 20\r\n\r\nWROM0123456789abcdef");
    CHECK(rc_get_rom_part(&C, TOKEN, s64, 0, 0, 0, 8, buf, sizeof buf, &got, sha) == RC_OK && got == 20);
    // more than the room: refused; a 404: no
    fake_push_response("HTTP/1.1 200 OK\r\nContent-Length: 20\r\n\r\nWROM0123456789abcdef");
    CHECK(rc_get_rom_part(&C, TOKEN, s64, 0, 0, 0, 8, buf, 10, &got, sha) != RC_OK);
    fake_push_response("HTTP/1.1 404 Not Found\r\nContent-Length: 2\r\n\r\n{}");
    CHECK(rc_get_rom_part(&C, TOKEN, s64, 0, 0, 0, 8, buf, sizeof buf, &got, sha) != RC_OK);
}

// The copy back's parts: POST /api/device/rom-upload?offset=&total=&sha256= with the part as the body; a 2xx is RC_OK,
// anything else not; a part past its total or too long never sent.
static void t_rom_upload_part(void) {
    setup();
    static const char sha[] = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    static uint8_t part[32];
    for (int i = 0; i < 32; i++) part[i] = (uint8_t)i;
    fake_push_response("HTTP/1.1 200 OK\r\nContent-Length: 11\r\n\r\n{\"ok\":true}");
    CHECK(rc_put_rom_part(&C, TOKEN, part, 32768, 32, 524304, sha) == RC_OK);
    CHECK(starts(fake_last_request(), "POST /api/device/rom-upload?offset=32768&total=524304&sha256=0123456789abcdef"));
    CHECK(strstr(fake_last_request(), "Content-Length: 32\r\n") != NULL);
    fake_push_response("HTTP/1.1 409 Conflict\r\nContent-Length: 2\r\n\r\n{}");
    CHECK(rc_put_rom_part(&C, TOKEN, part, 0, 32, 524304, sha) != RC_OK);
    int n = fake_request_count();
    CHECK(rc_put_rom_part(&C, TOKEN, part, 524300, 32, 524304, sha) != RC_OK);   // past its total
    CHECK(rc_put_rom_part(&C, TOKEN, part, 0, RC_ROM_PART_MAX + 1, 600000, sha) != RC_OK);
    CHECK(fake_request_count() == n);
}

int main(void) {
    t_rom_part();
    t_rom_upload_part();
    t_take_job();
    t_queue_and_requests();
    t_chunk();
    t_posts();
    t_poll();
    t_body();
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
