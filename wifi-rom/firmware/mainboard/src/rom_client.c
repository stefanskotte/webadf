// The webadf client for the `rom` device kind: see rom_client.h.
#include "rom_client.h"

#include <stdio.h>
#include <string.h>
#include "http.h"
#include "json_scan.h"
#include "token_store.h"
#include "wf_log.h"

#define POLL_TIMEOUT_MS 30000   // the server holds a poll up to 25 s
#define READ_TIMEOUT_MS 15000
#define BODY_MAX        2048

typedef struct {
    char buf[BODY_MAX + 1];
    int len;
    bool truncated;
} body_t;

static body_t s_body;
static char s_req[1024];
static http_resp_t s_resp;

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
}

// One request and its whole response into s_body. A kept connection the server had closed meanwhile fails
// at once: that one is retried, once, on a fresh connection (transport.h, reused()).
static bool exchange(rom_client_t *c, int req_len, int timeout_ms) {
    for (int attempt = 0; attempt < 2; attempt++) {
        transport_t *t = c->t;
        s_body.len = 0;
        s_body.truncated = false;
        s_body.buf[0] = 0;
        http_resp_init(&s_resp);
        if (t->connect(t, c->host, c->port) < 0) return false;
        bool reused = t->reused && t->reused(t);
        bool ok = t->write(t, (const uint8_t *)s_req, req_len) == req_len;
        static uint8_t chunk[512];
        while (ok && !s_resp.body_complete) {
            int n = t->read(t, chunk, sizeof chunk, timeout_ms);
            if (n <= 0) { ok = false; break; }
            if (!http_resp_feed(&s_resp, chunk, n, body_sink, &s_body)) { ok = false; break; }
        }
        bool keep = ok && s_resp.has_explicit_framing && !s_resp.connection_close && !s_resp.extra_after_complete;
        if (keep) t->close(t);
        else if (t->abandon) t->abandon(t);
        else t->close(t);
        if (ok) { c->http_status = (uint32_t)s_resp.status; return true; }
        if (!reused || s_resp.status) return false;   // a fresh connection failed, or an answer came and broke
    }
    return false;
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

rc_result_t rc_register(rom_client_t *c, const char *pairing_code, const char *fw_version, const char *mac) {
    if (!pairing_code || !pairing_code[0]) return RC_BAD_CODE;
    static char code[80], ver[40], mac_e[32], body[256];
    json_escape(code, sizeof code, pairing_code);
    json_escape(ver, sizeof ver, fw_version);
    json_escape(mac_e, sizeof mac_e, mac);
    snprintf(body, sizeof body, "{\"pairingCode\":\"%s\",\"firmwareVersion\":\"%s\",\"macAddress\":\"%s\",\"kind\":\"rom\"}",
             code, ver, mac_e);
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

rc_result_t rc_poll(rom_client_t *c, const char *token, uint32_t since, uint32_t *version, rc_desired_t *d) {
    char path[64];
    snprintf(path, sizeof path, "/api/device/poll?since=%lu", (unsigned long)since);
    int n = http_build_request(s_req, sizeof s_req, "GET", path, c->host_header, token, NULL);
    if (n < 0 || !exchange(c, n, POLL_TIMEOUT_MS)) return RC_RETRY;
    if (s_resp.status == 204) return RC_IDLE;
    if (s_resp.status != 200) return common_status(s_resp.status, s_body.buf);
    if (s_body.truncated || !json_u32(s_body.buf, "version", version)) return RC_RETRY;
    memset(d, 0, sizeof *d);
    static char obj[BODY_MAX + 1];
    if (json_is_null(s_body.buf, "desired") || !json_object(s_body.buf, "desired", obj, sizeof obj, true))
        return RC_OK;   // nothing chosen: keep serving what is there
    // A ROM answer has a size and a bus width; anything else (a floppy-shaped desired, from a server that
    // doesn't know this board is a ROM board yet) is not acted on.
    if (!json_str(obj, "sha256", d->sha256, sizeof d->sha256) || !json_u32(obj, "size", &d->size) ||
        !json_u32(obj, "bus", &d->bus)) {
        wf_logf(WF_WARN, "poll: version %lu has a desired that isn't a ROM: ignored", (unsigned long)*version);
        return RC_OK;
    }
    json_str(obj, "romId", d->rom_id, sizeof d->rom_id);
    json_str(obj, "label", d->label, sizeof d->label);
    d->present = true;
    return RC_OK;
}

rc_result_t rc_status(rom_client_t *c, const char *token, const char *json) {
    int n = http_build_request(s_req, sizeof s_req, "POST", "/api/device/status", c->host_header, token, json);
    if (n < 0 || !exchange(c, n, READ_TIMEOUT_MS)) return RC_RETRY;
    if (s_resp.status / 100 == 2) return RC_OK;
    return common_status(s_resp.status, s_body.buf);
}
