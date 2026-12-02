// The webadf client for the `rom` device kind: see rom_client.h.
#include "rom_client.h"
#include "rom_psram.h"

#include <stdio.h>
#include <string.h>
#include "http.h"
#include "json_scan.h"
#include "rom_report.h"
#include "token_store.h"
#include "wf_log.h"

#define POLL_TIMEOUT_MS 30000   // the server holds a poll up to 25 s
#define READ_TIMEOUT_MS 15000
#define BODY_MAX        8192    // the poll body: a menu job with 32 images (args up to 6656, rom_client.h) and an
                                // `update` offer (~400 bytes) fit, with the rest, plus ~700 bytes of margin

typedef struct {
    char buf[BODY_MAX + 1];
    int len;
    bool truncated;
    bool interrupted;   // the transport's interrupted() hook ended the read
    bool answered;      // a byte of the response has been read (rc_answer_started)
} body_t;

static ROM_PSRAM_COMBO("rcbody") body_t s_body;   // (ROM_PSRAM_COMBO, not zeroed there: rc_init and every exchange clear it)
// A header the request in progress wants to see (rc_get_rom_ref: X-Rom-Sha256), installed on every attempt.
static void (*s_on_header)(void *ctx, const char *name, const char *val, int vlen);
static void *s_on_header_ctx;
static ROM_PSRAM_COMBO("rcreq") char s_req[RC_STATUS_MAX + 512];   // headers + the largest status body (ROM_PSRAM_COMBO: built before each use)
static bool s_no_retry;   // the request in progress is not sent again on a fresh connection (the server acts on it)
static ROM_PSRAM_COMBO("rcresp") http_resp_t s_resp;   // (http_resp_init before each exchange)

static void body_sink(void *ctx, const uint8_t *b, int n) {
    body_t *o = ctx;
    if (o->len + n > BODY_MAX) { o->truncated = true; n = BODY_MAX - o->len; }
    memcpy(o->buf + o->len, b, (size_t)n);
    o->len += n;
    o->buf[o->len] = 0;
}

void rc_init(rom_client_t *c, transport_t *t, const char *host, uint16_t port, const char *host_header) {
    memset(c, 0, sizeof *c);
    c->t = t;
    c->host = host;
    c->port = port;
    c->host_header = host_header;
    s_body.len = 0;   // (s_body is in PSRAM, not zeroed: nothing answered yet, rc_answer_started)
    s_body.truncated = s_body.interrupted = s_body.answered = false;
    s_body.buf[0] = 0;
}

// Writes all n bytes: a TLS write may take fewer than asked (one record at a time, transport_tls.c).
static bool write_all(transport_t *t, const uint8_t *b, uint32_t n) {
    while (n) {
        int w = t->write(t, b, n > 0x4000u ? 0x4000 : (int)n);
        if (w <= 0) return false;
        b += w;
        n -= (uint32_t)w;
    }
    return true;
}

// One request (the head in s_req, then body when not NULL) and its whole response, its body handed to sink (NULL:
// into s_body). A kept connection the server had closed meanwhile fails at once: that one is retried, once, on a
// fresh connection (transport.h, reused()).
static bool exchange_to(rom_client_t *c, int req_len, const uint8_t *body, uint32_t body_len, int timeout_ms,
                        void (*sink)(void *ctx, const uint8_t *b, int n), void *ctx, void (*restart)(void *ctx)) {
    for (int attempt = 0; attempt < 2; attempt++) {
        transport_t *t = c->t;
        s_body.len = 0;
        s_body.truncated = false;
        s_body.interrupted = false;
        s_body.answered = false;
        s_body.buf[0] = 0;
        if (restart) restart(ctx);
        http_resp_init(&s_resp);
        s_resp.on_header = s_on_header;
        s_resp.on_header_ctx = s_on_header_ctx;
        if (t->connect(t, c->host, c->port) < 0) return false;
        bool reused = t->reused && t->reused(t);
        bool ok = write_all(t, (const uint8_t *)s_req, (uint32_t)req_len) && (!body || write_all(t, body, body_len));
        static ROM_PSRAM_COMBO("rcchunk") uint8_t chunk[512];
        while (ok && !s_resp.body_complete) {
            int n = t->read(t, chunk, sizeof chunk, timeout_ms);
            if (n <= 0) { ok = false; s_body.interrupted = n == TRANSPORT_INTERRUPTED; break; }
            s_body.answered = true;
            if (!http_resp_feed(&s_resp, chunk, n, sink ? sink : body_sink, sink ? ctx : &s_body)) { ok = false; break; }
        }
        bool keep = ok && s_resp.has_explicit_framing && !s_resp.connection_close && !s_resp.extra_after_complete;
        if (keep) t->close(t);
        else if (t->abandon) t->abandon(t);
        else t->close(t);
        if (ok) { c->http_status = (uint32_t)s_resp.status; return true; }
        if (!reused || s_resp.status || s_body.interrupted || s_no_retry) return false;   // a fresh connection failed, an answer came and broke, or not to be sent twice
    }
    return false;
}

bool rc_answer_started(void) { return s_body.answered; }

static bool exchange(rom_client_t *c, int req_len, int timeout_ms) {
    return exchange_to(c, req_len, NULL, 0, timeout_ms, NULL, NULL, NULL);
}

static void json_escape(char *out, size_t cap, const char *s) {
    size_t o = 0;
    for (; *s && o + 7 < cap; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') { out[o++] = '\\'; out[o++] = (char)ch; }
        else if (ch < 0x20) o += (size_t)snprintf(out + o, cap - o, "\\u%04x", ch);
        else out[o++] = (char)ch;
    }
    out[o] = 0;
}

rc_result_t rc_register(rom_client_t *c, const char *pairing_code, const char *fw_version, const char *mac,
                        const char *tail) {
    if (!pairing_code || !pairing_code[0]) return RC_BAD_CODE;
    static char code[80], ver[40], mac_e[32], body[288];
    json_escape(code, sizeof code, pairing_code);
    json_escape(ver, sizeof ver, fw_version);
    json_escape(mac_e, sizeof mac_e, mac);
    int bn = snprintf(body, sizeof body,
                      "{\"pairingCode\":\"%s\",\"firmwareVersion\":\"%s\",\"macAddress\":\"%s\",\"kind\":\"rom\"%s}", code,
                      ver, mac_e, tail ? tail : "");
    if (bn < 0 || bn >= (int)sizeof body) return RC_RETRY;
    int n = http_build_request(s_req, sizeof s_req, "POST", "/api/device/register", c->host_header, NULL, body);
    if (n < 0 || !exchange(c, n, READ_TIMEOUT_MS) || s_body.truncated) return RC_RETRY;
    if (s_resp.status != 200) {
        char err[32];
        bool bad = s_resp.status == 400 && json_str(s_body.buf, "error", err, sizeof err) &&
                   !strcmp(err, "invalid_or_used_code");
        wf_logf(WF_WARN, "register: HTTP %d%s", s_resp.status, bad ? " (pairing code refused)" : "");
        return bad ? RC_BAD_CODE : RC_RETRY;
    }
    static char token[TOKEN_STORE_MAX_LEN + 1];
    bool ok = json_str(s_body.buf, "token", token, sizeof token) && token[0] && token_store_save(token);
    memset(token, 0, sizeof token);
    memset(&s_body, 0, sizeof s_body);
    return ok ? RC_OK : RC_RETRY;
}

static rc_result_t common_status(int status, const char *body) {
    if (status == 401) return RC_HALTED;
    if (status == 404 && strstr(body, "device_not_found")) return RC_HALTED;
    return RC_RETRY;
}

void rc_take_job(char *body, rc_job_t *job) {
    memset(job, 0, sizeof *job);
    static ROM_PSRAM_COMBO("rcjob") char obj[BODY_MAX + 1];   // (ROM_PSRAM_COMBO, not zeroed there: read only where json_object filled it)
    if (json_has(body, "romJob") && !json_is_null(body, "romJob")) {
        uint32_t seq;
        if (!json_object(body, "romJob", obj, sizeof obj, true) || !json_u32_strict(obj, "seq", &seq) ||
            seq == 0 || seq > 0x7fffffffu) {
            wf_logf(WF_WARN, "poll: a romJob without a seq (or too big to read): not run");
            memset(job, 0, sizeof *job);
            job->seq = -1;   // still a job: it comes again at once, so the caller must not poll straight back
        } else if (!json_str(obj, "kind", job->kind, sizeof job->kind) ||
                   !json_object(obj, "args", job->args, sizeof job->args, false)) {
            // Its seq is known: the runner refuses it ("bad job") and it is acked like any other.
            wf_logf(WF_WARN, "poll: romJob %lu doesn't parse (or doesn't fit)", (unsigned long)seq);
            // A menu job's args that can't be taken whole are too big for a valid menu (the web sends well-formed JSON):
            // say so, rather than "bad job".
            bool big = json_str(obj, "kind", job->kind, sizeof job->kind) && !strcmp(job->kind, "menu") &&
                       json_has(obj, "args");
            memset(job, 0, sizeof *job);
            job->seq = (int)seq;
            if (big) { memcpy(job->kind, "menu", 5); job->args_too_big = true; }
        } else {
            job->seq = (int)seq;
        }
    }
}

rc_result_t rc_poll(rom_client_t *c, const char *token, uint32_t since, uint32_t rom_ack, uint32_t boot,
                    const rom_poll_xfer_t *x, rc_job_t *job) {
    char path[ROM_POLL_PATH_MAX];
    memset(job, 0, sizeof *job);
    int plen = rom_poll_path(path, sizeof path, since, rom_ack, boot, x);
    if (plen < 0) return RC_RETRY;
    // &romNetAck=4294967295 (21) after the worst path (150): 171, inside ROM_POLL_PATH_MAX.
    if (c->net_param) {
        int k = snprintf(path + plen, sizeof path - (size_t)plen, "&romNetAck=%lu", (unsigned long)c->net_ack);
        if (k < 0 || k >= (int)sizeof path - plen) return RC_RETRY;
    }
    int n = http_build_request(s_req, sizeof s_req, "GET", path, c->host_header, token, NULL);
    if (n < 0) return RC_RETRY;
    if (!exchange(c, n, POLL_TIMEOUT_MS)) return s_body.interrupted ? RC_INTERRUPTED : RC_RETRY;
    if (s_resp.status == 204) return RC_IDLE;
    if (s_resp.status != 200) return common_status(s_resp.status, s_body.buf);
    if (s_body.truncated) { wf_logf(WF_WARN, "poll: body over %d bytes: refused", BODY_MAX); return RC_RETRY; }
    // The job first, blanked out of the body, so the flat lookups below can't see keys inside its args.
    rc_take_job(s_body.buf, job);
    if (c->on_body) c->on_body(c->on_body_ctx, s_body.buf);   // the update offer out, before the flat lookups
    if (!json_u32(s_body.buf, "version", &c->version)) return RC_RETRY;
    return RC_OK;
}

rc_result_t rc_status(rom_client_t *c, const char *token, const char *json) {
    int n = http_build_request(s_req, sizeof s_req, "POST", "/api/device/status", c->host_header, token, json);
    if (n < 0 || !exchange(c, n, READ_TIMEOUT_MS)) return RC_RETRY;
    if (s_resp.status / 100 == 2) return RC_OK;
    return common_status(s_resp.status, s_body.buf);
}

// --- ROM images (WROM containers) ---

typedef struct {
    uint8_t *buf;
    uint32_t cap, len;
    bool over;
} bytes_t;

// Only a 200's body is kept (an error's JSON goes to s_body, for the log).
static void bytes_sink(void *ctx, const uint8_t *b, int n) {
    bytes_t *o = ctx;
    if (s_resp.status != 200) { body_sink(&s_body, b, n); return; }
    if (o->over || (uint32_t)n > o->cap - o->len) { o->over = true; return; }
    memcpy(o->buf + o->len, b, (size_t)n);
    o->len += (uint32_t)n;
}

static void bytes_restart(void *ctx) {
    bytes_t *o = ctx;
    o->len = 0;
    o->over = false;
}

// GET path: a WROM container into buf (what names it, for the log: label).
static rc_result_t get_wrom(rom_client_t *c, const char *token, const char *path, const char *label, uint8_t *buf,
                            uint32_t cap, uint32_t *len) {
    *len = 0;
    int n = http_build_request(s_req, sizeof s_req, "GET", path, c->host_header, token, NULL);
    if (n < 0) return RC_RETRY;
    static bytes_t o;
    o.buf = buf;
    o.cap = cap;
    if (!exchange_to(c, n, NULL, 0, READ_TIMEOUT_MS, bytes_sink, &o, bytes_restart) || !s_resp.body_complete)
        return RC_RETRY;
    if (s_resp.status != 200) {
        wf_logf(WF_WARN, "rom %s: HTTP %d %.80s", label, s_resp.status, s_body.buf);
        return common_status(s_resp.status, s_body.buf);
    }
    if (o.over) { wf_logf(WF_WARN, "rom %s: over %lu bytes", label, (unsigned long)cap); return RC_RETRY; }
    *len = o.len;
    return RC_OK;
}

// --- this board's own firmware ---

typedef struct {
    void (*sink)(void *ctx, const uint8_t *b, int n);
    void (*restart)(void *ctx);
    void *ctx;
} fw_sink_t;

// Only a 200's body goes to the stage (an error's JSON to s_body, for the log).
static void fw_sink(void *ctx, const uint8_t *b, int n) {
    fw_sink_t *o = ctx;
    if (s_resp.status != 200) { body_sink(&s_body, b, n); return; }
    o->sink(o->ctx, b, n);
}

static void fw_restart(void *ctx) {
    fw_sink_t *o = ctx;
    if (o->restart) o->restart(o->ctx);
}

int rc_get_firmware(rom_client_t *c, const char *token, const char *version,
                    void (*sink)(void *ctx, const uint8_t *b, int n), void (*restart)(void *ctx), void *ctx) {
    char path[96];
    int pn = snprintf(path, sizeof path, "/api/device/firmware/%s", version);
    if (pn < 0 || pn >= (int)sizeof path) return -1;
    int n = http_build_request(s_req, sizeof s_req, "GET", path, c->host_header, token, NULL);
    if (n < 0) return -1;
    static fw_sink_t o;
    o.sink = sink;
    o.restart = restart;
    o.ctx = ctx;
    if (!exchange_to(c, n, NULL, 0, READ_TIMEOUT_MS, fw_sink, &o, fw_restart) || !s_resp.body_complete) {
        wf_logf(WF_WARN, "fw: download %s broke off (HTTP %d)", version, s_resp.status);
        return -1;
    }
    if (s_resp.status != 200) wf_logf(WF_WARN, "fw: download %s: HTTP %d %.80s", version, s_resp.status, s_body.buf);
    return s_resp.status;
}

rc_result_t rc_get_rom(rom_client_t *c, const char *token, const char *sha256, uint8_t *buf, uint32_t cap,
                       uint32_t *len) {
    char path[96], label[16];
    snprintf(path, sizeof path, "/api/device/rom/%s", sha256);
    snprintf(label, sizeof label, "%.12s", sha256);
    return get_wrom(c, token, path, label, buf, cap, len);
}

static bool ci_same(const char *a, const char *b) {
    for (; *a && *b; a++, b++) {
        char x = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a, y = *b >= 'A' && *b <= 'Z' ? (char)(*b + 32) : *b;
        if (x != y) return false;
    }
    return !*a && !*b;
}

// X-Rom-Sha256 into ctx (65 bytes): 64 characters, else "" (the caller's check then refuses the image).
static void sha_header(void *ctx, const char *name, const char *val, int vlen) {
    char *out = ctx;
    if (!ci_same(name, "x-rom-sha256")) return;
    if (vlen == 64) { memcpy(out, val, 64); out[64] = 0; }
    else out[0] = 0;
}

rc_result_t rc_get_rom_ref(rom_client_t *c, const char *token, uint32_t crc, uint32_t size, uint8_t *buf, uint32_t cap,
                           uint32_t *len, char sha256[65]) {
    char path[96], label[24];
    snprintf(path, sizeof path, "/api/device/rom/by-ref/%08lx-%lu", (unsigned long)crc, (unsigned long)size);
    snprintf(label, sizeof label, "%08lx-%lu", (unsigned long)crc, (unsigned long)size);
    sha256[0] = 0;
    s_on_header = sha_header;
    s_on_header_ctx = sha256;
    rc_result_t r = get_wrom(c, token, path, label, buf, cap, len);
    s_on_header = NULL;
    s_on_header_ctx = NULL;
    return r;
}

rc_result_t rc_get_rom_part(rom_client_t *c, const char *token, const char *sha256, uint32_t crc, uint32_t size,
                            uint32_t offset, uint32_t length, uint8_t *buf, uint32_t cap, uint32_t *got,
                            char sha_out[65]) {
    char path[160], label[40];
    if (sha256) {
        snprintf(path, sizeof path, "/api/device/rom/%s?offset=%lu&length=%lu", sha256, (unsigned long)offset,
                 (unsigned long)length);
        snprintf(label, sizeof label, "%.12s@%lu", sha256, (unsigned long)offset);
        return get_wrom(c, token, path, label, buf, cap, got);
    }
    snprintf(path, sizeof path, "/api/device/rom/by-ref/%08lx-%lu?offset=%lu&length=%lu", (unsigned long)crc,
             (unsigned long)size, (unsigned long)offset, (unsigned long)length);
    snprintf(label, sizeof label, "%08lx-%lu@%lu", (unsigned long)crc, (unsigned long)size, (unsigned long)offset);
    sha_out[0] = 0;
    s_on_header = sha_header;
    s_on_header_ctx = sha_out;
    rc_result_t r = get_wrom(c, token, path, label, buf, cap, got);
    s_on_header = NULL;
    s_on_header_ctx = NULL;
    return r;
}

rc_result_t rc_get_library(rom_client_t *c, const char *token, uint32_t offset, uint32_t limit, const char **body) {
    char path[96];
    *body = NULL;
    snprintf(path, sizeof path, "/api/device/rom/library?offset=%lu&limit=%lu", (unsigned long)offset,
             (unsigned long)limit);
    int n = http_build_request(s_req, sizeof s_req, "GET", path, c->host_header, token, NULL);
    if (n < 0 || !exchange(c, n, READ_TIMEOUT_MS) || !s_resp.body_complete) return RC_RETRY;
    if (s_resp.status != 200) {
        wf_logf(WF_WARN, "rom library %lu+%lu: HTTP %d %.80s", (unsigned long)offset, (unsigned long)limit,
                s_resp.status, s_body.buf);
        return common_status(s_resp.status, s_body.buf);
    }
    if (s_body.truncated) {
        wf_logf(WF_WARN, "rom library %lu+%lu: over %d bytes", (unsigned long)offset, (unsigned long)limit, BODY_MAX);
        return RC_RETRY;
    }
    *body = s_body.buf;
    return RC_OK;
}

rc_result_t rc_put_rom(rom_client_t *c, const char *token, const uint8_t *wrom, uint32_t len) {
    int n = http_build_head(s_req, sizeof s_req, "POST", "/api/device/rom-upload", c->host_header, token,
                            "application/octet-stream", (int)len);
    if (n < 0 || !exchange_to(c, n, wrom, len, READ_TIMEOUT_MS, NULL, NULL, NULL) || !s_resp.body_complete)
        return RC_RETRY;
    if (s_resp.status / 100 == 2) return RC_OK;
    wf_logf(WF_WARN, "rom-upload: HTTP %d %.80s", s_resp.status, s_body.buf);
    return common_status(s_resp.status, s_body.buf);
}

rc_result_t rc_put_rom_part(rom_client_t *c, const char *token, const uint8_t *part, uint32_t off, uint32_t len,
                            uint32_t total, const char *sha_hex) {
    if (len == 0 || len > RC_ROM_PART_MAX || off + len > total || strlen(sha_hex) != 64) return RC_RETRY;
    char path[160];
    snprintf(path, sizeof path, "/api/device/rom-upload?offset=%lu&total=%lu&sha256=%s", (unsigned long)off,
             (unsigned long)total, sha_hex);
    int n = http_build_head(s_req, sizeof s_req, "POST", path, c->host_header, token, "application/octet-stream", (int)len);
    if (n < 0 || !exchange_to(c, n, part, len, READ_TIMEOUT_MS, NULL, NULL, NULL) || !s_resp.body_complete)
        return RC_RETRY;
    if (s_resp.status / 100 == 2) return RC_OK;
    wf_logf(WF_WARN, "rom-upload part %lu+%lu: HTTP %d %.80s", (unsigned long)off, (unsigned long)len, s_resp.status,
            s_body.buf);
    return common_status(s_resp.status, s_body.buf);
}

// --- Transfer over romnet (rom_client.h) ---

typedef struct { uint8_t *buf; uint32_t cap, len; } cut_t;
static void cut_sink(void *ctx, const uint8_t *b, int n) {   // the first cap bytes; the rest counted, not kept
    cut_t *o = ctx;
    for (int i = 0; i < n; i++, o->len++) if (o->len < o->cap) o->buf[o->len] = b[i];
}
static void cut_restart(void *ctx) { ((cut_t *)ctx)->len = 0; }

static int get_cut(rom_client_t *c, const char *token, const char *path, uint8_t *buf, uint32_t cap, bool retryable,
                   uint32_t *len) {
    int n = http_build_request(s_req, sizeof s_req, "GET", path, c->host_header, token, NULL);
    if (n < 0) return -1;
    static cut_t o;
    o.buf = buf;
    o.cap = cap;
    s_no_retry = !retryable;
    bool ok = exchange_to(c, n, NULL, 0, READ_TIMEOUT_MS, cut_sink, &o, cut_restart);
    s_no_retry = false;
    if (!ok || !s_resp.body_complete) return -1;
    *len = o.len;
    return s_resp.status;
}

int rc_get_text(rom_client_t *c, const char *token, const char *path, char *buf, int cap, bool retryable) {
    if (!buf || cap <= 0) return -1;
    uint32_t len;
    int st = get_cut(c, token, path, (uint8_t *)buf, (uint32_t)cap, retryable, &len);
    if (st != 200 || len > (uint32_t)cap) return -1;
    return (int)len;
}

int rc_get_exact(rom_client_t *c, const char *token, const char *path, uint8_t *buf, uint32_t len) {
    if (!buf || !len) return -1;
    uint32_t got;
    int st = get_cut(c, token, path, buf, len, true, &got);
    if (st < 0) return -1;
    if (st != 200) return -st;
    return got == len ? (int)len : -1;   // exactly what was asked: a longer body was cut above, never written past buf
}

int rc_post(rom_client_t *c, const char *token, const char *path, const char *content_type, const uint8_t *body,
            uint32_t n, char *resp, int cap) {
    if (resp && cap > 0) resp[0] = 0;
    int hn = http_build_head(s_req, sizeof s_req, "POST", path, c->host_header, token, content_type, (int)n);
    if (hn < 0) return -1;
    s_no_retry = true;
    bool ok = exchange_to(c, hn, n ? body : NULL, n, READ_TIMEOUT_MS, NULL, NULL, NULL);
    s_no_retry = false;
    if (resp && cap > 0) snprintf(resp, (size_t)cap, "%s", s_body.buf);
    if (!ok || !s_resp.body_complete) return -1;
    return s_resp.status;
}
