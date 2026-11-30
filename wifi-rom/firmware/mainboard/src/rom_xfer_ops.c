// Transfer over romnet: the HTTPS half of amiga_send.c's ops (rom_xfer_ops.h).
#include "rom_xfer_ops.h"

#include <stdio.h>
#include <string.h>
#include "json_scan.h"

static rom_client_t *C;
static const char *const *TOK;
static char s_path[112];   // the longest: "/api/device/send/<40-char id>?offset=4294967295&length=4294967295" = 87

static int h_queue(void *ctx, char *buf, int cap) {
    (void)ctx;
    return rc_get_text(C, *TOK, "/api/device/send/queue", buf, cap, true);
}
static int h_req_fetch(void *ctx, char *buf, int cap) {   // the server marks the requests sent: not asked twice
    (void)ctx;
    return rc_get_text(C, *TOK, "/api/device/req", buf, cap, false);
}
static int h_chunk(void *ctx, const char *id, uint32_t off, uint32_t len, uint8_t *buf) {
    (void)ctx;
    int n = snprintf(s_path, sizeof s_path, "/api/device/send/%s?offset=%lu&length=%lu", id, (unsigned long)off,
                     (unsigned long)len);
    if (n < 0 || n >= (int)sizeof s_path) return -1;
    return rc_get_exact(C, *TOK, s_path, buf, len);
}
static int post_json(const char *fmt, const char *id, const char *json, int n, char *resp, int cap) {
    int pn = snprintf(s_path, sizeof s_path, fmt, id);
    if (pn < 0 || pn >= (int)sizeof s_path || n < 0) return -1;
    return rc_post(C, *TOK, s_path, "application/json", (const uint8_t *)json, (uint32_t)n, resp, cap);
}
static int h_done(void *ctx, const char *id, const char *json) {
    (void)ctx;
    return post_json("/api/device/send/%s/done", id, json, (int)strlen(json), NULL, 0);
}
static int h_up_open(void *ctx, const char *json, char *resp, int cap) {
    (void)ctx;
    return rc_post(C, *TOK, "/api/device/upload", "application/json", (const uint8_t *)json, (uint32_t)strlen(json),
                   resp, cap);
}
static int h_up_chunk(void *ctx, const char *id, uint32_t off, const uint8_t *b, uint32_t n, char *resp, int cap) {
    (void)ctx;
    int pn = snprintf(s_path, sizeof s_path, "/api/device/upload/%s?offset=%lu", id, (unsigned long)off);
    if (pn < 0 || pn >= (int)sizeof s_path || n == 0) return -1;
    return rc_post(C, *TOK, s_path, "application/octet-stream", b, n, resp, cap);
}
static int h_up_close(void *ctx, const char *id, const char *json, char *resp, int cap) {
    (void)ctx;
    return post_json("/api/device/upload/%s/close", id, json, (int)strlen(json), resp, cap);
}
static int h_req_post(void *ctx, const char *rid, const char *json, int n) {
    (void)ctx;
    if (n <= 0) return -1;
    return post_json("/api/device/req/%s", rid, json, n, NULL, 0);
}

void rom_xfer_http_ops(as_ops_t *ops, rom_client_t *c, const char *const *token) {
    C = c;
    TOK = token;
    ops->fetch_queue = h_queue;
    ops->fetch_chunk = h_chunk;
    ops->post_done = h_done;
    ops->upload_open = h_up_open;
    ops->upload_chunk = h_up_chunk;
    ops->upload_close = h_up_close;
    ops->fetch_req = h_req_fetch;
    ops->post_req = h_req_post;
}

bool rom_xfer_body(char *body, uint32_t *xfer_v, bool *xfer_seen, uint32_t *req_v, bool *req_seen, bool *standby) {
    static char obj[96];
    bool any = false;
    uint32_t v, sb;
    if (json_object(body, "xfer", obj, sizeof obj, false) && json_u32_strict(obj, "v", &v)) {
        *xfer_v = v; *xfer_seen = true; any = true;
        *standby = json_u32_strict(obj, "standby", &sb) && sb == 1;
    }
    if (json_object(body, "req", obj, sizeof obj, false) && json_u32_strict(obj, "v", &v)) {
        *req_v = v; *req_seen = true; any = true;
    }
    return any;
}
