// The §10 poll loop. See device_client.h for the file-wide rule (no SDK or
// lwIP headers here) and docs/superpowers/specs/2026-08-30-device-firmware-
// protocol-design.md §2 for the two things this file must never do:
//
//   1. An eject nobody asked for -- a timeout, a 5xx, a dropped connection,
//      or a deleted device row must never change what is mounted. Only an
//      explicit `desired: null` ejects.
//   2. A diskless gap -- never release the current disk before a
//      replacement is fetched and verified.
//
// Every dispatch branch below resolves failures towards "touch nothing"
// rather than towards "clear the mount", specifically because of rule 1.
#include "device_client.h"
#include "join_log.h"
#include "write_back.h"
#include "wf_log.h"
#include "http.h"
#include "json_scan.h"
#include "psram_image.h"
#include "image_loader.h"
#include "token_store.h"
#include "nfc_tag.h"
#include "display_layout.h"   // pure: LAYOUT_BLOB_MAX, panel_t
#include "i2c_scan.h"
#include <string.h>
#include <stdio.h>

// Generous for a GET line plus Host/Authorization headers to either the
// poll or the image endpoint (the sha256 in the image path is 64 hex
// chars); nowhere near HTTP_MAX_BODY_BYTES.
// Raised from 256 for OLED layouts' &displayAck= (the poll path's worst case
// went from 51 to 73). With a real token (wadf_ + 43 base64url = 48 bytes,
// src/lib/device-token.ts) and WEBADF_HOST, the worst poll request is 211
// bytes; but token_store accepts up to TOKEN_STORE_MAX_LEN (127), and at that
// length the worst poll request is 290 -- already 268 before this change, so
// 256 silently could not carry the longest token the store would hand it.
// 320 covers it; the buffers using this are static, so the cost is .bss.
// &driveAck=4294967295 (DF1 setting, Phase 3) adds 20: 290 + 20 = 310 worst,
// so 352. &df1Ack=4294967295 (DF1 any disk, 1.12.0) adds 18: 328, still inside; &netPick=1 (1.12.1) adds 10: 338.
// A 63-character override host and `:65535` add up to 52 over the default host: 338 + 52 = 390 (1.13.0), so 416.
// The other users of this size, at a 69-byte Host value and a 127-char token: the image fetch
// (/api/device/image/net/<64 hex>) is 355, the firmware fetch (a 64-char version) 354, the display fetch 288.
// &xferAck=4294967295&rx=u (fw 1.14.0, PaulaNET Phase 4) adds 25: 415, so 448.
#define DC_REQ_BUF_BYTES  448
// The poll's own request buffer (fw 1.22.0): &reqAck=4294967295&rxv=3&browse=1 adds 33 to the worst poll request
// (435 with &boot=ffffffff&ota=1), 468, so 480. Only the poll carries it: the other DC_REQ_BUF_BYTES users keep 448.
// &write=1 (fw 1.23.0) adds 8: 476, still inside 480.
// &wifiAck=4294967295 (Wi-Fi networks, 2026-11-15) adds 19: 495, so 512.
// Recounted for quick boot (2026-12-01) from the path rather than carried forward: &origAck= (19) and &xferStandby=1
// (14) had already taken the worst path to 259, and the worst request -- 73 bytes of request line and headers, a
// 69-byte Host (a 63-character override and :65535), a 127-character token (TOKEN_STORE_MAX_LEN) -- to 528, past 512.
// &qb=<64 hex>&qbAck=4294967295&qbOn=1&qbT=4294967295.4294967295 adds 118: path 377, request 646, so 672.
#if WF_ROM_HOST
// The combined board's poll also carries &romAck=4294967295&romBoot=ffffffff (36): 646 + 36 = 682, so 704.
#define DC_POLL_REQ_BYTES 704
#else
#define DC_POLL_REQ_BYTES 672
#endif
// Quick boot's parameters (dc_qb_params): qb=<64 hex>&qbAck=4294967295&qbOn=1&qbT=4294967295.4294967295 is 117.
#define DC_QB_PARAMS_MAX 117
// One path buffer for the leaf requests that build a path from an argument -- the image fetch, the firmware fetch,
// a send chunk, a send's done -- which never nest (each builds its request, exchanges, returns; none calls another,
// and nothing on another core calls any). It was one static each, 4 x 448 B; sharing it is what keeps .bss from
// growing for the Wi-Fi networks work (review of 3bf330b2, M8; ruling F2: .bss may not grow). The poll keeps its own.
static char s_leaf_path[DC_REQ_BUF_BYTES];
// DC_POLL_BODY_BYTES moved to device_client.h so a test can name it -- see
// the note there. A budget a test cannot name is a budget checked by hand.
// 512 was never under load before the image fetch: every other response on
// this device is a few hundred bytes of poll JSON. At 2 MB it means ~4,000
// read calls, each taking the lwIP lock, memcpy'ing and crediting the window.
#define DC_READ_CHUNK_BYTES 4096

// The status buffer budgets moved to device_client.h, so that
// test_status_body_fits_at_maximum can name them. A budget a test cannot
// name is a budget that gets checked by hand, which is how this body came to
// sit ~16 bytes below its own limit unnoticed.
#define DC_STATUS_PATH        "/api/device/status"

// Registration (spec §7): pairingCode, firmwareVersion, macAddress -- all
// short, firmware-authored or compile-time values, so a generous fixed
// size costs nothing and avoids a second round of hand-counted-length bugs.
#define DC_REGISTER_PATH      "/api/device/register"
#define DC_REGISTER_BODY_BYTES 384
// The register request carries Host: but no Authorization. Worst body: 55 bytes of keys + 79 escaped pairing
// code + 64 version + 31 MAC + 29 updateProtocol tail = 258; headers with a 69-byte Host value (63-char host +
// ":65535", 52 over the default) = 36 + 77 + 21 + 24 + 2 = 160; 418 <= 512 (1.13.0), so it is not raised.
#define DC_REGISTER_REQ_BYTES  512
// The register response is a small, fixed-shape JSON object ({token,
// deviceId, name}); reuses dc_body_buf_t/DC_POLL_BODY_BYTES below rather
// than a dedicated buffer.

typedef struct {
    char buf[DC_POLL_BODY_BYTES];
    int  len;
    // Set the moment a single byte of body is dropped for want of room.
    // Never reset by this sink -- the owner clears it when it resets `len`.
    bool truncated;
} dc_body_buf_t;

#if WF_ROM_HOST
// The combined board's poll body (dc_set_rom: the caller's PSRAM buffer, DC_POLL_BODY_COMBO_BYTES): the same rules as
// dc_body_sink, a buffer of the caller's size.
typedef struct {
    char *buf;
    int cap, len;
    bool truncated;
} dc_xbody_t;
static void dc_xbody_sink(void *ctx, const uint8_t *b, int n) {
    dc_xbody_t *body = ctx;
    if (n <= 0) return;
    int space = body->cap - 1 - body->len;
    if (space <= 0) { body->truncated = true; return; }
    int take = n < space ? n : space;
    if (take < n) body->truncated = true;
    memcpy(body->buf + body->len, b, (size_t)take);
    body->len += take;
    body->buf[body->len] = '\0';
}

// Bytes of the answer read so far in the exchange in progress (dc_answer_started).
static volatile int s_answer_bytes;
bool dc_answer_started(void) { return s_answer_bytes > 0; }
void dc_set_rom(device_client_t *c, const dc_rom_hooks_t *h) { c->_rom = h; }
#endif

static void dc_body_sink(void *ctx, const uint8_t *b, int n) {
    dc_body_buf_t *body = ctx;
    if (n <= 0) return;
    int space = (int)sizeof(body->buf) - 1 - body->len;
    if (space <= 0) { body->truncated = true; return; }
    int take = n < space ? n : space;
    if (take < n) body->truncated = true;
    memcpy(body->buf + body->len, b, (size_t)take);
    body->len += take;
    body->buf[body->len] = '\0';
}

// Used for every exchange whose body this layer has no use for keeping
// (the status report's response, and the image endpoint's body on any
// non-200 status -- an error JSON payload, not track data). What this
// layer checks regardless of whether bytes are kept is only whether the
// full body arrived; dc_fetch_image is what turns that into a
// publish-or-not decision for the slot.
static void dc_discard_sink(void *ctx, const uint8_t *b, int n) {
    (void)ctx; (void)b; (void)n;
}

// The image endpoint's 200 body IS track data, and there is nowhere near
// enough SRAM to buffer a whole image (up to ~2 MB, psram_image.h) before
// parsing it -- so unlike dc_body_sink above, this feeds bytes straight
// into image_loader.c's incremental parser as dc_exchange's read loop
// hands them over, chunk by chunk, writing directly into the PSRAM slot
// image_parse_begin() was pointed at. Harmless to feed on a non-200 status
// too (a small error body will not parse as a WFMF header and the parser
// state is simply never asked for a verdict via image_parse_end() in that
// case), so dc_fetch_image uses this sink unconditionally rather than
// switching on the status after the fact.
// Reset by dc_fetch_image before each attempt. 16 KB granularity was what
// diagnosed the 3z stall -- it is the only way to tell a transfer that STOPS
// DEAD from one that merely crawls, since both reach the caller as a read that
// eventually times out. Dialled back to 256 KB now that the stall is fixed: at
// 16 KB a healthy fetch printed ~124 lines in under four seconds, which is a
// smaller version of exactly the mistake 3x records. Eight lines still show
// throughput and still localise a stall to within 256 KB, which is enough to
// know to put it back.
static long g_img_got;
static long g_img_next;
// The in-flight response, so dc_image_sink can read the Content-Length that
// the header parser recorded. Safe to read from the sink and nowhere else:
// http.c only starts calling the body sink after start_body_phase(), which
// runs once the headers are complete, so the field is final by then. Points
// at dc_fetch_into's own `static` response (shared by the swap fetch and the
// preload), whose storage outlives the call.
static const http_resp_t *g_img_resp;
static uint32_t g_img_t0;   // fetch start, for the throughput line
// True for a preload: the sink still times and logs the transfer, but emits no
// progress observations -- the OLED shows the mounted disk, not a background
// fetch nobody asked to watch. Set by dc_fetch_into before every transfer.
static bool g_img_quiet;
static uint32_t g_ms_read;  // ms inside transport read (network + TLS decrypt)
static uint32_t g_ms_feed;  // ms inside http parse + sink (PSRAM writes)

// ---------------------------------------------------------------------
// Observations. `obs` is file-static for the reason every large buffer here
// is (see the STACK note below): core1 runs on a 2 KB stack shared with the
// whole mbedTLS handshake, and ~90 bytes of struct per call is not free at
// that size. Safe because no dc_* function re-enters another, which the
// re-entrancy note below establishes for exactly this kind of sharing.
static dc_obs_t obs;

static void dc_emit(device_client_t *c, dc_obs_kind_t kind,
                    uint32_t got, uint32_t total) {
    if (!c->_obs) return;
    memset(&obs, 0, sizeof obs);
    obs.kind = kind;
    snprintf(obs.title, sizeof obs.title, "%s", c->_fetch_title);
    snprintf(obs.label, sizeof obs.label, "%s", c->_fetch_label);
    obs.disk_no    = c->_fetch_disk_no;
    obs.disk_count = c->_fetch_disk_count;
    obs.got        = got;
    obs.total      = total;
    c->_obs(c->_obs_ctx, &obs);
}

void dc_set_observer(device_client_t *c, dc_observe_fn fn, void *ctx) {
    c->_obs = fn;
    c->_obs_ctx = ctx;
    c->_fetch_pct = -1;
}

static void dc_image_sink(void *ctx, const uint8_t *b, int n) {
    // The clock starts on the FIRST BODY BYTE, not at dc_fetch_image entry:
    // otherwise the ~1-3 s DNS + TCP + TLS handshake is averaged into the
    // transfer rate and a throughput change is impossible to read.
    if (g_img_got == 0 && ctx) g_img_t0 = ((device_client_t *)ctx)->now();
    image_parse_feed(b, n);
    g_img_got += n;
    if (g_img_got >= g_img_next) {
        wf_logf(WF_INFO, "fetch: %ld KB", g_img_got / 1024);
        g_img_next = g_img_got + 262144;
    }
    // Throttled to whole percent changes. This sink runs once per 4 KB read,
    // so ~500 times for a 2 MB image; an observation per call would be ~400
    // wasted publishes, all of them rendering the identical frame.
    if (ctx && !g_img_quiet) {
        device_client_t *c = ctx;
        uint32_t total = (g_img_resp && g_img_resp->content_length > 0)
                       ? (uint32_t)g_img_resp->content_length : 0u;
        int pct = total ? (int)((uint64_t)g_img_got * 100u / total) : -1;
        if (pct != c->_fetch_pct) {
            c->_fetch_pct = pct;
            dc_emit(c, DC_OBS_FETCH_PROGRESS, (uint32_t)g_img_got, total);
        }
    }
}

// ---------------------------------------------------------------------
// STACK: why every large buffer below is `static`.
//
// Core 1 runs on a 2 KB stack (.stack1_dummy lives in the 4 KB SCRATCH_X
// bank, so PICO_CORE1_STACK_SIZE cannot simply be raised past 4 KB), and
// the cyw43 threadsafe-background IRQ runs lwIP + the whole mbedTLS
// handshake on that SAME stack, on top of whatever this file is doing.
// Measured on the built ELF, the request buffers in dc_step,
// dc_report_status, dc_register and dc_exchange were together worth
// ~2.7 KB of frame before the IRQ chain was even counted -- past the limit
// on the very first poll, into the top of the newlib heap where mbedTLS's
// record buffers live, with no fault to show for it. See
// .superpowers/sdd/2026-08-30-device-firmware-protocol/final-fix-report.md
// for the before/after measurement.
//
// Moving them to static storage is sound ONLY because none of these
// functions is re-entrant. The full argument, which must be re-checked
// before adding any call site:
//
//   * Everything here runs on core 1 and only on core 1 (main.c launches
//     core1_main and nothing else calls into this file). There is no RTOS,
//     no thread, and no second caller -- so "single-threaded" is a
//     property of the whole file, not of one function.
//   * These functions never call each other in a cycle. The only call graph
//     is  core1_main -> dc_step -> dc_handle_poll_body -> dc_fetch_image ->
//     dc_exchange,  core1_main -> dc_report_status -> dc_exchange,
//     core1_main -> dc_register -> dc_exchange, core1_main -> fw_update ->
//     dc_fetch_firmware -> dc_exchange, core1_main -> up_step -> dc_post ->
//     dc_exchange (uploader.c, Task 5: one dirty track at a time), and its
//     close counterpart, core1_main -> up_step -> (sha256_*,
//     psram_image_read, mfm_decode_track_r, psram_image_track_data) ->
//     dc_post -> dc_exchange (uploader.c, Task 6: hashes the whole image,
//     then posts the digest -- psram_image_track_data is the HD track's
//     read, HD writes spec §4.4: no decode, no copy, a pointer straight
//     into PSRAM), and the NFC pair, core1_main -> dc_tap /
//     dc_tap_write_report -> dc_post -> dc_exchange, sent BETWEEN dc_steps
//     -- an interrupted poll returns first, and only then does the tap go
//     out. Every path is a straight line, including the close's hash loop
//     -- sha256_*, psram_image_read, mfm_decode_track_r and
//     psram_image_track_data never call back into any dc_*/up_* function,
//     so nothing here is re-entered while its statics are live; dc_exchange
//     is shared by five callers but is never nested inside itself, and
//     dc_post/dc_fetch_firmware are never nested inside dc_step -- the
//     uploader runs from its own call site in the main loop, not from
//     inside the poll.
//   * Each function owns its own statics -- dc_exchange's read chunk is
//     not shared with dc_step's body buffer, and so on -- so a caller's
//     buffer can never be clobbered by a callee. (The one buffer that IS
//     handed across a call boundary, the dc_body_buf_t a caller passes to
//     dc_exchange as sink context, belongs to that caller and is written
//     only by its own sink.)
//   * None of the body sinks (dc_body_sink / dc_image_sink /
//     dc_discard_sink) call back into any dc_* function, so the read loop
//     cannot re-enter a function whose statics are live.
//   * No dc_* function is used as an interrupt handler, and nothing in
//     this file is reachable from one: the cyw43/lwIP IRQ runs the
//     transport's callbacks, never these.
//
// The cost is ~6 KB of BSS in a build with ~390 KB of SRAM unallocated.
// dc_post's request buffer has since grown by 5.6 KB to carry an HD track
// (DC_POST_BODY_MAX, HD writes spec §4.4).
// ---------------------------------------------------------------------

// Exponential from the floor, doubling on every consecutive failure,
// capped -- then jittered. The jitter comes from the injected clock
// (`c->now()`), never `rand()`, so a host test can drive it deterministically
// (fix the fake clock and the sequence is exact; advance it and the jitter
// term changes predictably). It is added *after* capping the doubled value,
// and the sum is capped again, so DC_BACKOFF_CAP_MS is a hard ceiling on
// `backoff_ms` even with a nonzero jitter term. Because the doubled-and-
// capped base is always >= the previous backoff_ms (doubling a positive
// number never shrinks it, and capping never pushes a value that was
// already <= the cap below itself), and jitter only ever adds, the result
// never shrinks either.
static dc_state_t dc_enter_backoff(device_client_t *c) {
    uint32_t next = (c->backoff_ms == 0) ? DC_BACKOFF_FLOOR_MS : c->backoff_ms * 2u;
    if (next > DC_BACKOFF_CAP_MS) next = DC_BACKOFF_CAP_MS;

    uint32_t jitter = c->now() % 250u;
    next += jitter;
    if (next > DC_BACKOFF_CAP_MS) next = DC_BACKOFF_CAP_MS;

    c->backoff_ms = next;
    c->state = DC_BACKOFF;
    return c->state;
}

static void dc_backoff_reset(device_client_t *c) {
    c->backoff_ms = 0;
}

// Ends the connection for real. transport.h's `abandon` is optional, so a
// transport that does not implement it falls back to close() -- which is
// correct for any transport that does not keep connections alive in the
// first place.
static void dc_abandon(device_client_t *c) {
    if (c->t->abandon) c->t->abandon(c->t);
    else c->t->close(c->t);
}

// Records how an attempt ended in c->last_xfer (device_client.h). Called on
// EVERY exit of dc_attempt, so the record always describes the latest one.
static void dc_xfer_end(device_client_t *c, const http_resp_t *r, dc_xfer_stage_t stage,
                        int rc, uint32_t t0, int read_bytes) {
    dc_xfer_t *x = &c->last_xfer;
    x->stage = (uint8_t)stage;
    x->rc = rc;
    x->status = r->status;
    x->body_got = r->_body_got;
    x->content_length = r->content_length;
    x->body_complete = r->body_complete;
    x->bytes_read = read_bytes;
    x->ms = c->now() - t0;
    if (r->status != 0) c->answers++;
}

const char *dc_transport_rc_text(int rc) {
    switch (rc) {
    case 0:                          return "";
    case TLS_ERR_TIME_UNSET:         return "no clock";
    case TLS_ERR_DNS:                return "DNS failed";
    case TLS_ERR_DNS_TIMEOUT:        return "DNS timeout";
    case TLS_ERR_TLS_CONFIG:         return "TLS setup failed";
    case TLS_ERR_CONNECT:            return "refused/closed in handshake";
    case TLS_ERR_HANDSHAKE_TIMEOUT:  return "handshake timeout";
    case TLS_ERR_BAD_ARG:            return "bad argument";
    case TLS_ERR_HOST_TOO_LONG:      return "host too long";
    case TLS_ERR_READ_TIMEOUT:       return "read timeout";
    case TLS_ERR_CONN_LOST:          return "connection lost";
    case TLS_ERR_WRITE_CLOSED:       return "write on closed conn";
    case TLS_ERR_WRITE_TIMEOUT:      return "write timeout";
    case TLS_ERR_WRITE:              return "write refused";
    case TRANSPORT_INTERRUPTED:      return "interrupted";
    default:                         return "error";
    }
}

void dc_xfer_describe(const dc_xfer_t *x, char *how, int how_cap, char *got, int got_cap) {
    static const char *const stage_names[] = {
        [DC_XFER_DONE] = "end", [DC_XFER_CONNECT] = "connect", [DC_XFER_WRITE] = "write",
        [DC_XFER_READ] = "read", [DC_XFER_FRAMING] = "framing",
        [DC_XFER_INTERRUPTED] = "interrupt",
    };
    const char *stage = x->stage < sizeof stage_names / sizeof stage_names[0]
                        ? stage_names[x->stage] : "?";
    // "at read rc=-108 (read timeout), kept conn, retried" -- or, for an
    // exchange that ended on the wire's own terms, "at end (peer closed)" /
    // "at end (complete)": the status line on `got` then says the rest.
    if (how && how_cap > 0) {
        if (x->stage == DC_XFER_DONE) {
            snprintf(how, (size_t)how_cap, "at end (%s), %s conn%s",
                     x->body_complete ? "complete" : "peer closed",
                     x->reused ? "kept" : "new", x->retried ? ", retried" : "");
        } else {
            snprintf(how, (size_t)how_cap, "at %s rc=%d (%s), %s conn%s", stage, x->rc,
                     dc_transport_rc_text(x->rc), x->reused ? "kept" : "new",
                     x->retried ? ", retried" : "");
        }
    }
    if (got && got_cap > 0) {
        snprintf(got, (size_t)got_cap, "status=%d body %ld/%ld complete=%s read=%ld in %lu ms",
                 x->status, x->body_got, x->content_length,
                 x->body_complete ? "yes" : "no", x->bytes_read, (unsigned long)x->ms);
    }
}

// Runs one full request/response exchange over `c->t`: writes the `req_len`
// bytes of an already-built request at `req` -- looping on partial writes,
// since transport_t.write may accept fewer bytes than offered exactly as a
// real socket can under backpressure -- then reads until the response is
// fully framed or the connection closes. `sink` receives body bytes as
// http_resp_feed frames them.
//
// This is the one place any request goes out on the wire: the GET poll
// (dc_step), the GET image fetch (dc_fetch_image), and the POST status
// report (dc_report_status) all build their own request bytes with
// http_build_request and then share this function for the connect/write/
// read loop, rather than each duplicating it.
//
// Returns false only for a transport- or framing-level failure (connect
// failed, a write stalled, a read errored, or the bytes seen so far don't
// parse as HTTP at all). A response that parsed a status line and then hit
// a clean close mid-body returns true with `r->body_complete` still false
// -- the caller decides what an incomplete body means for that endpoint;
// this function only reports what happened on the wire.
// One attempt: connect (which may hand back an already-open connection),
// write the request, read until the response is framed or the peer closes.
//
// Every exit that is not "the response finished" goes through dc_abandon()
// rather than close(): a keep-alive transport's close() means "this
// exchange is over", which it cannot distinguish from "we gave up
// mid-response" -- and a connection kept after we gave up hands the rest of
// THIS response to the NEXT request, permanently. `read_bytes_out` reports
// whether anything at all arrived on this attempt, which is the only honest
// basis for deciding a request is safe to repeat (see dc_exchange).
static bool dc_attempt(device_client_t *c, const char *req, int req_len,
                       const uint8_t *body, int body_len,
                       void (*sink)(void *ctx, const uint8_t *b, int n),
                       void *sink_ctx, http_resp_t *r, bool *reused_out,
                       int *read_bytes_out, bool *interrupted_out) {
    // FIRST, before anything can return: every caller's `r` is static and
    // still holds the PREVIOUS exchange's status/flags. An early return
    // (connect refused, a write that failed) used to leave all of it in
    // place, and dc_exchange would then read a stale `status` and conclude
    // the server had answered a request that never went out.
    http_resp_init(r);
    *read_bytes_out = 0;
    *interrupted_out = false;
#if WF_ROM_HOST
    s_answer_bytes = 0;
#endif
    const uint32_t t0 = c->now();
    c->last_xfer.reused = false;
    c->last_xfer.retried = false;
    const int crc = c->t->connect(c->t, c->host, c->port);
    if (crc < 0) {
        *reused_out = false;
        dc_abandon(c);
        dc_xfer_end(c, r, DC_XFER_CONNECT, crc, t0, 0);
        return false;
    }
    *reused_out = c->t->reused ? c->t->reused(c->t) : false;
    c->last_xfer.reused = *reused_out;

    // The request in up to two parts: the head (with any C-string body) from `req`, then a binary `body` straight from
    // the caller's memory (dc_post; plan 2026-10-19 ruling P3: an upload chunk in the PSRAM ring is never copied).
    const uint8_t *part[2] = { (const uint8_t *)req, body };
    const int part_len[2] = { req_len, body ? body_len : 0 };
    for (int k = 0; k < 2; k++) {
        int sent = 0;
        while (sent < part_len[k]) {
            int w = c->t->write(c->t, part[k] + sent, part_len[k] - sent);
            if (w <= 0) {
                dc_abandon(c);
                dc_xfer_end(c, r, DC_XFER_WRITE, w, t0, 0);
                return false;
            }
            sent += w;
        }
    }

    g_ms_read = 0;
    g_ms_feed = 0;
    // static: see the STACK note above. Live only inside this loop, and
    // dc_exchange is never nested inside itself.
    static uint8_t buf[DC_READ_CHUNK_BYTES];
    for (;;) {
        // Splits the transfer into "waiting for the network + TLS decrypt"
        // (read) and "our own processing" (feed -> image_parse_feed -> PSRAM).
        // Raising TCP_WND 16->32*MSS bought +27% and DC_READ_CHUNK_BYTES
        // 512->4096 bought ~4%, so neither is the ceiling any more and the next
        // change should be aimed at whichever of these two dominates -- not
        // guessed at.
        uint32_t t_a = c->now();
        int got = c->t->read(c->t, buf, sizeof buf, (int)DC_POLL_TIMEOUT_MS);
        uint32_t t_b = c->now();
        g_ms_read += t_b - t_a;
        if (got == TRANSPORT_INTERRUPTED) {
            // The caller's poll-interrupt said stop (spec 2026-09-25 §4.2).
            // Not a failure, but the response is still owed on this socket
            // -- possibly half of it already read -- so the socket can never
            // carry another request: abandoned exactly like a failure.
            *interrupted_out = true;
            dc_abandon(c);
            dc_xfer_end(c, r, DC_XFER_INTERRUPTED, got, t0, *read_bytes_out);
            return false;
        }
        if (got < 0) {                                // error or timeout
            dc_abandon(c);
            dc_xfer_end(c, r, DC_XFER_READ, got, t0, *read_bytes_out);
            return false;
        }
        if (got == 0) break;                          // clean close
        *read_bytes_out += got;
#if WF_ROM_HOST
        s_answer_bytes = *read_bytes_out;
#endif
        bool fed = http_resp_feed(r, buf, got, sink, sink_ctx);
        g_ms_feed += c->now() - t_b;
        if (!fed) {
            dc_abandon(c);
            dc_xfer_end(c, r, DC_XFER_FRAMING, 0, t0, *read_bytes_out);
            return false; // malformed response
        }
        if (r->body_complete) break;
    }
    // The ONE exit that may hand the connection back, and it takes four
    // conditions, not one:
    //
    //   * body_complete -- the parser reached the end of the response;
    //   * has_explicit_framing -- and it KNEW where that end was. Without a
    //     Content-Length, a chunked encoding or a bodyless status, http.c
    //     declares completion at the end of the headers simply because
    //     nothing further can be delimited. That response is close-delimited:
    //     its body is still arriving, and keeping the socket hands it to the
    //     next request. This is C1's desync by another door -- the one door
    //     abandon() alone does not cover, because this path never looked
    //     like a failure;
    //   * !connection_close -- the peer said it is going away, so keeping
    //     the socket only means discovering that on the next request;
    //   * !extra_after_complete -- bytes arrived past the end of the
    //     response. Whatever they are, the stream is out of step, and the
    //     next reader would start mid-something.
    //
    // A break here with `body_complete` still false is the peer closing
    // mid-body: the caller is told (true, incomplete), and the connection is
    // finished either way.
    if (r->body_complete && r->has_explicit_framing &&
        !r->connection_close && !r->extra_after_complete) {
        c->t->close(c->t);
    } else {
        dc_abandon(c);
    }
    dc_xfer_end(c, r, DC_XFER_DONE, 0, t0, *read_bytes_out);
    return true;
}

/**
 * One exchange, with one retry reserved for exactly one situation.
 *
 * The transport keeps a clean connection open between exchanges (a handshake
 * costs ~1.25 s on this hardware, measured, and session resumption barely
 * dented it). A kept connection can be closed by the far end while idle, and
 * nothing says so until the next request goes out and gets nothing back. That
 * failure is not the network being down; it is a socket that expired, and the
 * request was never answered -- so it is retried once, on a fresh connection.
 *
 * The retry is deliberately narrow, on three counts:
 *
 *   * only when the connection was REUSED -- a fresh connection that failed
 *     says something about the network, not about a socket that expired;
 *   * only when NOT ONE BYTE arrived on it. `status == 0` is not the same
 *     thing: a read timeout on a POST the server is still working on also
 *     leaves status at 0, and that request HAS been received. Bytes read is
 *     the only signal here that distinguishes "never left" from "no answer
 *     yet", and even it is conservative by design;
 *   * only when the caller says the request is safe to repeat.
 *     `retryable` is false for /api/device/register, which has no
 *     idempotency at all: the pairing code is single-use, so a resend of a
 *     registration whose response was lost turns a recoverable timeout into
 *     a terminal `invalid_or_used_code` and sends the board back to the
 *     portal for a code the user has to re-issue.
 */
// `interrupted_out` (may be NULL) is set when an attempt ended on
// TRANSPORT_INTERRUPTED. That is checked BEFORE the retry rule, and it has
// to be: an interrupt usually lands on a reused connection with nothing read
// yet -- exactly the shape of a dead socket -- so the retry would otherwise
// re-send the poll the caller just asked to stop, and wait the full hold again.
static bool dc_exchange_core(device_client_t *c, const char *req, int req_len,
                             const uint8_t *body, int body_len,
                             void (*sink)(void *ctx, const uint8_t *b, int n),
                             void *sink_ctx, http_resp_t *r, bool retryable,
                             bool *interrupted_out);
// Every request, counted once whatever its retry did (c->unanswered: the Wi-Fi fallback and the panel's no-server
// mark). An interrupted poll is neither an answer nor a failure.
static bool dc_exchange_i(device_client_t *c, const char *req, int req_len,
                          const uint8_t *body, int body_len,
                          void (*sink)(void *ctx, const uint8_t *b, int n),
                          void *sink_ctx, http_resp_t *r, bool retryable,
                          bool *interrupted_out) {
    bool intr = false;
    const bool ok = dc_exchange_core(c, req, req_len, body, body_len, sink, sink_ctx, r, retryable, &intr);
    if (interrupted_out) *interrupted_out = intr;
    if (!intr && r->status == 0) c->unanswered++;
    return ok;
}

static bool dc_exchange_core(device_client_t *c, const char *req, int req_len,
                             const uint8_t *body, int body_len,
                             void (*sink)(void *ctx, const uint8_t *b, int n),
                             void *sink_ctx, http_resp_t *r, bool retryable,
                             bool *interrupted_out) {
    bool reused = false;
    int got = 0;
    bool intr = false;
    if (interrupted_out) *interrupted_out = false;
    const bool ok = dc_attempt(c, req, req_len, body, body_len, sink, sink_ctx, r, &reused, &got, &intr);
    if (intr) {
        if (interrupted_out) *interrupted_out = true;
        return false;
    }
    if (ok && r->status != 0) return true;
    if (!retryable || !reused || got != 0) return ok;

    // The socket was stale: it was handed to us already open, and it
    // produced nothing at all. dc_attempt has already abandoned it on every
    // path that reaches here; this call is what makes that a guarantee
    // rather than an assumption about a function that may grow another exit
    // -- abandon() is idempotent in both implementations.
    wf_logf(WF_INFO, "http: kept connection was closed, retrying on a new one");
    dc_abandon(c);
    bool again = false;
    int got_again = 0;
    const bool ok_again = dc_attempt(c, req, req_len, body, body_len, sink, sink_ctx, r, &again, &got_again, &intr);
    c->last_xfer.retried = true;
    if (intr && interrupted_out) *interrupted_out = true;
    return ok_again;
}

// Every caller but the poll: no interrupt is ever installed for them, so
// there is nothing to report.
static bool dc_exchange(device_client_t *c, const char *req, int req_len,
                        void (*sink)(void *ctx, const uint8_t *b, int n),
                        void *sink_ctx, http_resp_t *r, bool retryable) {
    return dc_exchange_i(c, req, req_len, NULL, 0, sink, sink_ctx, r, retryable, NULL);
}

// dc_post's exchange: a head, then a binary body from the caller's memory.
static bool dc_exchange_body(device_client_t *c, const char *head, int head_len, const uint8_t *body, int body_len,
                             void (*sink)(void *ctx, const uint8_t *b, int n), void *sink_ctx, http_resp_t *r) {
    return dc_exchange_i(c, head, head_len, body, body_len, sink, sink_ctx, r, /*retryable=*/true, NULL);
}

bool dc_digest_is_blocked(const device_client_t *c, const char *sha256) {
    for (int i = 0; i < c->_blocked_count; i++) {
        if (strcmp(c->_blocked[i], sha256) == 0) return true;
    }
    return false;
}

// FIFO over a fixed ring: writes always land at `_blocked_next` and advance
// it, so once the set is full the oldest blocked digest is the next one
// evicted. Small and fixed by design (DC_BLOCKED_MAX) -- see device_client.h.
static void dc_block_digest(device_client_t *c, const char *sha256) {
    if (dc_digest_is_blocked(c, sha256)) return;
    int slot = c->_blocked_next;
    strncpy(c->_blocked[slot], sha256, sizeof(c->_blocked[slot]) - 1);
    c->_blocked[slot][sizeof(c->_blocked[slot]) - 1] = '\0';
    c->_blocked_next = (c->_blocked_next + 1) % DC_BLOCKED_MAX;
    if (c->_blocked_count < DC_BLOCKED_MAX) c->_blocked_count++;
}

// The ONLY place `since` is assigned in this file, and it runs only once a
// transition -- a verified fetch-and-swap, or an explicit eject -- has
// actually completed. Never call this on merely receiving a response that
// *names* a transition (spec §4.1: since advances only after the
// transition it names has completed, not on receipt of the response that
// named it).
static void dc_complete_transition(device_client_t *c, uint32_t version,
                                   const char *sha256, const char *disk_id,
                                   bool write_protected) {
    c->since = version;
    c->mounted_version = version;
    strncpy(c->mounted_sha256, sha256, sizeof(c->mounted_sha256) - 1);
    c->mounted_sha256[sizeof(c->mounted_sha256) - 1] = '\0';
    strncpy(c->mounted_disk_id, disk_id, sizeof(c->mounted_disk_id) - 1);
    c->mounted_disk_id[sizeof(c->mounted_disk_id) - 1] = '\0';
    c->mounted_write_protected = write_protected;
    c->_refetch = false;
}

// What dc_fetch_into saw. The caller decides what each one means -- block,
// back off, halt, publish or record a preload -- so the fetch itself is shared
// by the swap path and the preload path without either inheriting the other's
// verdicts.
typedef enum {
    DC_FETCH_OK,          // 200, whole body, image_parse_end() true: `target` is verified
    DC_FETCH_NO_REQUEST,  // the request did not fit its buffer; nothing went out
    DC_FETCH_INCOMPLETE,  // transport/framing failure or a body that stopped short
    DC_FETCH_INVALID,     // 200 and whole, but not a valid WFMF/WFAD container
    DC_FETCH_STATUS,      // a whole non-200 response; *status_out says which
    DC_FETCH_INTERRUPTED, // `interruptible` and the poll-interrupt said stop: decided nothing
} dc_fetch_result_t;

// Streams /api/device/image/<sha256> into PSRAM slot `target` and verifies it.
// NEVER publishes anything: `target` is written, the active slot is not
// referenced at all. `observe` false keeps it off the OLED (a preload is not
// something the person at the Amiga asked for). `interruptible` installs the
// poll-interrupt (dc_set_poll_interrupt) on the transport for this one
// exchange, exactly as dc_step does for the poll: a preload is a background
// fetch seconds long, and a waiting tap must not queue behind it (final
// review I1). The swap fetch never passes it -- that is the disk someone asked
// for, and cutting it short would only mean fetching it again.
//
// Task 8: a fetch always targets the slot that is NOT the one core0 is
// currently streaming from -- the caller passes psram_inactive_slot(), or
// SLOT_NET for Network mode's driver-disk preload (Phase 3) and for a disk
// mounted into DF1 (1.12.0).
// image_parse_begin() resets that slot up front (so stale data from an earlier
// aborted fetch can never be mistaken for this one) and points the incremental
// parser at it; dc_image_sink below feeds it body bytes straight off the wire
// as dc_exchange's read loop hands them over -- there is no SRAM buffer big
// enough to hold a whole image (up to ~2 MB, psram_image.h) first.
static dc_fetch_result_t dc_fetch_into(device_client_t *c, const char *sha256, int target,
                                       bool observe, bool interruptible, int *status_out) {
    *status_out = 0;
    // static: see the STACK note above.
    char *const path = s_leaf_path;   // shared: see s_leaf_path
    // Phase 3 (pre-flight I3): the driver disk for SLOT_NET comes from its own
    // route, which serves it as a DD WFAD; /api/device/image/<sha> keeps
    // serving library disks to DF0 exactly as before.
    snprintf(path, sizeof s_leaf_path, target == SLOT_NET ? "/api/device/image/net/%s" : "/api/device/image/%s",
             sha256);

    static char req[DC_REQ_BUF_BYTES];
    int req_len = http_build_request(req, sizeof req, "GET", path, c->host_header, c->token, NULL);
    if (req_len < 0) return DC_FETCH_NO_REQUEST;

    // Digests are not secret here -- /api/ingest/check is a deliberate global
    // existence oracle and TOSEC publishes thousands of them -- so a prefix is
    // safe to print and is what makes a fetch traceable against the server side.
    g_img_got = 0;
    g_img_next = 262144;
    g_img_t0 = 0;   // set by the sink on the first body byte
    g_img_quiet = !observe;
    wf_logf(WF_INFO, "fetch: %.12s -> slot %d (psram %s)", sha256, target,
            psram_image_available() ? "ok" : "MISSING");
    image_parse_begin(target);

    c->state = DC_FETCHING;
    static http_resp_t r;   // static: see the STACK note above
    g_img_resp = &r;
    c->_fetch_pct = -1;     // a fresh transfer reports 0% again
    if (observe) dc_emit(c, DC_OBS_FETCH_BEGIN, 0, 0);
    // Set just before, cleared just after, whatever happened -- dc_step's rule.
    if (interruptible) {
        c->t->interrupted = c->_poll_intr;
        c->t->interrupt_ctx = c->_poll_intr_ctx;
    }
    bool interrupted = false;
    bool ok = dc_exchange_i(c, req, req_len, NULL, 0, dc_image_sink, c, &r, /*retryable=*/true,
                            &interrupted);
    c->t->interrupted = NULL;
    c->t->interrupt_ctx = NULL;
    *status_out = r.status;
    if (interrupted) {
        // dc_exchange_i has abandoned the connection (the rest of the body is
        // still owed on it). `target` holds a partial image: never published,
        // and the caller's record was dropped before the transfer began.
        wf_logf(WF_INFO, "fetch: %.12s interrupted after %ld bytes -- a tap or a write is waiting",
                sha256, g_img_got);
        return DC_FETCH_INTERRUPTED;
    }

    if (!ok || !r.body_complete) {
        // Deliberately detailed: this branch NEVER blocks the digest, so it
        // retries the same fetch forever, and from the console that is
        // indistinguishable from a stalled server unless it says which of the
        // three things went wrong. `_body_got` is parser-internal, but it is
        // the only record of how far the transfer actually got -- the whole
        // question for a 2 MB body on a device whose largest previous transfer
        // was a few hundred bytes.
        wf_logf(WF_WARN, "fetch: incomplete -- exchange=%s status=%d "
                "complete=%s got=%ld of %ld",
                ok ? "ok" : "FAILED", r.status,
                r.body_complete ? "yes" : "no",
                r._body_got, r.content_length);
        return DC_FETCH_INCOMPLETE;
    }
    if (r.status != 200) return DC_FETCH_STATUS;

    // DC_VERIFYING: image_parse_end() is "fill, then verify" -- it
    // returns true only if the parser reached a clean end-of-container
    // AND every track in it landed in PSRAM (image_loader.c). That,
    // together with "the whole body arrived intact" already checked
    // above, is the verification this layer does; there is no
    // separate state to hold for it once control reaches here.
    if (observe) dc_emit(c, DC_OBS_VERIFY, (uint32_t)g_img_got, (uint32_t)g_img_got);
    if (!image_parse_end()) return DC_FETCH_INVALID;
    return DC_FETCH_OK;
}

// --- DF1 second drive (spec 2026-10-08 §4): core1's policy ---------------

static void dc_preload_drop(device_client_t *c);   // below, with the preload record

void dc_set_df1(device_client_t *c, df1_mode_t mode, bool hd_ok) {
    if ((uint8_t)mode != c->_df1_mode) {
        // Leaving On or Network (spec 2026-10-14 §5; fw 1.12.1): the pick goes, both halves -- On's disk mounted into
        // DF1, or Network's driver disk, which the server sends as the same pick from 1.12.1 (&netPick=1). The
        // server moves df1_version with the setting (saveSecondDrive), and re-sends whatever the new mode wants in
        // DF1. `changed`: the status report's df1Sha256 must say so.
        if (c->_df1_mode == DF1_MODE_NEXT || c->_df1_mode == DF1_MODE_NET) {
            dc_df1_pick_t *k = &c->df1_pick;
            if (k->want_sha256[0] != '\0' || k->sha256[0] != '\0') k->changed = true;
            k->want_sha256[0] = '\0';
            k->sha256[0] = '\0';
        }
        // Any mode change forgets the driver disk's block (Task 4b review I-1).
        c->_net_blocked[0] = '\0';
        // `next` and its preload record are kept across every mode change: from 1.12.1 `next` is DF0's next disk of
        // the set in all three modes, preloaded into DF0's idle slot (before it, Network sent the driver disk as
        // `next`, into SLOT_NET). A SLOT_NET preload record cannot arise any more; one would be dropped here.
        if (c->preload.slot == SLOT_NET) {
            c->preload.changed = true;
            dc_preload_drop(c);
        }
    }
    c->_df1_capable = true;
    c->_df1_mode = (uint8_t)mode;
    c->_df1_hd_ok = hd_ok;
}

void dc_set_df1_quiesce(device_client_t *c, bool (*fn)(void *), void *ctx) {
    c->_df1_quiesce = fn;
    c->_df1_quiesce_ctx = ctx;
}

// The slot DF1 should hold right now (spec §4 "What DF1 serves"): the verified
// preload, only while DF1 is on, DF0 holds a disk, the record still names the
// idle slot AND still names the server's current next, and the disk fits DF1's
// buffer.
//
// "Still the current next" is not in the spec's sentence but is what it means:
// a record the server has moved past (a poll named a different next) is about
// to be overwritten by dc_preload_step, which ejects DF1 first. Without this
// condition the reconcile at the end of that same step would put the stale
// disk straight back whenever the write had to wait for core0 -- an eject and
// re-insert per pass, each one a disk change the Amiga sees.
//
// DF1 any disk (spec 2026-10-14 §5): in On mode a pick comes first -- see the first rule below.
//
// Network (fw 1.12.1): the driver disk is Network's pick, so DF1 holds SLOT_NET once it is verified there, whatever
// DF0 holds -- including nothing -- and nothing before. Network never serves DF0's next disk.
static int dc_df1_want(const device_client_t *c) {
    const dc_preload_t *p = &c->preload;
    const dc_df1_pick_t *k = &c->df1_pick;
    // A pick (spec 2026-10-14 §5): On with a disk mounted into DF1. DF1 holds SLOT_NET once the pick is verified
    // there, whatever DF0 holds -- including nothing. Until then DF1 is empty (plan ruling 4): never the set's next
    // disk for a moment, so the Amiga sees one disk change, empty -> the pick.
    if ((c->_df1_mode == DF1_MODE_NEXT || c->_df1_mode == DF1_MODE_NET) && k->want_sha256[0] != '\0')
        return (!k->loading && strcmp(k->sha256, k->want_sha256) == 0 &&
                psram_image_slot_kind(SLOT_NET) == SLOT_KIND_ADF_DD) ? SLOT_NET : SLOT_NONE;
    if (c->_df1_mode != DF1_MODE_NEXT || p->slot == SLOT_NONE || p->loading) return SLOT_NONE;
    if (p->sha256[0] == '\0' || strcmp(p->sha256, p->next_sha256) != 0) return SLOT_NONE;
    if (psram_active_slot() == SLOT_NONE || p->slot != psram_inactive_slot()) return SLOT_NONE;   // Next disk's rule
    if (!c->_df1_hd_ok && psram_image_slot_kind(p->slot) == SLOT_KIND_ADF_HD) return SLOT_NONE;
    return p->slot;
}

// Where the server's `next` is preloaded: DF0's idle slot, in every mode. Before 1.12.1, Network mode preloaded its
// `next` (then the driver disk) into SLOT_NET; the driver disk is now Network's DF1 pick (dc_df1_pick_step).
static int dc_preload_target(const device_client_t *c) {
    (void)c;
    return psram_inactive_slot();
}

// The driver disk's route has its own block (Task 4b review I-1): set by a
// failed fetch there, it holds that digest off that route only, and only for
// DC_NET_RETRY_MS. The DF0 route's ring (dc_block_digest) never sees it.
static void dc_net_block(device_client_t *c, const char *sha256) {
    snprintf(c->_net_blocked, sizeof c->_net_blocked, "%s", sha256);
    c->_net_blocked_at = c->now();
}

static bool dc_net_is_blocked(const device_client_t *c, const char *sha256) {
    return c->_net_blocked[0] != '\0' && strcmp(c->_net_blocked, sha256) == 0 &&
           (uint32_t)(c->now() - c->_net_blocked_at) < DC_NET_RETRY_MS;
}

void dc_df1_reconcile(device_client_t *c) {
    const int want = dc_df1_want(c);
    if (psram_df1_slot() == want) return;
    if (psram_publish_df1(want))
        wf_logf(WF_INFO, "df1: %s", want == SLOT_NONE ? "ejected"
                : want != SLOT_NET ? "inserted the next disk"
                : c->_df1_mode == DF1_MODE_NET ? "inserted the PaulaNET driver disk"
                : "inserted the disk mounted into DF1");
}

// Before ANY write into `target` (Review Focus 1): if DF1 holds it, eject DF1
// and wait for core0 to say it stopped reading. False = do not write now.
//
// The writers into a PSRAM slot on core1 are dc_fetch_image (a regular
// fetch), dc_preload_step and dc_df1_pick_step, all through dc_fetch_into, into
// psram_inactive_slot() (or SLOT_NET: a Network-mode preload, or
// dc_df1_pick_step); all of them call this first. core0's own writes
// (write_back_apply) go to DF0's active slot, which DF1 can never hold
// (psram_publish_df1 refuses it), and the uploader only moves dirty flags of
// the active slot.
static bool dc_df1_release(device_client_t *c, int target) {
    if (psram_df1_slot() != target && psram_df1_quiescent()) return true;
    if (psram_df1_slot() == target) psram_publish_df1(SLOT_NONE);
    if (!c->_df1_quiesce) return psram_df1_quiescent();
    if (c->_df1_quiesce(c->_df1_quiesce_ctx)) return true;
    wf_logf(WF_WARN, "df1: core0 has not let go of slot %d -- write deferred", target);
    c->df1_deferred = true;
    return false;
}

static void dc_preload_drop(device_client_t *c);   // below, with the preload record

// Fetches `d->sha256` from the image endpoint. Only reached once the poll
// has named a digest that is neither already mounted nor already known
// bad. On any failure -- transport-level, or a dropped/incomplete body --
// this touches nothing: rule 2 (never release the current disk before the
// replacement is fetched *and* verified) means an incomplete fetch is not
// a partial success, it is simply not a swap.
static dc_state_t dc_fetch_image(device_client_t *c, const dc_desired_t *d) {
    // DF1 (Task 15): the idle slot may be what DF1 is serving. Eject it and
    // wait for core0 before a byte is written. `since` is not advanced, so the
    // next poll redelivers this instruction at once. The record is dropped on
    // the way out as well: this fetch WILL overwrite the slot when it runs,
    // and a kept record would have dc_df1_reconcile re-insert the disk this
    // just ejected -- a disk change on DF1 for every deferred poll.
    //
    // Only a record FOR the slot being written is dropped (pre-flight B2): in
    // Network mode the record names SLOT_NET, the driver disk DF1 holds, which
    // this fetch never touches -- dropping it would eject DF1 and refetch the
    // driver disk on every DF0 mount (ruling 6).
    const int target = psram_inactive_slot();
    if (!dc_df1_release(c, target)) {
        if (c->preload.slot == target) dc_preload_drop(c);
        c->state = DC_IDLE_POLL;
        return c->state;
    }
    // Multi-disk §4.3: this fetch is about to overwrite the idle slot, so
    // whatever a preload left there is no longer what the record says --
    // dropped FIRST, before a byte is written, and whatever the outcome.
    if (c->preload.slot == target) dc_preload_drop(c);

    // Nothing below this line may touch the active slot except the single
    // psram_publish_slot() call in the 200 case, and only after the body is
    // known to have arrived whole AND parsed clean: that ordering is rule 2
    // (never release the current disk before the replacement is fetched
    // *and* verified) made concrete.
    int status = 0;
    switch (dc_fetch_into(c, d->sha256, target, /*observe=*/true, /*interruptible=*/false,
                          &status)) {
    case DC_FETCH_NO_REQUEST:
        return dc_enter_backoff(c); // path too long: unexpected, treat as transient

    case DC_FETCH_INCOMPLETE:
    case DC_FETCH_INTERRUPTED:   // never: this fetch is not interruptible
        // Connect/write/read failure, a response that never parsed as HTTP
        // at all, or a connection dropped before the body finished -- all
        // treated alike. Never block the digest for these: none of them
        // tell us anything reliable about the digest itself, and it may be
        // perfectly fetchable next time. `target` holds whatever partial
        // track data the parser managed to write before the drop (never
        // published -- see below), and the active slot was never
        // referenced above, so psram_active_slot() is exactly what it was
        // on entry -- the Amiga keeps the disk it had.
        return dc_enter_backoff(c);

    case DC_FETCH_INVALID:
        // Content-Length matched what arrived, but the bytes
        // themselves are not a well-formed, complete WFMF or WFAD
        // container. Resending the exact same bytes under this digest
        // would fail the same way every time, so this digest is
        // treated like the 400/404/422 cases below rather than backed
        // off forever.
        wf_logf(WF_WARN, "fetch: %.12s arrived complete but is not a "
                "valid WFMF or WFAD container -- digest blocked", d->sha256);
        dc_block_digest(c, d->sha256);
        // Review (final), Important 2: `since` has NOT advanced -- only
        // dc_complete_transition moves it, and no transition happened
        // here. The server answers a poll with `version > since`
        // immediately (src/app/api/device/poll/route.ts), so returning
        // DC_IDLE_POLL would send main.c straight back into another
        // full TLS handshake with no delay at all, forever, for as long
        // as this digest stays desired. Backing off is the floor that
        // turns a permanently-unfetchable disk into a slow retry rather
        // than a request storm; the poll loop keeps running, which is
        // what spec 4.2 asks for.
        return dc_enter_backoff(c);

    case DC_FETCH_OK:
        // DC_SWAPPING is the moment right here: the single word-aligned
        // store psram_publish_slot() makes -- see its comment in
        // psram_image.c for why moving between two complete, verified
        // images that way can never show core0 a half-fetched one.
        c->state = DC_SWAPPING;
        {
            uint32_t ms = c->now() - g_img_t0;
            wf_logf(WF_INFO, "fetch: read=%lu ms feed=%lu ms",
                    (unsigned long)g_ms_read, (unsigned long)g_ms_feed);
            wf_logf(WF_INFO, "fetch: verified in %lu ms (%lu KB/s), publishing slot %d",
                    (unsigned long)ms,
                    (unsigned long)(ms ? (unsigned long)g_img_got / ms * 1000u / 1024u : 0u),
                    target);
        }
        psram_publish_slot(target);
        dc_complete_transition(c, d->version, d->sha256, d->disk_id, d->write_protected);
        dc_emit(c, DC_OBS_MOUNTED, 0, 0);
        c->state = DC_IDLE_POLL;
        dc_backoff_reset(c);
        return c->state;

    case DC_FETCH_STATUS:
        break;
    }

    switch (status) {
    case 400: // malformed digest: will not become valid by resending
    case 404: // not entitled / no longer exists
    case 422: // permanently unencodable
        // Never retry this exact digest, but keep polling -- the desired
        // state may change to something fetchable (spec §4.2). Backed off
        // rather than returned as DC_IDLE_POLL for the same reason as the
        // parse-failure case above: `since` did not advance, so an
        // immediate re-poll is answered immediately and the loop spins.
        wf_logf(WF_WARN, "fetch: server said %d -- digest blocked, not retried",
                status);
        dc_block_digest(c, d->sha256);
        return dc_enter_backoff(c);

    case 401:
        c->state = DC_HALTED; // token is dead; 401 anywhere halts
        return c->state;

    default:
        // 5xx and anything else unlisted: transient. Blocking the digest
        // here would strand a disk that becomes fetchable again once the
        // blob store recovers.
        return dc_enter_backoff(c);
    }
}

void dc_set_hold(device_client_t *c, dc_hold_fn fn, void *ctx) {
    c->_hold = fn;
    c->_hold_ctx = ctx;
}

void dc_set_fw_report(device_client_t *c, const dc_fw_report_t *r) { c->_fw_report = r; }

// Lifts `update` out of a 200 poll body BEFORE anything else reads it: its
// version/sha256 keys would otherwise be found by the disk logic's flat scans.
static void dc_take_fw_fields(device_client_t *c, char *json) {
    c->fw_offer_present = json_object(json, "update", c->fw_update_json,
                                      sizeof c->fw_update_json, true);
    // Final review m2: an `update` that is there but could not be lifted (too
    // large, unterminated, not an object) is malformed -- never read as "no
    // update", which would make it a cancel (or, on the first cursor, a sync).
    bool malformed = !c->fw_offer_present && json_has(json, "update") &&
                     !json_is_null(json, "update");
    c->fw_offer_malformed = false;
    uint32_t iv = 0;
    if (json_u32(json, "instructionVersion", &iv) && iv > c->fw_instruction_version) {
        // The first cursor since dc_init (still 0) with no update is the
        // server's normal echo -- a sync to ack, not a cancel (device_client.h).
        c->fw_instruction_is_sync = c->fw_instruction_version == 0 &&
                                    !c->fw_offer_present && !malformed;
        c->fw_offer_malformed = malformed;
        c->fw_instruction_version = iv;
        c->fw_instruction_new = true;
    } else if (c->fw_offer_present) {
        // An update with no moved cursor is stale. Never act on it.
        c->fw_offer_present = false;
    }
}

// Lifts `nfcWrite` out of a 200 poll body BEFORE the disk logic reads it,
// for the same reason dc_take_fw_fields lifts `update`: its "diskId" would
// otherwise be found by dc_handle_poll_body's flat scans -- and with nfcWrite
// ahead of `desired` in the body, it would be read as the desired disk's id.
//
// The copy buffer is DC_POLL_BODY_BYTES, the size of the body itself, so a
// well-formed object can never be too big to lift: a lift that failed for
// size would leave the object un-blanked, its diskId visible to those scans.
static void dc_take_nfc_write(device_client_t *c, char *json) {
    static char obj[DC_POLL_BODY_BYTES];   // static: see the STACK note above
    if (!json_object(json, "nfcWrite", obj, sizeof obj, true)) return;  // absent (or null)
    uint32_t seq = 0;
    // Strict: a wrapped or fractional seq could jump the cursor past a real
    // request, which would then never be delivered again.
    if (!json_u32_strict(obj, "seq", &seq) || seq <= c->nfc_ack) return;
    // Read into a buffer wider than an id, THEN check the shape: a fixed
    // 37-byte copy would clip an over-long value back into a valid-looking id.
    char id[NFC_DISK_ID_LEN + 8];
    id[0] = '\0';
    if (!json_str(obj, "diskId", id, sizeof id) || !nfc_disk_id_valid(id)) id[0] = '\0';
    c->nfc_write_seq = seq;
    // id is valid (36 chars) or empty here; the precision only tells gcc so
    // (its -Wformat-truncation cannot see nfc_disk_id_valid, and CI's -Werror stops on it).
    snprintf(c->nfc_write_disk_id, sizeof c->nfc_write_disk_id, "%.*s",
             (int)(sizeof c->nfc_write_disk_id - 1), id);
    c->nfc_write_title[0] = '\0';
    if (id[0]) json_str(obj, "title", c->nfc_write_title, sizeof c->nfc_write_title);
    // Multi-disk §4.5: kind "next" (with no disk) is the Next-disk card. A
    // null diskId WITHOUT it is a disarm, as it always was -- and a kind that
    // came with a disk id is not a Next card, since there is one thing to write.
    char kind[8];
    kind[0] = '\0';
    if (!json_str(obj, "kind", kind, sizeof kind)) kind[0] = '\0';
    c->nfc_write_next = strcmp(kind, "next") == 0 && id[0] == '\0';
    c->nfc_write_new = true;
}

// Drops the preload record: the idle slot is no longer trusted to hold it.
static void dc_preload_drop(device_client_t *c) {
    c->preload.slot = SLOT_NONE;
    c->preload.sha256[0] = '\0';
}

// A 64-character LOWERCASE hex digest, and nothing else -- the server's own
// shape (/^[0-9a-f]{64}$/). `next` goes into an image URL and is compared
// byte-for-byte against desired's digest, so an uppercase spelling of the same
// disk would never match it: anything that is not exactly the server's shape
// is not a disk worth preloading.
static bool dc_is_sha256_hex(const char *s) {
    int n = 0;
    for (; s[n]; n++) {
        char ch = s[n];
        bool hex = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
        if (!hex || n >= 64) return false;
    }
    return n == 64;
}

// Multi-disk §4.3: lifts `next` out of a 200 poll body BEFORE the disk logic
// reads it, for the reason dc_take_nfc_write lifts `nfcWrite`: its sha256,
// diskId and diskNo would otherwise be found by dc_handle_poll_body's flat
// scans -- and with `next` ahead of `desired` in a body, next's digest would
// be FETCHED AND MOUNTED as the desired disk. The server emits it after
// `desired`, but nothing here may depend on that.
//
// Absent: changes nothing (an older server, or desired: null). `next: null`:
// no next disk, and the preload record is dropped. A present `next` does NOT
// drop the record even when it names a different disk: the poll that swaps to
// the preloaded disk B is the same poll that names C as the new next, and
// dropping B here -- before dc_handle_poll_body sees desired == B -- would make
// every Next tap a full fetch. dc_preload_step replaces the record when it
// fetches C, and the swap check compares digests, so a record that is merely
// no longer "next" can never be published as the wrong disk.
//
// The copy buffer is DC_POLL_BODY_BYTES, the size of the body itself, for the
// reason dc_take_nfc_write's is: a well-formed object can then never be too big
// to lift, and a lift that failed for size would leave it un-blanked.
static void dc_take_next(device_client_t *c, char *json) {
    static char obj[DC_POLL_BODY_BYTES];   // static: see the STACK note above
    if (json_object(json, "next", obj, sizeof obj, true)) {
        char sha[72];
        sha[0] = '\0';
        if (!json_str(obj, "sha256", sha, sizeof sha) || !dc_is_sha256_hex(sha)) sha[0] = '\0';
        c->preload.known = true;
        snprintf(c->preload.next_sha256, sizeof c->preload.next_sha256, "%.*s",
                 (int)(sizeof c->preload.next_sha256 - 1), sha);
        c->preload.next_disk_id[0] = '\0';
        json_str(obj, "diskId", c->preload.next_disk_id, sizeof c->preload.next_disk_id);
        c->preload.next_disk_no = 0;
        json_u32(obj, "diskNo", &c->preload.next_disk_no);
        return;
    }
    if (json_is_null(json, "next")) {
        c->preload.known = true;
        c->preload.next_sha256[0] = '\0';
        c->preload.next_disk_id[0] = '\0';
        c->preload.next_disk_no = 0;
        dc_preload_drop(c);
    }
    // Anything else (absent, or not an object) says nothing about next.
}

void dc_force_refetch(device_client_t *c) {
    c->_refetch = true;
    c->since = 0;
}

void dc_adopt_image(device_client_t *c, const char *sha256) {
    strncpy(c->mounted_sha256, sha256, sizeof(c->mounted_sha256) - 1);
    c->mounted_sha256[sizeof(c->mounted_sha256) - 1] = '\0';
}

// D7: a disk with writes the server has not got is never released. Only
// when something IS mounted -- with nothing mounted there is nothing to lose.
// Sets c->held for the caller's pacing (main.c), and logs only when a hold
// begins: a hold on an idle-waiting Amiga is re-asked every paced poll.
static bool dc_held(device_client_t *c) {
    if (c->mounted_sha256[0] == '\0' || !c->_hold) return false;
    if (!c->_hold(c->_hold_ctx)) return false;
    if (!c->_was_held)
        wf_logf(WF_INFO, "hold: the disk is busy (unsent writes, or the Amiga not idle), not releasing it yet");
    c->held = true;
    return true;
}

// Acts on a fully-received 200 poll body. `json` is NUL-terminated.
// Lifts `secondDrive` ({"seq":N,"mode":"off"|"df1"}) out of a 200 poll body
// and BLANKS it, before any flat lookup: its counter is `seq`, never
// `version`, and blanking keeps its keys from shadowing the body's own.
// Only a DF1-capable build reads it; an older one sends no &driveAck= and the
// server never wakes it for this. Unknown mode: acked and ignored (Phase 3).
static void dc_take_second_drive(device_client_t *c, char *json) {
    static char obj[128];   // {"seq":4294967295,"mode":"df1"} is 31; static: STACK note
    if (!c->_df1_capable || !json_object(json, "secondDrive", obj, sizeof obj, true)) return;
    uint32_t seq;
    if (!json_u32_strict(obj, "seq", &seq)) return;
    char mode[8] = "";
    json_str(obj, "mode", mode, sizeof mode);
    df1_mode_t parsed;
    if (!df1_mode_from_wire(mode, &parsed)) {
        // Phase 3 (plan 2026-10-12 ruling 5): a mode this build does not know is acknowledged and otherwise
        // ignored -- core0 keeps the mode it runs and nothing is stored. Acked so the server's wake
        // (seq != driveAck) stops; the card then reads "Waiting for the board", since the reported mode differs.
        if (seq != c->drive_ack)
            wf_logf(WF_WARN, "df1: setting %lu names an unknown mode \"%s\" -- ignored", (unsigned long)seq, mode);
        c->drive_ack = seq;
        c->drive_owed = false;
        return;
    }
    const uint8_t want = (uint8_t)parsed;
    // Nothing new only when BOTH the seq is acked AND the board already runs
    // that mode (final review I1). A re-paired board seeds ack 0 against a new
    // row at {seq 0, off}: comparing the seq alone left it running DF1 while
    // the server showed Off as applied. The same covers a DF1-default TEST
    // build with nothing stored, and a handoff a re-pair interrupted (Task 19
    // M1). _df1_mode is what core0 runs (main.c seeds it on every entry).
    if (seq == c->drive_ack && !c->drive_owed && want == c->_df1_mode) return;
    c->drive_want_seq = seq;
    c->drive_want_mode = want;
    c->drive_owed = true;
}

// Rev C's original drive (2026-11-19): lifts `origDrive` ({"seq":N,"mode":"auto"|"off"}) out of a 200 poll body and
// BLANKS it, like secondDrive. Only a board that sent &origAck= reads it. Unknown mode: acked and ignored.
static void dc_take_orig_drive(device_client_t *c, char *json) {
    static char obj[96];   // {"seq":4294967295,"mode":"auto"} is 32; static: STACK note
    if (!c->_orig_capable || !json_object(json, "origDrive", obj, sizeof obj, true)) return;
    uint32_t seq;
    if (!json_u32_strict(obj, "seq", &seq)) return;
    char mode[8] = "";
    json_str(obj, "mode", mode, sizeof mode);
    orig_mode_t parsed;
    if (!orig_mode_from_wire(mode, &parsed)) {
        if (seq != c->orig_ack)
            wf_logf(WF_WARN, "orig: setting %lu names an unknown mode \"%s\" -- ignored", (unsigned long)seq, mode);
        c->orig_ack = seq;
        c->orig_owed = false;
        return;
    }
    // Nothing new only when the seq is acked AND the stored setting is already that mode (secondDrive's rule I1).
    if (seq == c->orig_ack && !c->orig_owed && (uint8_t)parsed == c->_orig_mode) return;
    c->orig_want_seq = seq;
    c->orig_want_mode = (uint8_t)parsed;
    c->orig_owed = true;
}

// DF1 any disk (spec 2026-10-14 §4.2/§5): lifts `df1` ({"v":N,"sha256":"<hex>"|null}) out of a 200 poll body and
// BLANKS it before any flat lookup -- its sha256 must never be read as desired's, whichever comes first in the
// body. The server sends it on every body to a board that sends df1Ack, so the record is always the latest word:
// it is taken whole, and the cursor acked at once (plan ruling 3). Without `v` the object is ignored. A digest
// that is not the server's shape (64 lowercase hex) reads as no pick -- the net route would refuse it anyway, and
// "follow the set" is the safe direction. Stored in every mode; On and Network act on it (dc_df1_want, the pick
// step): in Network it names the driver disk (fw 1.12.1, &netPick=1).
static void dc_take_df1(device_client_t *c, char *json) {
    static char obj[128];   // {"v":4294967295,"sha256":"<64 hex>"} is 89; static: see the STACK note
    if (!c->_df1_capable || !json_object(json, "df1", obj, sizeof obj, true)) return;
    uint32_t v;
    if (!json_u32_strict(obj, "v", &v)) return;
    char sha[72];
    sha[0] = '\0';
    if (!json_str(obj, "sha256", sha, sizeof sha) || !dc_is_sha256_hex(sha)) sha[0] = '\0';
    dc_df1_pick_t *k = &c->df1_pick;
    if (strcmp(k->want_sha256, sha) != 0) {
        if (sha[0]) wf_logf(WF_INFO, "df1: disk %.12s mounted into DF1 (pick %lu)", sha, (unsigned long)v);
        else wf_logf(WF_INFO, "df1: pick %lu cleared -- DF1 follows the set", (unsigned long)v);
        // %.*s: `sha` is a 72-byte buffer holding at most 64 characters here (dc_is_sha256_hex), but gcc cannot
        // know that -- the bounded form keeps -Wformat-truncation quiet, as in dc_take_next.
        snprintf(k->want_sha256, sizeof k->want_sha256, "%.*s", (int)(sizeof k->want_sha256 - 1), sha);
        k->changed = true;
    }
    c->df1_ack = v;
}

// PaulaNET Phase 4: lifts `xfer` ({"v":N}) out of a 200 poll body and BLANKS it before any flat lookup (its `v` must
// never be read as anything else's). The server sends it on every body to a board that sends xferAck.
static void dc_take_xfer(device_client_t *c, char *json) {
    static char obj[64];   // {"v":4294967295,"ip":"255.255.255.255","standby":1} is 51 (device-limits test; 48 before standby); static: see the STACK note
    if (!json_object(json, "xfer", obj, sizeof obj, true)) return;
    uint32_t v;
    if (!json_u32_strict(obj, "v", &v)) return;
    c->send_version = v;
    c->send_seen = true;
    uint32_t sb;
    c->send_standby = json_u32_strict(obj, "standby", &sb) && sb == 1;   // (absent: serving)
    // json_str truncates silently: 20 bytes, so a cut value is at least 19 characters and never parses (a quad is <= 15).
    char ip[20];
    uint32_t hint;
    if (json_str(obj, "ip", ip, sizeof ip) && dc_parse_ipv4(ip, &hint)) c->send_ip_hint = hint;
}

// Wi-Fi networks (2026-11-15): lifts `wifi` ({"v":N}) out of a 200 poll body and BLANKS it before any flat lookup,
// as dc_take_req does. The server sends it on every body to a board that sends wifiAck; the instruction itself is
// fetched (GET /api/device/wifi) -- the poll body has no room for a name (device-limits.test.ts).
static void dc_take_wifi(device_client_t *c, char *json) {
    static char obj[32];   // {"v":4294967295} is 16, room for a field added later; static: see the STACK note
    if (!c->_wifi_on || !json_object(json, "wifi", obj, sizeof obj, true)) return;
    uint32_t v;
    if (!json_u32_strict(obj, "v", &v)) return;
    c->wifi_version = v;
    c->wifi_seen = true;
}

// NET: volumes (fw 1.22.0): lifts `req` ({"v":N}) out of a 200 poll body and BLANKS it before any flat lookup, as
// dc_take_xfer does. The server sends it on every body to a board that sends reqAck.
static void dc_take_req(device_client_t *c, char *json) {
    static char obj[48];   // {"v":4294967295} is 16; 48 as xfer, so a field added later still fits (final review M4); static: see the STACK note
    if (!json_object(json, "req", obj, sizeof obj, true)) return;
    uint32_t v;
    if (!json_u32_strict(obj, "v", &v)) return;
    c->req_version = v;
    c->req_seen = true;
}

// Quick boot (spec 2026-12-01, "Protocol"): lifts `quickBoot` ({"version":N,"sha256":"<hex>"|null,"diskId","title",
// "label"}) out of a 200 poll body and BLANKS it before any flat lookup -- every key in it but title is also a key of
// the body's own (version, desired's sha256/diskId/label), and a quickBoot ahead of desired would otherwise be read as
// the disk to mount. Lifted whatever the build sends (a stray one must never shadow the body), acted on only once
// dc_set_qb has been called. The cursor moves on any readable version, the state only on a well-formed sha256.
static void dc_take_quick_boot(device_client_t *c, char *json) {
    // 704: the worst object is 600 bytes (a 36-character id, a title and label of escaped control characters, as
    // DC_POLL_BODY_BYTES counts it), with room for a field added later. static: see the STACK note above.
    static char obj[704];
    if (!json_object(json, "quickBoot", obj, sizeof obj, true) || !c->_qb_on) return;
    uint32_t v;
    if (!json_u32_strict(obj, "version", &v)) return;
    c->qb_ack = v;
    char sha[72];
    sha[0] = '\0';
    const bool null_sha = json_is_null(obj, "sha256");
    if (!null_sha && !(json_str(obj, "sha256", sha, sizeof sha) && dc_is_sha256_hex(sha))) {
        wf_logf(WF_WARN, "qb: quickBoot %lu has no usable sha256 -- received, not acted on", (unsigned long)v);
        return;
    }
    c->qb_known = true;
    c->qb_version = v;
    snprintf(c->qb_sha256, sizeof c->qb_sha256, "%.64s", null_sha ? "" : sha);   // 64: dc_is_sha256_hex checked it (GCC: format-truncation)
    // Best effort, as desired's: the header keeps them for the panel, and a missing one never stops a store.
    c->qb_disk_id[0] = c->qb_title[0] = c->qb_label[0] = '\0';
    json_str(obj, "diskId", c->qb_disk_id, sizeof c->qb_disk_id);
    json_str(obj, "title", c->qb_title, sizeof c->qb_title);
    json_str(obj, "label", c->qb_label, sizeof c->qb_label);
}

// "qb=<64 hex>|0&qbAck=N[&qbOn=1&qbT=<ready>.<first>]" once dc_set_qb has been called, "" otherwise. qb is the slot as
// it is right now (0 = empty), qbAck the last quickBoot.version received; qbOn and qbT only on a boot that loaded DF0
// from the slot, the same on every request of it. The poll and the tap send the same (a tap can be a power-on's first
// request: the server adopts the slot there too). At most DC_QB_PARAMS_MAX bytes + NUL, written straight into the
// caller's path (no buffer of its own: .bss); `sep` goes first when anything is written. Returns the bytes written.
static int dc_qb_params(const device_client_t *c, char *out, size_t cap, const char *sep) {
    if (cap == 0) return 0;
    out[0] = '\0';
    if (!c->_qb_on) return 0;
    int n = snprintf(out, cap, "%sqb=%s&qbAck=%lu", sep, c->_qb_slot[0] ? c->_qb_slot : "0", (unsigned long)c->qb_ack);
    if (c->_qb_boot && n > 0 && (size_t)n < cap)
        n += snprintf(out + n, cap - (size_t)n, "&qbOn=1&qbT=%lu.%lu", (unsigned long)c->_qb_ready_ms,
                      (unsigned long)c->_qb_first_ms);
    if (n < 0) return 0;
    return (size_t)n >= cap ? (int)cap - 1 : n;   // cut short (never, at the sizes the callers give): what is there
}

void dc_set_qb(device_client_t *c, const char *slot_sha256) {
    c->_qb_on = true;
    snprintf(c->_qb_slot, sizeof c->_qb_slot, "%s", slot_sha256 ? slot_sha256 : "");
}

void dc_set_qb_boot(device_client_t *c, uint32_t ready_ms) {
    c->_qb_boot = true;
    c->_qb_ready_ms = ready_ms;
}

void dc_set_qb_first(device_client_t *c, uint32_t first_ms) { c->_qb_first_ms = first_ms; }

bool dc_parse_ipv4(const char *s, uint32_t *out) {
    uint32_t v = 0;
    for (int part = 0; part < 4; part++) {
        if (part > 0) { if (*s != '.') return false; s++; }
        if (*s < '0' || *s > '9') return false;
        unsigned n = 0;
        int digits = 0;
        while (*s >= '0' && *s <= '9') {
            if (++digits > 3) return false;
            n = n * 10u + (unsigned)(*s - '0');
            s++;
        }
        if (n > 255u) return false;
        v = v << 8 | n;
    }
    if (*s != '\0' || v == 0u) return false;
    *out = v;
    return true;
}

void dc_set_send(device_client_t *c, uint32_t acked_version, char rx) {
    c->_send_on = true;
    c->_send_ack = acked_version;
    c->_send_rx = (rx == 'c' || rx == 'r' || rx == 'u') ? rx : '-';
}

void dc_set_req(device_client_t *c, uint32_t acked_version, int proto, bool browse, bool write) {
    c->_req_on = true;
    c->_req_ack = acked_version;
    c->_req_proto = (proto >= 2 && proto <= 6) ? (uint8_t)proto : 0;   // 5: Transfer 2.6 (fw 1.23.1); 6: 2.9 (fw 1.24.0)
    c->_req_browse = browse;
    c->_req_write = write && proto >= 4 && proto <= 6;
}

bool dc_drive_take(device_client_t *c, uint32_t *seq, df1_mode_t *mode) {
    if (!c->drive_owed) return false;
    c->drive_owed = false;
    *seq = c->drive_want_seq;
    *mode = (df1_mode_t)c->drive_want_mode;
    return true;
}

void dc_drive_handled(device_client_t *c, uint32_t seq) { c->drive_ack = seq; }

void dc_set_orig(device_client_t *c, bool present, bool active, orig_mode_t mode) {
    c->_orig_capable = true;
    c->_orig_present = present;
    c->_orig_active = active;
    c->_orig_mode = (uint8_t)mode;
}

#if DC_FLOPPY_POWER
void dc_set_floppy_power(device_client_t *c, bool present) {
    c->_floppy_sensed = true;
    c->_floppy_power = present;
}
#endif

bool dc_orig_take(device_client_t *c, uint32_t *seq, orig_mode_t *mode) {
    if (!c->orig_owed) return false;
    c->orig_owed = false;
    *seq = c->orig_want_seq;
    *mode = (orig_mode_t)c->orig_want_mode;
    return true;
}

void dc_orig_handled(device_client_t *c, uint32_t seq, orig_mode_t mode) {
    c->orig_ack = seq;
    c->_orig_mode = (uint8_t)mode;
}

bool dc_orig_report_owed(const device_client_t *c) {
    return c->_orig_capable &&
           (!c->_orig_sent_valid || c->_orig_sent_mode != c->_orig_mode || c->_orig_sent_ack != c->orig_ack);
}

bool dc_drive_report_owed(const device_client_t *c) {
    return c->_df1_capable &&
           (!c->_drive_sent_valid || c->_drive_sent_mode != c->_df1_mode ||
            c->_drive_sent_ack != c->drive_ack);
}

static dc_state_t dc_handle_poll_body(device_client_t *c, const char *json) {
    // OLED layouts (spec 2026-10-04 §6): the server's display version, read
    // before anything about the disk can return early. Absent (an older
    // server, or no layout ever published) leaves the cursor alone; strict, so
    // a wrapped or malformed number is not mistaken for a version.
    //
    // A version BELOW the ack is a server-side reset, not news: the cursor
    // belongs to another device row (a re-paired board, whose stored ack is
    // the old row's). The server sends displayVersion on every poll body when
    // the board sends displayAck, so this is seen at the first 200. Start
    // over: ack 0, so a positive version is fetched once and 0 owes nothing.
    //
    // Final review I1: the reset must also take the OLD row's layout off the
    // glass. A positive version does that by being fetched; version 0 fetches
    // nothing, so it raises display_reset_to_default and main.c puts the
    // panel's default on under version 0 (the same-boot re-pair's path).
    // The server wakes the poll on ANY ack/version mismatch, so a stale
    // higher ack seeded across a reboot reaches this at the first poll.
    uint32_t dv;
    if (json_u32_strict(json, "displayVersion", &dv)) {
        if (dv < c->display_ack) {
            c->display_ack = 0;
            c->display_error[0] = '\0';
            if (dv == 0) c->display_reset_to_default = true;
        }
        c->display_want = dv;
    }

    uint32_t version = 0;
    if (!json_u32(json, "version", &version)) {
        // Can't even read the reconciliation counter: nothing here can be
        // trusted enough to act on. Treat like any other transient fault.
        return dc_enter_backoff(c);
    }

    if (json_is_null(json, "desired")) {
        // Final review m6: nothing is (to be) mounted, so there is no title
        // whose next disk is worth fetching. Cleared on delivery -- before the
        // hold, which only delays releasing the disk, not the server's word --
        // so a board that keeps its `next` from before an eject never
        // preloads a disk of a title no longer mounted. (The server sends no
        // `next` with desired: null, which dc_take_next reads as "nothing
        // said".) The verified record, if any, is left alone: it is only ever
        // published when a later desired names its exact digest.
        // Network mode: next is the driver disk, which DF1 holds whatever DF0 does -- the server sends it with
        // desired: null too (ruling 6).
        if (c->_df1_mode != DF1_MODE_NET) {
            c->preload.next_sha256[0] = '\0';
            c->preload.next_disk_id[0] = '\0';
            c->preload.next_disk_no = 0;
        }
        if (dc_held(c)) { c->state = DC_IDLE_POLL; return c->state; }
        // The one explicit, unambiguous eject instruction. No fetch is
        // needed -- the transition is "hold no disk", which is complete
        // the instant it is acted on. Task 8: that now includes publishing
        // SLOT_NONE, so track_cache_get() actually stops streaming rather
        // than only this struct's bookkeeping saying nothing is mounted.
        psram_publish_slot(SLOT_NONE);
        c->_fetch_title[0] = '\0';
        c->_fetch_label[0] = '\0';
        c->_fetch_disk_no = c->_fetch_disk_count = 0;
        dc_emit(c, DC_OBS_EJECTED, 0, 0);
        // write_protected is meaningless with nothing mounted -- pass true
        // anyway (rather than leaving whatever the previous disk reported)
        // so a stale "writable" can never survive an eject in this field.
        dc_complete_transition(c, version, "", "", true);
        // A real transition: `since` has advanced, so the next poll is a
        // genuine long poll again. This -- not merely receiving a 200 --
        // is what earns a backoff reset (see dc_step's case 200).
        dc_backoff_reset(c);
        c->state = DC_IDLE_POLL;
        return c->state;
    }

    dc_desired_t d;
    memset(&d, 0, sizeof d);
    if (!json_str(json, "sha256", d.sha256, sizeof d.sha256) || d.sha256[0] == '\0') {
        // "desired" present but the one field that identifies what to
        // fetch is missing or itself null -- malformed, not an
        // instruction. Never guess at a disk change from this.
        return dc_enter_backoff(c);
    }
    // diskId is read best-effort -- display metadata, never gates a fetch.
    json_str(json, "diskId", d.disk_id, sizeof d.disk_id);

    // Likewise the human-readable identity, which the server has sent all
    // along (src/lib/mount.ts) and this device used to discard. Best-effort
    // in the strongest sense: a missing or malformed title must never stop a
    // disk mounting -- the drive's job is to hold the disk, and a blank line
    // on a display is not a reason to refuse. json_str leaves the buffer
    // untouched and returns false when the key is absent, so the memset of
    // these fields below is what guarantees a stale title cannot survive
    // into a different disk.
    c->_fetch_title[0] = '\0';
    c->_fetch_label[0] = '\0';
    c->_fetch_disk_no = c->_fetch_disk_count = 0;
    json_str(json, "game",  c->_fetch_title, sizeof c->_fetch_title);
    json_str(json, "label", c->_fetch_label, sizeof c->_fetch_label);
    json_u32(json, "diskNo",    &c->_fetch_disk_no);
    json_u32(json, "diskCount", &c->_fetch_disk_count);
    // writeProtected fails safe: if it's absent or not a JSON boolean, this
    // disk is treated as write-protected, not writable. The two ways to
    // get this wrong are not symmetric -- presenting a genuinely
    // read-only disk as writable risks a write the server never agreed to
    // accept, where the reverse only costs a write the host will retry as
    // read-only. memset above already zeroed the struct (false), so the
    // safe default has to be set explicitly here, before the real value
    // (if present) overwrites it.
    d.write_protected = true;
    json_bool(json, "writeProtected", &d.write_protected);
    d.version = version;
    d.present = true;

    if (!c->_refetch && c->mounted_sha256[0] != '\0' && strcmp(d.sha256, c->mounted_sha256) == 0) {
        // Already holding exactly this disk: nothing to fetch. Catching
        // `since` up here (rather than leaving it behind version after
        // version) avoids re-attempting this same no-op every poll.
        dc_complete_transition(c, version, d.sha256, d.disk_id, d.write_protected);
        // Not redundant with the DC_OBS_MOUNTED after a fetch: on a board that
        // rebooted with its disk still in PSRAM, or one whose display was
        // attached later, this reconciliation poll is the ONLY place the
        // title is ever spoken. Without it the panel would read LOADED with
        // no name until the next time the operator changed disks.
        dc_emit(c, DC_OBS_MOUNTED, 0, 0);
        dc_backoff_reset(c);   // `since` advanced: a productive poll
        c->state = DC_IDLE_POLL;
        return c->state;
    }

    if (dc_digest_is_blocked(c, d.sha256)) {
        // Known unfetchable; keep polling without retrying it -- but not
        // instantly. This is the short-circuit that made the storm
        // self-sustaining: no request goes out at all here, so without a
        // delay main.c would re-enter dc_step immediately, poll again
        // (answered at once, since `since` is still behind `version`), and
        // land right back here at full TLS-handshake rate.
        return dc_enter_backoff(c);
    }

    if (dc_held(c)) { c->state = DC_IDLE_POLL; return c->state; }

    // Multi-disk §4.4: the disk wanted is the one already verified in the idle
    // slot -- publish it, with no fetch. All three conditions, never fewer:
    //   * a record exists;
    //   * it is for THE slot a fetch would have written (psram_inactive_slot()),
    //     so the active slot -- what the Amiga reads now -- is never the one
    //     "swapped in", and a record left over from before an eject or a
    //     second swap cannot name a slot that has since changed role;
    //   * its digest is DESIRED's digest, not next's (R2).
    // A forced refetch means the server's copy must be fetched afresh, so it
    // never takes this path. The hold was checked just above: a held swap
    // waits here exactly as a fetch would, and happens on a later poll.
    // Phase 3: a preload in SLOT_NET is never psram_inactive_slot(), so the
    // driver disk is never swapped into DF0 here.
    if (!c->_refetch && c->preload.slot != SLOT_NONE &&
        c->preload.slot == psram_inactive_slot() &&
        strcmp(c->preload.sha256, d.sha256) == 0) {
        wf_logf(WF_INFO, "swap: %.12s from preloaded slot %d", d.sha256, c->preload.slot);
        c->state = DC_SWAPPING;
        psram_publish_slot(c->preload.slot);
        dc_preload_drop(c);
        dc_complete_transition(c, d.version, d.sha256, d.disk_id, d.write_protected);
        dc_emit(c, DC_OBS_MOUNTED, 0, 0);
        c->state = DC_IDLE_POLL;
        dc_backoff_reset(c);
        return c->state;
    }

    return dc_fetch_image(c, &d);
}

void dc_init(device_client_t *c, transport_t *t, clock_ms_fn now,
            const char *host, const char *token) {
    memset(c, 0, sizeof *c);
    c->t = t;
    c->now = now;
    c->host = host;
    c->token = token;
    c->port = 443;            // dc_set_server changes both
    c->host_header = host;
    // since is always 0 at boot and lives only in RAM -- see device_client.h
    // and spec §4.1. Nothing here persists it.
    c->state = (token && token[0]) ? DC_IDLE_POLL : DC_UNPROVISIONED;
    c->preload.slot = SLOT_NONE;   // 0 is a real slot; memset's zero is not "none"
    // Every build from 1.7.0 can take a layout (spec 2026-10-04 §6).
    c->display_layouts = true;
}

void dc_network_changed(device_client_t *c) {
    dc_abandon(c);
    dc_backoff_reset(c);
}

void dc_set_boot(device_client_t *c, uint32_t id, bool ota) {
    c->_boot_id = id;
    c->_boot_ota = ota;
}

// "boot=<8 hex>[&ota=1]" for a set boot id, "" otherwise (dc_set_boot). At most 20 bytes + NUL.
static void dc_boot_params(const device_client_t *c, char out[24]) {
    out[0] = '\0';
    if (c->_boot_id == 0) return;
    snprintf(out, 24, "boot=%08lx%s", (unsigned long)c->_boot_id, c->_boot_ota ? "&ota=1" : "");
}

// Server override (1.13.0; see device_client.h).
void dc_set_server(device_client_t *c, int port, const char *host_header) {
    c->port = port;
    c->host_header = host_header;
}

void dc_set_server_report(device_client_t *c, bool custom, bool noverify) {
    c->_server_report = true;
    c->_server_custom = custom;
    c->_server_noverify = noverify;
}

// Escapes `"` and `\` (the two bytes that would break out of a JSON string)
// and replaces any control byte with a space, copying at most out_len - 1
// bytes of input into `out`. `err` is firmware-authored text (a short
// static string or errno-derived message), never network input, but the
// status report is still JSON we are constructing by hand, and an
// unescaped quote in it would produce a malformed body silently.
static void dc_json_escape(char *out, int out_len, const char *in) {
    int n = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p; p++) {
        if (*p == '"' || *p == '\\') {
            if (n + 2 > out_len - 1) break;
            out[n++] = '\\';
            out[n++] = (char)*p;
        } else if (*p < 0x20) {
            if (n + 1 > out_len - 1) break;
            out[n++] = ' ';
        } else {
            if (n + 1 > out_len - 1) break;
            out[n++] = (char)*p;
        }
    }
    out[n] = '\0';
}

// One-shot, unauthenticated registration (spec §7; see device_client.h).
// Builds {pairingCode, firmwareVersion, macAddress} and posts it with no
// bearer at all (http_build_request(..., NULL, ...) omits the Authorization
// header entirely) -- deliberately, since the pairing code IS the
// credential here, and sending c->token (which may well be a stale or
// placeholder value the caller passed to dc_init just to get a
// transport/host-bearing device_client_t) would be actively misleading
// about what authenticates this one request.
//
// pairing_code/firmware_version/mac are firmware-authored or compile-time
// values, not network input, but are still escaped before landing in
// hand-built JSON for the same reason dc_report_status escapes `err`.
//
// On a 200 whose body has a non-empty `token`, persists it via
// token_store_save() (never logged -- see device_client.h) and returns
// DC_REG_OK. A 400 whose body's `error` field is exactly
// "invalid_or_used_code" returns DC_REG_BAD_CODE (spec D-4b-4: terminal,
// not retryable) and stores nothing. Any other outcome -- transport
// failure, a different 400, another non-200 status, or a 200 body missing
// `token` -- returns DC_REG_RETRY and stores nothing.
dc_register_result_t dc_register(device_client_t *c, const char *pairing_code,
                 const char *firmware_version, const char *mac) {
    // static: see the STACK note above. dc_register runs only from
    // core1_main's registration loop, one call at a time, and never while
    // dc_step or dc_report_status is on the stack.
    // fv_esc is sized from DC_STATUS_VER_BYTES, not a literal: a board that
    // could REGISTER a version it may not REPORT would send two different
    // identities for one image. dc_json_escape truncates silently, so at 32
    // a version past 31 characters registered short and then changed on the
    // first heartbeat -- reading as an unrecognised build in between.
    static char pc_esc[80], fv_esc[DC_STATUS_VER_BYTES], mac_esc[32];
    // No pairing code at all is terminal, and known without asking (review
    // of feat/wifi-networks, I-1). A board kept paired by its token alone
    // stores no code; once that token is revoked the only way on is a fresh
    // code from a person. The server would answer an empty code 400
    // invalid_body, which is DC_REG_RETRY below -- a board retrying for ever,
    // across power cycles, with the setup page never opening. Nothing is sent.
    if (!pairing_code || pairing_code[0] == '\0') return DC_REG_BAD_CODE;
    dc_json_escape(pc_esc, sizeof pc_esc, pairing_code);
    dc_json_escape(fv_esc, sizeof fv_esc, firmware_version);
    dc_json_escape(mac_esc, sizeof mac_esc, mac);

    // Firmware self-update (piece 2b): register declares the protocol the
    // same way status does -- only when a report has been set AND it opted
    // in, never as a bare claim from an unset report.
    char reg_tail[32] = "";  // Sized for literal (18) + int width (11) + NUL; gcc -Wformat-truncation
    if (c->_fw_report && c->_fw_report->update_protocol > 0) {
        snprintf(reg_tail, sizeof reg_tail, ",\"updateProtocol\":%d",
                 c->_fw_report->update_protocol);
    }

    static char body[DC_REGISTER_BODY_BYTES];
    int body_len = snprintf(body, sizeof body,
        "{\"pairingCode\":\"%s\",\"firmwareVersion\":\"%s\",\"macAddress\":\"%s\"%s}",
        pc_esc, fv_esc, mac_esc, reg_tail);
    // Review round 1, Important I-2: every failure path below calls
    // dc_enter_backoff() -- the same exponential-from-the-floor, jittered,
    // capped backoff dc_step()/dc_fetch_image() already use -- rather than
    // just returning false. Without it, main.c's register loop (which reads
    // c->backoff_ms and sleeps on it) always saw 0 for a fresh
    // device_client_t, so a bad or already-used pairing code hammered the
    // deliberately UNAUTHENTICATED /api/device/register endpoint at a flat
    // 1 req/s forever instead of backing off. Note dc_enter_backoff()
    // returns dc_state_t, not bool -- DC_BACKOFF is nonzero, so
    // `return dc_enter_backoff(c);` from this bool-returning function would
    // silently return true on every failure. Each call site below is
    // deliberately its own statement, discarding that return value, with an
    // explicit `return false;` beside it.
    if (body_len < 0 || body_len >= (int)sizeof body) {
        dc_enter_backoff(c);
        return DC_REG_RETRY;
    }

    static char req[DC_REGISTER_REQ_BYTES];
    int req_len = http_build_request(req, sizeof req, "POST", DC_REGISTER_PATH,
                                     c->host_header, NULL, body);
    if (req_len < 0) {
        dc_enter_backoff(c);
        return DC_REG_RETRY;
    }

    // static: see the STACK note above. `resp` and `token` hold the
    // device token on the success path, so both are wiped before every
    // return below rather than left sitting in BSS for the life of the
    // process -- main.c's own copy is the one that persists.
    static dc_body_buf_t resp;
    resp.len = 0;
    resp.truncated = false;
    resp.buf[0] = '\0';
    static http_resp_t r;
    static char token[TOKEN_STORE_MAX_LEN + 1];

    bool ok = dc_exchange(c, req, req_len, dc_body_sink, &resp, &r,
                             // A single-use pairing code: never resend this one.
                             /*retryable=*/false);
    if (!ok || !r.body_complete || resp.truncated) {
        // resp.truncated: the register response is a small fixed-shape
        // object and cannot legitimately overrun DC_POLL_BODY_BYTES, so a
        // truncated one is not a response worth parsing an error or a
        // token out of.
        memset(&resp, 0, sizeof resp);
        dc_enter_backoff(c);
        return DC_REG_RETRY;
    }

    if (r.status != 200) {
        // Spec D-4b-4: a 400 body naming invalid_or_used_code is
        // terminal, not retryable -- the pairing code is single-use with
        // a 10-minute TTL and cannot become valid again. Every other
        // non-200 (including a different 400 body) stays retryable, same
        // as before this distinction existed.
        static char err[32];
        bool bad_code = r.status == 400 &&
            json_str(resp.buf, "error", err, sizeof err) &&
            strcmp(err, "invalid_or_used_code") == 0;
        memset(&resp, 0, sizeof resp);
        dc_enter_backoff(c);
        return bad_code ? DC_REG_BAD_CODE : DC_REG_RETRY;
    }

    if (!json_str(resp.buf, "token", token, sizeof token) || token[0] == '\0') {
        memset(&resp, 0, sizeof resp);
        memset(token, 0, sizeof token);
        dc_enter_backoff(c);
        return DC_REG_RETRY;
    }

    bool saved = token_store_save(token);
    memset(&resp, 0, sizeof resp);
    memset(token, 0, sizeof token);
    if (!saved) {
        dc_enter_backoff(c);
        return DC_REG_RETRY;
    }
    dc_backoff_reset(c);
    return DC_REG_OK;
}

// Sends one status heartbeat (spec §4.3, §10; see device_client.h for the
// null-vs-omitted contract). Shares dc_exchange -- the same connect/write/
// read loop dc_step and dc_fetch_image use -- rather than duplicating it;
// only the request bytes (a POST with a body, built via the same
// http_build_request the GET call sites use) differ.
//
// mountedSha256 and mountedDiskId are reported as explicit JSON null when
// nothing is mounted (c->mounted_sha256[0] == '\0'), never omitted: an
// absent key tells the server "no opinion, leave the column alone", while
// null says "I am holding no disk" -- reporting the wrong one leaves a
// stale disk showing in the operator UI after an eject.
//
// Best-effort as far as `backoff_ms`/`state` go: a connect/write/read
// failure or an unexpected status here does not touch either -- the poll
// loop is what keeps the device from looking dead (spec: "a device with a
// broken status path but a healthy poll loop still reads as recently
// seen"). The one exception is 401: the token is dead everywhere it
// appears, so this halts exactly as the poll and image endpoints do.
//
// The return value is NOT best-effort, though (fix round 1): the caller
// needs to know whether the report actually reached the server before it
// updates its own idea of "what I last told the server", or the two can
// drift -- see the header comment.
bool dc_report_status(device_client_t *c, int psram_free, int rssi, const char *err,
                      const char *fw_version) {
    bool mounted = c->mounted_sha256[0] != '\0';

    // static: see the STACK note above. Called only from core1_main's
    // loop, never re-entrantly and never from an interrupt.
    static char sha_field[80];
    snprintf(sha_field, sizeof sha_field, mounted ? "\"%s\"" : "null", c->mounted_sha256);

    static char disk_field[80];
    snprintf(disk_field, sizeof disk_field, mounted ? "\"%s\"" : "null", c->mounted_disk_id);

    static char err_field[DC_STATUS_ERR_BYTES + 2];
    if (err) {
        static char esc[DC_STATUS_ERR_BYTES];
        dc_json_escape(esc, sizeof esc, err);
        snprintf(err_field, sizeof err_field, "\"%s\"", esc);
    } else {
        snprintf(err_field, sizeof err_field, "null");
    }

    // Escaped like the error string. The version is a compile-time constant
    // today, but it reaches this function as a `const char *`, and a body
    // that can be made invalid by its input is a body that eventually will
    // be. NULL reports null rather than omitting the key -- the same honesty
    // rule mountedSha256 follows, since an absent key means "no opinion" to
    // the server and leaves its column alone.
    static char ver_field[DC_STATUS_VER_BYTES + 2];
    if (fw_version) {
        static char ver_esc[DC_STATUS_VER_BYTES];
        dc_json_escape(ver_esc, sizeof ver_esc, fw_version);
        snprintf(ver_field, sizeof ver_field, "\"%s\"", ver_esc);
    } else {
        snprintf(ver_field, sizeof ver_field, "null");
    }

    // Firmware self-update (piece 2b): an opted-in report (update_protocol
    // > 0) appends updateProtocol/firmwareUpdateState/firmwareUpdateError/
    // firmwareInstructionAck; a board that has not opted in sends none of
    // them, not even as null -- claiming the capability at all is an
    // assertion this board can act on an update, which an unset report
    // must never make.
    static char fw_tail[DC_STATUS_ERR_BYTES + 160];
    fw_tail[0] = '\0';
    if (c->_fw_report && c->_fw_report->update_protocol > 0) {
        const dc_fw_report_t *f = c->_fw_report;
        static char st_field[40], er_field[DC_STATUS_ERR_BYTES + 2];
        if (f->state) {
            static char st_esc[32];
            dc_json_escape(st_esc, sizeof st_esc, f->state);
            snprintf(st_field, sizeof st_field, "\"%s\"", st_esc);
        } else snprintf(st_field, sizeof st_field, "null");
        if (f->error) {
            static char er_esc[201];
            dc_json_escape(er_esc, sizeof er_esc, f->error);
            snprintf(er_field, sizeof er_field, "\"%s\"", er_esc);
        } else snprintf(er_field, sizeof er_field, "null");
        snprintf(fw_tail, sizeof fw_tail,
                 ",\"updateProtocol\":%d,\"firmwareUpdateState\":%s,"
                 "\"firmwareUpdateError\":%s,\"firmwareInstructionAck\":%lu",
                 f->update_protocol, st_field, er_field, (unsigned long)f->instruction_ack);
    }

    // nfcReader: "present"/"absent" once main.c knows, and no key at all
    // before then -- an absent key leaves the server's column alone, which is
    // what older firmware (no reader support at all) also sends.
    static char nfc_tail[32];
    nfc_tail[0] = '\0';
    if (c->_nfc_reader[0]) {
        snprintf(nfc_tail, sizeof nfc_tail, ",\"nfcReader\":\"%s\"", c->_nfc_reader);
    }

    // trackMaxBytes: the longest track this build's PSRAM slots hold. The
    // server refuses to mount a disk with longer tracks here (an HFE with a
    // long-track format) instead of sending an image image_loader.c would
    // reject whole. A board built before this field existed sends nothing,
    // and the server assumes 13312, which is what those builds held.
    // preload (multi-disk §4.3): always sent, null when the idle slot holds
    // nothing -- "show both values of a state". Loading names the digest being
    // fetched (next's); ready names the digest verified in the slot.
    static char preload_tail[112];   // 106 at most: 22 + 64 hex + 20 (+ NUL)
    if (c->preload.loading || c->preload.slot != SLOT_NONE) {
        snprintf(preload_tail, sizeof preload_tail,
                 ",\"preload\":{\"sha256\":\"%s\",\"state\":\"%s\"}",
                 c->preload.loading ? c->preload.next_sha256 : c->preload.sha256,
                 c->preload.loading ? "loading" : "ready");
    } else {
        snprintf(preload_tail, sizeof preload_tail, ",\"preload\":null");
    }

    // OLED layouts (spec 2026-10-04 §6): the capability, the display cursor
    // (the version HANDLED, applied or rejected) and the last refusal's
    // reason, null when it was applied -- both values of the state, always.
    // The reason is layout_decode's text (or main.c's), which can carry
    // quotes or colons, so it is escaped like `err`. Its 47 characters escape
    // to at most 94.
    // 162 at most: 22 (displayLayouts) + 28 (displayVersion) + 16 (key) + 96
    // (94 escaped bytes and the two quotes). test_status_body_fits_at_maximum
    // checks the whole all-quotes reason arrives, closing quote included.
    static char display_tail[168];   // 162 + NUL; trimmed from 192 for the I2C list (header note)
    if (c->display_layouts) {
        static char de_field[2 * sizeof c->display_error + 2];
        if (c->display_error[0]) {
            static char de_esc[2 * sizeof c->display_error];
            dc_json_escape(de_esc, sizeof de_esc, c->display_error);
            snprintf(de_field, sizeof de_field, "\"%s\"", de_esc);
        } else snprintf(de_field, sizeof de_field, "null");
        snprintf(display_tail, sizeof display_tail,
                 ",\"displayLayouts\":true,\"displayVersion\":%lu,\"displayError\":%s",
                 (unsigned long)c->display_ack, de_field);
    } else {
        display_tail[0] = '\0';
    }

    // SEL1 (spec §6 step 0): both readings, both values, once main.c knows.
    // 34 bytes at most; DC_STATUS_BODY_BYTES had 63 to spare (header note).
    static char sel1_tail[48];
    const bool sel1_wired_sent = c->_sel1_wired, df1_seen_sent = c->_df1_seen;
    if (c->_sel1_known) {
        snprintf(sel1_tail, sizeof sel1_tail, ",\"sel1Wired\":%s,\"df1Seen\":%s",
                 c->_sel1_wired ? "true" : "false", c->_df1_seen ? "true" : "false");
    } else {
        sel1_tail[0] = '\0';
    }

    // DF1 (Task 15): the digest DF1 serves, null when it serves nothing --
    // both values, from every DF1-capable build; no key at all from one that
    // is not. 79 bytes at most (header note on DC_STATUS_BODY_BYTES).
    static char df1_tail[96];
    if (c->_df1_capable) {
        const int s = psram_df1_slot();
        if (s == SLOT_NET && (c->_df1_mode == DF1_MODE_NEXT || c->_df1_mode == DF1_MODE_NET) &&
            c->df1_pick.sha256[0])
            snprintf(df1_tail, sizeof df1_tail, ",\"df1Sha256\":\"%s\"", c->df1_pick.sha256);   // the pick
        else if (s != SLOT_NONE && s == c->preload.slot && c->preload.sha256[0])
            snprintf(df1_tail, sizeof df1_tail, ",\"df1Sha256\":\"%s\"", c->preload.sha256);
        else snprintf(df1_tail, sizeof df1_tail, ",\"df1Sha256\":null");
    } else df1_tail[0] = '\0';

    // Second drive (Phase 3): the setting as applied and its ack. 46 at most.
    static char drive_tail[64];
    const uint8_t drive_mode_sent = c->_df1_mode;
    const uint32_t drive_ack_sent = c->drive_ack;
    if (c->_df1_capable)
        snprintf(drive_tail, sizeof drive_tail, ",\"secondDrive\":\"%s\",\"driveVersion\":%lu",
                 df1_mode_wire((df1_mode_t)c->_df1_mode), (unsigned long)c->drive_ack);
    else drive_tail[0] = '\0';

    // Rev C's original drive: the stored setting, its ack, and this power-on's facts. 81 bytes at most.
    static char orig_tail[96];
    const uint8_t orig_mode_sent = c->_orig_mode;
    const uint32_t orig_ack_sent = c->orig_ack;
    if (c->_orig_capable)
        snprintf(orig_tail, sizeof orig_tail,
                 ",\"origDrive\":{\"mode\":\"%s\",\"version\":%lu,\"present\":%s,\"active\":%s}",
                 orig_mode_wire((orig_mode_t)c->_orig_mode), (unsigned long)c->orig_ack,
                 c->_orig_present ? "true" : "false", c->_orig_active ? "true" : "false");
    else orig_tail[0] = '\0';

    // Phase 3 (plan 2026-10-12 ruling 13): Network mode's readings, only in Network mode. "driver" and "amigaIp"
    // only when known -- an absent key is "not yet", never a zero. "shared":true only in shared-IP mode (the Amiga
    // uses the board's own address, pnet_shared.h). 110 bytes at most (header note); the buffer is larger than that
    // because GCC's -Wformat-truncation sizes drv[] and ip[] by their capacity, not their longest content (CI, 2026-11-16).
    static char net_tail[160];
    const dc_net_t net_sent = c->_net;
    if (c->_net.on) {
        char drv[32] = "", ip[56] = "";
        if (c->_net.driver_seen)
            snprintf(drv, sizeof drv, "\"driver\":%lu,",
                     (unsigned long)(c->_net.driver_s > 999999u ? 999999u : c->_net.driver_s));
        if (c->_net.amiga_ip) {
            const uint32_t a = c->_net.amiga_ip;
            snprintf(ip, sizeof ip, "\"amigaIp\":\"%u.%u.%u.%u\",%s", (unsigned)(a >> 24), (unsigned)(a >> 16 & 255u),
                     (unsigned)(a >> 8 & 255u), (unsigned)(a & 255u), c->_net.shared ? "\"shared\":true," : "");
        } else if (c->_net.shared) snprintf(ip, sizeof ip, "\"shared\":true,");
        snprintf(net_tail, sizeof net_tail, ",\"net\":{%s%s\"framesIn\":%lu,\"framesOut\":%lu}", drv, ip,
                 (unsigned long)(c->_net.frames_in > 999999999u ? 999999999u : c->_net.frames_in),
                 (unsigned long)(c->_net.frames_out > 999999999u ? 999999999u : c->_net.frames_out));
    } else net_tail[0] = '\0';

    // Server override (1.13.0): which server this board talks to, both values, once main.c says. 43 bytes at
    // most (header note on DC_STATUS_BODY_BYTES).
    static char server_tail[48];
    if (c->_server_report)
        snprintf(server_tail, sizeof server_tail, ",\"server\":{\"custom\":%s,\"tls\":\"%s\"}",
                 c->_server_custom ? "true" : "false", c->_server_noverify ? "noverify" : "verify");
    else server_tail[0] = '\0';

#if WF_ROM_HOST
    // The combined board (dc_set_rom): the body and the request in the caller's buffers (PSRAM, room for `rom`), never
    // static ones (3.8 KB of SRAM the heap keeps); a client without them reports nothing on this board.
    if (!c->_rom || !c->_rom->status_body || !c->_rom->status_req) return false;
    char *const body = c->_rom->status_body;
    const size_t body_cap = (size_t)c->_rom->status_body_cap;
#define DC_SB_CAP body_cap
#else
    static char body[DC_STATUS_BODY_BYTES];
#define DC_SB_CAP sizeof body
#endif
    int body_len = snprintf(body, DC_SB_CAP,
        "{\"mountedSha256\":%s,\"mountedDiskId\":%s,\"version\":%lu,"
        "\"error\":%s,\"psramFree\":%d,\"firmwareVersion\":%s,\"rssi\":%d,"
        "\"trackMaxBytes\":%u%s%s%s%s%s%s%s%s%s%s%s",
        sha_field, disk_field, (unsigned long)c->mounted_version,
        err_field, psram_free, ver_field, rssi, (unsigned)TRACK_MAX_BYTES, fw_tail, nfc_tail,
        display_tail, preload_tail,
        // playsHd: only from a build with the drive-ID responder (HD spec §5.5).
        c->_plays_hd ? ",\"playsHd\":true" : "",
        sel1_tail, df1_tail, drive_tail, orig_tail, net_tail, server_tail);
    if (body_len < 0 || body_len >= (int)DC_SB_CAP) return false; // should never happen; give up quietly
#if DC_FLOPPY_POWER
    // Rev D's floppy power (dc_set_floppy_power), straight into the body like the keys below. 25 bytes.
    if (c->_floppy_sensed) {
        int k = snprintf(body + body_len, DC_SB_CAP - (size_t)body_len, ",\"floppy\":{\"power\":%s}",
                         c->_floppy_power ? "true" : "false");
        if (k > 0 && body_len + k + 1 < (int)DC_SB_CAP) body_len += k;
        else body[body_len] = '\0';
    }
#endif
    // The boot I2C scan, written straight into the body (no tail buffer of its own: .bss), then the
    // closing brace. "" until the scan is done, or from a client never given one.
    body_len += i2c_scan_json(c->_i2c, body + body_len, DC_SB_CAP - (size_t)body_len);
    // The boot trail and the newest tag failure (1.18.2), likewise straight into the body; each only until heard.
    // A key that would not fit (it cannot, at the sizes above) is left out and stays owed -- never the report.
    bool boot_sent = false, fail_sent = false;
    if (c->_last_boot_owed) {
        int k = snprintf(body + body_len, DC_SB_CAP - (size_t)body_len, ",\"lastBoot\":%s", c->_last_boot);
        if (k > 0 && body_len + k + 1 < (int)DC_SB_CAP) { body_len += k; boot_sent = true; }
        else body[body_len] = '\0';
    }
    if (c->_nfc_fail_owed) {
        static char esc[2 * sizeof c->_nfc_fail + 2];
        dc_json_escape(esc, sizeof esc, c->_nfc_fail);
        int k = snprintf(body + body_len, DC_SB_CAP - (size_t)body_len, ",\"nfcFail\":\"%s\"", esc);
        if (k > 0 && body_len + k + 1 < (int)DC_SB_CAP) { body_len += k; fail_sent = true; }
        else body[body_len] = '\0';
    }
    // Disk writes lost since boot, likewise; before upKey, which can wait longer.
    const uint32_t wfail = c->_write_fail ? *c->_write_fail : 0u;   // one read: core0 may move it
    bool wfail_sent = false;
    if (wfail && wfail != c->_write_fail_heard) {
        int k = snprintf(body + body_len, DC_SB_CAP - (size_t)body_len,
                         ",\"writeFail\":{\"n\":%lu,\"track\":%u,\"why\":\"%s\"}", (unsigned long)write_fail_count(wfail),
                         write_fail_track(wfail), write_back_key(write_fail_verdict(wfail)));
        if (k > 0 && body_len + k + 1 < (int)DC_SB_CAP) { body_len += k; wfail_sent = true; }
        else body[body_len] = '\0';
    }
    // The joins that failed before the board got online, likewise (join_log.h).
    bool joins_sent = false;
    if (c->_join_log) {
        static const char key[] = ",\"joinFail\":";
        const int room = (int)DC_SB_CAP - body_len - (int)(sizeof key - 1) - 1;   // the closing brace
        const int k = room > 1 ? join_log_json(c->_join_log, body + body_len + sizeof key - 1, (size_t)room) : 0;
        if (k > 0) {
            memcpy(body + body_len, key, sizeof key - 1);
            body_len += (int)(sizeof key - 1) + k;
            joins_sent = true;
        } else body[body_len] = '\0';
    }
    // The board key's first 4 digits (1.19.0), likewise straight into the body, until heard (ruling P13).
    bool key_sent = false;
    if (c->_up_key_owed) {
        int k = snprintf(body + body_len, DC_SB_CAP - (size_t)body_len, ",\"upKey\":\"%.4s\"", c->_up_key);
        if (k > 0 && body_len + k + 1 < (int)DC_SB_CAP) { body_len += k; key_sent = true; }
        else body[body_len] = '\0';
    }
    // Wi-Fi networks (2026-11-15): the "wifi" tail, rendered straight into the body, only while owed; left out
    // (still owed) when it does not fit -- the lastBoot rule.
    bool wifi_sent = false;
    if (c->_wifi_on && c->_wifi_owed && c->_wifi_write) {
        const int room = (int)DC_SB_CAP - body_len - 1;   // the closing brace
        int k = room > 0 ? c->_wifi_write(c->_wifi_ctx, body + body_len, room) : -1;
        if (k > 0 && k < room) { body_len += k; wifi_sent = true; }
        else body[body_len] = '\0';
    }
#if WF_ROM_HOST
    // The combined board: "kind":"combo" in every report that names its firmware (the server moves the row by it:
    // a report naming its firmware without a kind is plain floppy firmware), and the ROM host's `rom` object.
    if (c->_rom) {
        if (fw_version) {
            const char *board = c->_rom->board ? c->_rom->board(c->_rom->ctx) : NULL;
            int k = board ? snprintf(body + body_len, DC_SB_CAP - (size_t)body_len, ",\"kind\":\"combo\",\"board\":\"%.8s\"", board)
                          : snprintf(body + body_len, DC_SB_CAP - (size_t)body_len, ",\"kind\":\"combo\"");
            if (k > 0 && body_len + k + 1 < (int)DC_SB_CAP) body_len += k;
            else return false;   // (it always fits: the budget counts it)
        }
        const char *rom = c->_rom->status_json ? c->_rom->status_json(c->_rom->ctx) : "";
        if (rom && rom[0]) {
            int k = snprintf(body + body_len, DC_SB_CAP - (size_t)body_len, ",\"rom\":%s", rom);
            if (k > 0 && body_len + k + 1 < (int)DC_SB_CAP) body_len += k;
            else body[body_len] = '\0';   // (never, at DC_STATUS_BODY_COMBO_BYTES: left out, reported next time)
        }
        if (c->_rom->status_sent) c->_rom->status_sent(c->_rom->ctx);   // built in: counted as sent (rom_host.h)
    }
#endif
    if (body_len + 1 >= (int)DC_SB_CAP) return false;
    body[body_len++] = '}';
    body[body_len] = '\0';

#if WF_ROM_HOST
    char *const req = c->_rom->status_req;
    const size_t req_cap = (size_t)c->_rom->status_req_cap;
#define DC_SR_CAP req_cap
#else
    static char req[DC_STATUS_REQ_BYTES];
#define DC_SR_CAP sizeof req
#endif
    int req_len = http_build_request(req, DC_SR_CAP, "POST", DC_STATUS_PATH,
                                     c->host_header, c->token, body);
    if (req_len < 0) return false;

#undef DC_SB_CAP
#undef DC_SR_CAP
    static http_resp_t r;   // static: see the STACK note above
    bool ok = dc_exchange(c, req, req_len, dc_discard_sink, NULL, &r, /*retryable=*/true);
    if (!ok || !r.body_complete) return false; // best-effort; the poll loop is what matters

    if (r.status == 401) {
        c->state = DC_HALTED; // token is dead; 401 anywhere halts
        return false;
    }
    const bool accepted = r.status >= 200 && r.status < 300;
    if (accepted && c->_sel1_known) {
        // The server has heard these readings (the body carried them).
        c->_sel1_sent_valid = true;
        c->_sel1_sent_wired = sel1_wired_sent;
        c->_df1_sent_seen = df1_seen_sent;
    }
    if (accepted && c->_orig_capable) {
        c->_orig_sent_valid = true;
        c->_orig_sent_mode = orig_mode_sent;
        c->_orig_sent_ack = orig_ack_sent;
    }
    if (accepted && c->_df1_capable) {
        c->_drive_sent_valid = true;
        c->_drive_sent_mode = drive_mode_sent;
        c->_drive_sent_ack = drive_ack_sent;
    }
    if (accepted && boot_sent) c->_last_boot_owed = false;
    if (accepted && fail_sent) c->_nfc_fail_owed = false;   // core1 only: nothing set a newer one meanwhile
    if (accepted && wfail_sent) c->_write_fail_heard = wfail;
    if (accepted && joins_sent) join_log_clear(c->_join_log);   // core1 only: none was added meanwhile
    if (accepted && key_sent) c->_up_key_owed = false;
    if (accepted && wifi_sent) c->_wifi_owed = false;   // core1 only: nothing owed it again meanwhile
#if WF_ROM_HOST
    if (accepted && c->_rom && c->_rom->status_heard) c->_rom->status_heard(c->_rom->ctx);
#endif
    if (accepted) {
        c->_net_sent_valid = true;
        c->_net_sent_on = net_sent.on;
        c->_net_sent_seen = net_sent.driver_seen;
        c->_net_sent_ip = net_sent.amiga_ip;
        c->_net_sent_shared = net_sent.shared;
    }
    return accepted;
}

// The write-back head at its worst: "POST " + a 255-byte path (uploader.c's path[256]) + " HTTP/1.1\r\n" = 271,
// Host: with a 69-byte value (63-char host + ":65535", 52 over the default) = 77, a 127-char bearer = 151,
// Content-Type: application/octet-stream = 40, Content-Length: 11264 = 23, keep-alive 24, blank line 2:
// 588. 512 held only the default host and a real 48-char token (457); at a 127-char token it was already 536
// with the default host. 640 covers 588 (1.13.0); the buffer is static, so the cost is 128 bytes of .bss.
#define DC_POST_HEAD_BYTES 640

// Write-back (piece 2b; see device_client.h). Shares dc_exchange like every
// other request in this file, but builds the request with http_build_head
// (Task 2) plus the body sent as a second write from the caller's memory (no copy)
// rather than http_build_request's C-string body, since a disk track is full of NUL bytes. Called from
// up_step (uploader.c, a later task), never from inside dc_step -- see the
// STACK note's call graph above.
int dc_post(device_client_t *c, const char *path, const char *content_type,
            const uint8_t *body, int body_len, char *resp, int resp_cap) {
    if (body_len < 0 || body_len > DC_POST_BODY_MAX || (body_len > 0 && !body)) return -1;
    // static: see the STACK note above. The head only: the body is sent from the caller's memory.
    static char head[DC_POST_HEAD_BYTES];
    int n = http_build_head(head, sizeof head, "POST", path, c->host_header, c->token, content_type, body_len);
    if (n < 0) return -1;
    static dc_body_buf_t out;
    out.len = 0; out.truncated = false; out.buf[0] = '\0';
    static http_resp_t r;
    bool ok = dc_exchange_body(c, head, n, body_len ? body : NULL, body_len, dc_body_sink, &out, &r);
    if (resp && resp_cap > 0) snprintf(resp, (size_t)resp_cap, "%s", out.buf);
    if (!ok || !r.body_complete) return -1;
    if (r.status == 401) c->state = DC_HALTED;    // 401 anywhere halts
    return r.status;
}

int dc_fetch_firmware(device_client_t *c, const char *version,
                      void (*sink)(void *ctx, const uint8_t *b, int n), void *ctx) {
    char *const path = s_leaf_path;   // shared: see s_leaf_path
    int pn = snprintf(path, sizeof s_leaf_path, "/api/device/firmware/%s", version);
    if (pn < 0 || pn >= (int)sizeof s_leaf_path) return -1;
    static char req[DC_REQ_BUF_BYTES];
    int req_len = http_build_request(req, sizeof req, "GET", path, c->host_header, c->token, NULL);
    if (req_len < 0) return -1;
    static http_resp_t r;
    bool ok = dc_exchange(c, req, req_len, sink, ctx, &r, /*retryable=*/true);
    const int status = (!ok || !r.body_complete) ? -1 : r.status;
    if (status == 401) c->state = DC_HALTED;   // 401 anywhere halts
    if (status != 200) {
        // Once per call, whatever failed. fw_update.c retries -1 and 5xx with
        // backoff for minutes, and until this line nothing said which part of
        // the exchange it was retrying. static: see the STACK note above.
        static char how[72], got[72];
        dc_xfer_describe(&c->last_xfer, how, sizeof how, got, sizeof got);
        wf_logf(WF_WARN, "fw: dl %d: %s", status, how);
        wf_logf(WF_WARN, "fw: %s", got);
    }
    return status;
}

int dc_fetch_qb(device_client_t *c, const char *sha256, void (*sink)(void *ctx, const uint8_t *b, int n), void *ctx,
                bool (*stop)(void *ctx), void *stop_ctx) {
    char *const path = s_leaf_path;   // shared: see s_leaf_path
    int pn = snprintf(path, sizeof s_leaf_path, "/api/device/image/%s", sha256);
    if (pn < 0 || pn >= (int)sizeof s_leaf_path) return -1;
    static char req[DC_REQ_BUF_BYTES];   // static: see the STACK note above
    int req_len = http_build_request(req, sizeof req, "GET", path, c->host_header, c->token, NULL);
    if (req_len < 0) return -1;
    static http_resp_t r;
    // The stop predicate rides this one exchange, set and cleared around it, as the poll's does (dc_step).
    c->t->interrupted = stop;
    c->t->interrupt_ctx = stop_ctx;
    bool intr = false;
    const bool ok = dc_exchange_i(c, req, req_len, NULL, 0, sink, ctx, &r, /*retryable=*/true, &intr);
    c->t->interrupted = NULL;
    c->t->interrupt_ctx = NULL;
    if (intr) return DC_QB_FETCH_STOPPED;
    const int status = (!ok || !r.body_complete) ? -1 : r.status;
    if (status == 401) c->state = DC_HALTED;   // 401 anywhere halts
    if (status != 200) {
        static char how[72], got[72];   // static: see the STACK note above
        dc_xfer_describe(&c->last_xfer, how, sizeof how, got, sizeof got);
        wf_logf(WF_WARN, "qb: fetch %.12s: %d: %s", sha256, status, how);
        wf_logf(WF_WARN, "qb: %s", got);
    }
    return status;
}

// --- OLED layouts (spec 2026-10-04 §6) -------------------------------------

typedef struct { uint8_t *buf; int cap; int len; } dc_bytes_sink_t;

// Keeps the first `cap` bytes and drops the rest: a body longer than any
// legal one is cut, and dc_display_parse refuses the result -- so an
// over-long answer reads as a rejected layout, never as a buffer overrun.
static void dc_bytes_sink(void *ctx, const uint8_t *b, int n) {
    dc_bytes_sink_t *s = ctx;
    if (n <= 0) return;
    int space = s->cap - s->len;
    int take = n < space ? n : space;
    if (take <= 0) return;
    memcpy(s->buf + s->len, b, (size_t)take);
    s->len += take;
}

int dc_fetch_display(device_client_t *c, uint8_t *buf, int cap) {
    if (!buf || cap <= 0) return -1;
    static char req[DC_REQ_BUF_BYTES];   // static: see the STACK note above
    int req_len = http_build_request(req, sizeof req, "GET", "/api/device/display",
                                     c->host_header, c->token, NULL);
    if (req_len < 0) return -1;
    dc_bytes_sink_t s = { buf, cap, 0 };
    static http_resp_t r;
    bool ok = dc_exchange(c, req, req_len, dc_bytes_sink, &s, &r, /*retryable=*/true);
    if (!ok || !r.body_complete) return -1;
    if (r.status == 401) { c->state = DC_HALTED; return -1; }   // 401 anywhere halts
    if (r.status != 200) return -1;
    return s.len;
}

// --- PaulaNET Phase 4: files sent to the Amiga ---------------------------------------------------------------------

// One GET whose body is text, into buf (cap bytes). Body length, or -1. retryable=false for a request the server acts
// on (GET /api/device/req marks its lines sent): a lost answer is not asked again over a fresh socket.
static int dc_get_text(device_client_t *c, const char *path, char *buf, int cap, bool retryable) {
    if (!buf || cap <= 0) return -1;
    static char req[DC_REQ_BUF_BYTES];   // static: see the STACK note above
    int req_len = http_build_request(req, sizeof req, "GET", path, c->host_header, c->token, NULL);
    if (req_len < 0) return -1;
    dc_bytes_sink_t s = { (uint8_t *)buf, cap, 0 };
    static http_resp_t r;
    bool ok = dc_exchange(c, req, req_len, dc_bytes_sink, &s, &r, retryable);
    if (!ok || !r.body_complete) return -1;
    if (r.status == 401) { c->state = DC_HALTED; return -1; }   // 401 anywhere halts
    if (r.status != 200 || (r.content_length >= 0 && r.content_length > cap)) return -1;
    return s.len;
}

int dc_fetch_send_queue(device_client_t *c, char *buf, int cap) {
    return dc_get_text(c, "/api/device/send/queue", buf, cap, /*retryable=*/true);
}
int dc_fetch_req(device_client_t *c, char *buf, int cap) {
    return dc_get_text(c, "/api/device/req", buf, cap, /*retryable=*/false);
}
// A plain read: asking again over a fresh socket changes nothing server-side.
int dc_fetch_wifi(device_client_t *c, char *buf, int cap) {
    return dc_get_text(c, "/api/device/wifi", buf, cap, /*retryable=*/true);
}

void dc_set_wifi(device_client_t *c, uint32_t ack, int (*write)(void *ctx, char *buf, int cap), void *ctx) {
    c->_wifi_on = true;
    c->_wifi_ack = ack;
    c->_wifi_write = write;
    c->_wifi_ctx = ctx;
}
void dc_wifi_owe(device_client_t *c) { c->_wifi_owed = true; }
bool dc_wifi_owed(const device_client_t *c) { return c->_wifi_on && c->_wifi_owed; }

int dc_fetch_send_chunk(device_client_t *c, const char *id, uint32_t off, uint32_t len, uint8_t *buf) {
    if (!buf || len == 0) return -1;
    char *const path = s_leaf_path;   // shared: see s_leaf_path
    int pn = snprintf(path, sizeof s_leaf_path, "/api/device/send/%s?offset=%lu&length=%lu", id, (unsigned long)off, (unsigned long)len);
    if (pn < 0 || pn >= (int)sizeof s_leaf_path) return -1;
    static char req[DC_REQ_BUF_BYTES];
    int req_len = http_build_request(req, sizeof req, "GET", path, c->host_header, c->token, NULL);
    if (req_len < 0) return -1;
    dc_bytes_sink_t s = { buf, (int)len, 0 };
    static http_resp_t r;
    bool ok = dc_exchange(c, req, req_len, dc_bytes_sink, &s, &r, /*retryable=*/true);
    if (!ok || !r.body_complete) return -1;
    if (r.status == 401) { c->state = DC_HALTED; return -1; }
    if (r.status != 200) return -r.status;
    // Exactly what was asked: the sink keeps the first `len` bytes, so a longer body is refused here, never written.
    if (r.content_length != (long)len || s.len != (int)len) return -1;
    return s.len;
}

int dc_post_send_done(device_client_t *c, const char *id, const char *json) {
    char *const path = s_leaf_path;   // shared: see s_leaf_path
    int pn = snprintf(path, sizeof s_leaf_path, "/api/device/send/%s/done", id);
    if (pn < 0 || pn >= (int)sizeof s_leaf_path) return -1;
    static char req[DC_REQ_BUF_BYTES + 512];   // + the outcome JSON (amiga_send's done_json is 480)
    int req_len = http_build_request(req, sizeof req, "POST", path, c->host_header, c->token, json);
    if (req_len < 0) return -1;
    static http_resp_t r;
    bool ok = dc_exchange(c, req, req_len, NULL, NULL, &r, /*retryable=*/false);
    if (!ok || !r.body_complete) return -1;
    if (r.status == 401) c->state = DC_HALTED;
    return r.status;
}

// --- Uploads from the Amiga (spec 2026-10-18 §4) --------------------------------------------------------------------
// One path buffer for the three: they never nest (amiga_send.c makes one request per as_step). static: see the STACK
// note. The longest is "/api/device/upload/<40-char id>?offset=4294967295" = 77.
static char s_up_path[96];

int dc_upload_open(device_client_t *c, const char *json, char *resp, int resp_cap) {
    return dc_post(c, "/api/device/upload", "application/json", (const uint8_t *)json, (int)strlen(json), resp, resp_cap);
}
int dc_upload_chunk(device_client_t *c, const char *id, uint32_t offset, const uint8_t *b, int n, char *resp, int resp_cap) {
    int pn = snprintf(s_up_path, sizeof s_up_path, "/api/device/upload/%s?offset=%lu", id, (unsigned long)offset);
    if (pn < 0 || pn >= (int)sizeof s_up_path || n <= 0) return -1;
    return dc_post(c, s_up_path, "application/octet-stream", b, n, resp, resp_cap);
}
int dc_upload_close(device_client_t *c, const char *id, const char *json, char *resp, int resp_cap) {
    int pn = snprintf(s_up_path, sizeof s_up_path, "/api/device/upload/%s/close", id);
    if (pn < 0 || pn >= (int)sizeof s_up_path) return -1;
    return dc_post(c, s_up_path, "application/json", (const uint8_t *)json, (int)strlen(json), resp, resp_cap);
}
int dc_post_req(device_client_t *c, const char *rid, const char *json, int n) {
    int pn = snprintf(s_up_path, sizeof s_up_path, "/api/device/req/%s", rid);
    if (pn < 0 || pn >= (int)sizeof s_up_path || n <= 0) return -1;
    return dc_post(c, s_up_path, "application/json", (const uint8_t *)json, n, NULL, 0);
}

bool dc_display_owed(const device_client_t *c) {
    return c->display_want > c->display_ack;
}

bool dc_display_take_reset_to_default(device_client_t *c) {
    const bool r = c->display_reset_to_default;
    c->display_reset_to_default = false;
    return r;
}

bool dc_display_parse(const uint8_t *buf, int n, uint32_t *version, uint8_t *panel,
                      const uint8_t **blob, int *blob_len) {
    if (!buf || n < 6) return false;
    if (buf[4] > PANEL_128x64) return false;
    if (buf[5] > 1) return false;
    const int bl = n - 6;
    if (buf[5] == 1 && (bl < 1 || bl > LAYOUT_BLOB_MAX)) return false;
    if (buf[5] == 0 && bl != 0) return false;
    *version  = ((uint32_t)buf[0] << 24) | ((uint32_t)buf[1] << 16) |
                ((uint32_t)buf[2] << 8)  |  (uint32_t)buf[3];
    *panel    = buf[4];
    *blob     = bl ? buf + 6 : NULL;
    *blob_len = bl;
    return true;
}

void dc_display_handled(device_client_t *c, uint32_t version, const char *error) {
    c->display_ack = version;
    snprintf(c->display_error, sizeof c->display_error, "%s", error ? error : "");
}

dc_display_action_t dc_display_decide(const device_client_t *c, const uint8_t *buf, int n,
                                      dc_display_verdict_t *out) {
    memset(out, 0, sizeof *out);
    if (n < 0) return DC_DISP_RETRY;
    if (!dc_display_parse(buf, n, &out->version, &out->panel, &out->blob, &out->blob_len)) {
        out->version = c->display_want;
        out->blob = NULL; out->blob_len = 0;
        snprintf(out->why, sizeof out->why, "malformed display body");
        return DC_DISP_MALFORMED;
    }
    // Stale: acking it would move the cursor BACKWARDS past what the poll
    // named, and applying it would put an older layout on the glass.
    if (out->version < c->display_want) return DC_DISP_RETRY;
    if (out->blob_len > 0) {
        if (!layout_decode(out->blob, (size_t)out->blob_len, &out->layout, out->why, sizeof out->why))
            return DC_DISP_REJECT;
        if (out->layout.panel != (panel_t)out->panel) {
            snprintf(out->why, sizeof out->why, "panel mismatch");
            return DC_DISP_REJECT;
        }
    }
    return DC_DISP_APPLY;
}

static dc_state_t dc_step_inner(device_client_t *c);

// DF1 follows the preload record after every step, whatever path it took
// (a swap, an eject, a fetch that dropped the record). A wrapper, so no return
// path inside can skip it.
dc_state_t dc_step(device_client_t *c) {
    c->df1_deferred = false;          // describes THIS step only
    dc_state_t s = dc_step_inner(c);
    dc_df1_reconcile(c);
    return s;
}

static dc_state_t dc_step_inner(device_client_t *c) {
    // Describes THIS step only: cleared before any return below.
    c->poll_interrupted = false;
    c->_was_held = c->held;
    c->held = false;
    if (c->state == DC_UNPROVISIONED) {
        // No token yet; Task 10 adds dc_register() to get one. Nothing to
        // poll with in the meantime.
        return c->state;
    }
    if (c->state == DC_HALTED) {
        // Spec §4.2: "401 anywhere -- the token is dead. Stop." Once
        // halted, repeating the same request against a dead token on every
        // call would just hammer the server for no benefit; the mounted
        // disk is untouched and stays that way. 4b's re-provisioning path
        // is what gets a device out of this state.
        return c->state;
    }

    // static: see the STACK note above.
    // Worst case
    // "/api/device/poll?since=4294967295&nfcAck=4294967295&displayAck=4294967295"
    // is 73 (51 before displayAck); &driveAck=4294967295 makes it 93, and
    // &df1Ack=4294967295 (DF1 any disk, 1.12.0) 111, and &netPick=1 (fw 1.12.1: Network's driver disk comes as
    // DF1's pick, `next` stays DF0's next disk) 121.
    // &xferAck=4294967295&rx=u (fw 1.14.0, files sent to the Amiga) makes it 146, and &boot=ffffffff&ota=1 (Disk at
    // startup) 166.
    // &reqAck=4294967295&rxv=3&browse=1 (fw 1.22.0, the web app's requests to Transfer) adds 33 to the worst: 199.
    // &write=1 (fw 1.23.0, NET: volumes writes) adds 8: 207, so 216 (ruling N6; the_worst_case_poll_with_req_is_sent_whole).
    // &wifiAck=4294967295 (Wi-Fi networks, 2026-11-15) adds 19: 226, so 240.
    // &origAck=4294967295 (rev C's original drive, 2026-11-19) adds 19: 245, so 256.
    // &xferStandby=1 (one Amiga, two boards, romnet spec phase 5) adds 14: 259, so 272.
    // &qb=<64 hex>&qbAck=4294967295&qbOn=1&qbT=4294967295.4294967295 (quick boot, 2026-12-01) adds 118: 377, so 384.
    // test_poll_url_carries_display_ack / _drive_ack / poll_url_carries_df1_ack / send_poll_params_only_once_set send them.
#if WF_ROM_HOST
    // &romAck=4294967295&romBoot=ffffffff (the combined board, dc_set_rom) adds 36: 413, and &romNetAck=4294967295
    // (the web app's romnet switch, 2026-12-02) 21: 434, so 448.
    static char path[448];
#else
    static char path[384];
#endif
    int plen = snprintf(path, sizeof path, "/api/device/poll?since=%lu&nfcAck=%lu&displayAck=%lu",
             (unsigned long)c->since, (unsigned long)c->nfc_ack, (unsigned long)c->display_ack);
    if (c->_df1_capable && plen > 0 && plen < (int)sizeof path)
        snprintf(path + plen, sizeof path - (size_t)plen, "&driveAck=%lu&df1Ack=%lu&netPick=1",
                 (unsigned long)c->drive_ack, (unsigned long)c->df1_ack);
    plen = (int)strnlen(path, sizeof path);
    if (c->_orig_capable && plen > 0 && plen < (int)sizeof path)
        snprintf(path + plen, sizeof path - (size_t)plen, "&origAck=%lu", (unsigned long)c->orig_ack);
    plen = (int)strnlen(path, sizeof path);
    if (c->_send_on && plen > 0 && plen < (int)sizeof path)
        snprintf(path + plen, sizeof path - (size_t)plen, "&xferAck=%lu&rx=%c&xferStandby=%u",
                 (unsigned long)c->_send_ack, c->_send_rx, c->send_standby ? 1u : 0u);
    // NET: volumes (fw 1.22.0): reqAck after rx; rxv and browse only while Transfer is connected at protocol 2-6, and
    // write beside them (fw 1.23.0, ruling N3: 0 below protocol 4, so the server is told when a 2.5 gives way to a 2.4).
    plen = (int)strnlen(path, sizeof path);
    if (c->_req_on && plen > 0 && plen < (int)sizeof path) {
        snprintf(path + plen, sizeof path - (size_t)plen, "&reqAck=%lu", (unsigned long)c->_req_ack);
        plen = (int)strnlen(path, sizeof path);
        if (c->_req_proto && plen < (int)sizeof path)
            snprintf(path + plen, sizeof path - (size_t)plen, "&rxv=%u&browse=%u&write=%u",
                     (unsigned)c->_req_proto, c->_req_browse ? 1u : 0u, c->_req_write ? 1u : 0u);
    }
    // Wi-Fi networks (2026-11-15): before the boot parameters, which stay last.
    plen = (int)strnlen(path, sizeof path);
    // The latest cursor SEEN, once one is (review of 3bf330b2, M2): the board fetches the instruction on its own
    // pace (main.c, a failed fetch waits 5 s), and an ack it has not caught up to would make the server answer
    // every poll at once meanwhile. Before the first body: the handled ack, so a restarted board is woken.
    const uint32_t wifi_ack_sent = c->wifi_seen ? c->wifi_version : c->_wifi_ack;
    if (c->_wifi_on && plen > 0 && plen < (int)sizeof path)
        snprintf(path + plen, sizeof path - (size_t)plen, "&wifiAck=%lu", (unsigned long)wifi_ack_sent);
    // Quick boot (spec 2026-12-01, "Protocol"): on EVERY poll once dc_set_qb has been called (dc_qb_params). Before
    // the boot parameters, which stay last.
    plen = (int)strnlen(path, sizeof path);
    if (plen > 0 && plen < (int)sizeof path) dc_qb_params(c, path + plen, sizeof path - (size_t)plen, "&");
#if WF_ROM_HOST
    // The combined board's ROM host (dc_set_rom): romAck (the last job finished) and romBoot (this boot's id). romAck's
    // presence is the capability: the server sends romJob only to a poll that carries it. 0xFFFFFFFF (rom_report.h
    // ROM_ACK_NONE): a ROM run under way, neither is sent (no job comes meanwhile, none wakes the hold).
    plen = (int)strnlen(path, sizeof path);
    if (c->_rom && c->_rom->poll_params && plen > 0 && plen < (int)sizeof path) {
        uint32_t rom_ack = 0, rom_boot = 0;
        c->_rom->poll_params(c->_rom->ctx, &rom_ack, &rom_boot);
        if (rom_ack != 0xFFFFFFFFu)
            snprintf(path + plen, sizeof path - (size_t)plen, "&romAck=%lu&romBoot=%08lx", (unsigned long)rom_ack,
                     (unsigned long)rom_boot);
        // The web app's romnet switch: its ack (net_setting.h), the capability for the body's romNet.
        plen = (int)strnlen(path, sizeof path);
        if (c->_rom->net_ack && plen < (int)sizeof path)
            snprintf(path + plen, sizeof path - (size_t)plen, "&romNetAck=%lu",
                     (unsigned long)c->_rom->net_ack(c->_rom->ctx));
    }
#endif
    // Disk at startup (dc_set_boot): last, so every older parameter keeps its place.
    static char bootp[24];   // static: see the STACK note above
    dc_boot_params(c, bootp);
    plen = (int)strnlen(path, sizeof path);
    if (bootp[0] && plen > 0 && plen < (int)sizeof path)
        snprintf(path + plen, sizeof path - (size_t)plen, "&%s", bootp);

    static char req[DC_POLL_REQ_BYTES];
    int req_len = http_build_request(req, sizeof req, "GET", path, c->host_header, c->token, NULL);
    if (req_len < 0) return dc_enter_backoff(c); // unexpected: since is bounded, host is fixed

#if WF_ROM_HOST
    // The combined board: the body in the caller's buffer (dc_set_rom: PSRAM, room for a romJob), never a static one
    // (its 2.5 KB of SRAM is the heap's: the floppy's heap low-water sits near its floor). The client that polls has
    // the hooks from before its first poll (rom_combo.c combo_attach); one without them cannot poll on this board.
    static dc_xbody_t body;
    if (!c->_rom || !c->_rom->poll_body) {
        wf_logf(WF_ERR, "poll: no ROM hooks on this client (dc_set_rom)");
        return dc_enter_backoff(c);
    }
    body.buf = c->_rom->poll_body;
    body.cap = c->_rom->poll_body_cap;
    body.len = 0;
    body.truncated = false;
    body.buf[0] = '\0';
#define DC_POLL_SINK dc_xbody_sink
#else
    static dc_body_buf_t body;
    body.len = 0;
    body.truncated = false;
    body.buf[0] = '\0';
#define DC_POLL_SINK dc_body_sink
#endif
    static http_resp_t r;
    // The poll-interrupt is on the transport for this one exchange and no
    // other: set just before, cleared just after, whatever happened.
    c->t->interrupted = c->_poll_intr;
    c->t->interrupt_ctx = c->_poll_intr_ctx;
    bool interrupted = false;
    bool ok = dc_exchange_i(c, req, req_len, NULL, 0, DC_POLL_SINK, &body, &r, /*retryable=*/true,
                            &interrupted);
#undef DC_POLL_SINK
    c->t->interrupted = NULL;
    c->t->interrupt_ctx = NULL;

    if (interrupted) {
        // The caller wanted core1 back (a tag was tapped -- spec 2026-09-25
        // §4.2 -- or a write landed, HANDOFF 3av). Nothing failed, so no backoff: a backoff here would delay
        // the very poll that picks up the tap's new disk. dc_exchange_i has
        // abandoned the connection; state, since and backoff_ms are exactly
        // as they were on entry -- so the return value below may well be
        // DC_BACKOFF, and is NOT a result. The caller checks poll_interrupted
        // first and skips its backoff sleep (device_client.h).
        c->poll_interrupted = true;
        c->held = c->_was_held;   // decided nothing: the hold is as it was
        return c->state;
    }

    if (!ok || !r.body_complete) {
        // Transport/framing failure, or a connection dropped before the
        // body finished (204 always completes immediately in http.c, so
        // this only ever bites 200 and the error statuses below). An
        // incomplete response names nothing reliably -- never destructive.
        return dc_enter_backoff(c);
    }

    switch (r.status) {
    case 204: // long-poll timed out server-side with nothing new to say
        // The only status that is productive without changing anything: the
        // server held the connection for its full 25s, so the loop is
        // already self-throttling and there is nothing to back off from.
        dc_backoff_reset(c);
        c->state = DC_IDLE_POLL;
        // Wi-Fi networks (review of ba66653b, Important): a 204 to a poll that carried wifiAck=X is the server
        // saying the cursor IS X -- it wakes on any inequality -- and from an older server that ignores wifiAck it
        // says nothing is pending at all. Either way the board has "seen" X. Without this a board that never got
        // a 200 (new, nothing mounted, every cursor 0) never sent its networks.
        if (c->_wifi_on) {
            c->wifi_version = wifi_ack_sent;
            c->wifi_seen = true;
        }
        return c->state;

    case 401:
        c->state = DC_HALTED;
        return c->state;

    case 404: {
        // Review round 3, NEW Important: a bare 404 status is NOT proof
        // the device row is gone -- it is exactly what an
        // infrastructure-level mistake (a bad deploy, a renamed route, a
        // proxy misroute) looks like too, and those are indistinguishable
        // from a deleted row at the transport level. Before this
        // distinction existed that ambiguity was harmless: DC_HALTED left
        // the token alone, and a board resumed on its own once the server
        // came back healthy. It stopped being harmless the moment
        // DC_HALTED started meaning "erase the token" (main.c's
        // DC_HALTED handling, task 7) -- misreading a transient 404 as
        // "device deleted" would now erase every deployed board's token
        // from one bad deploy, turning a server-side mistake into a
        // fleet-wide outage that needs a human to re-pair each board.
        //
        // Only the server's own explicit body
        // (src/app/api/device/poll/route.ts: {"error":"device_not_found"})
        // means the row is actually gone. `body` is already fully buffered
        // here (the !ok/!body_complete check above already returned), so
        // this costs nothing extra to check. `body.truncated` is excluded
        // from trusting the parse for the same reason dc_register()
        // excludes it: a body that didn't fully arrive is not a body
        // worth reading a verdict out of, in either direction.
        char err[32];
        if (!body.truncated && json_str(body.buf, "error", err, sizeof err) &&
            strcmp(err, "device_not_found") == 0) {
            // The device row is gone from the server -- an absence of
            // signal. Keep the disk mounted (touch nothing) and stop
            // polling.
            c->state = DC_HALTED;
            return c->state;
        }
        // Any other 404 body (or none) is a transient/infra fault, not a
        // deletion -- stays exactly as retryable as any other unexpected
        // status.
        return dc_enter_backoff(c);
    }

    case 200:
        // NOT an unconditional dc_backoff_reset() -- see Important 2. A 200
        // is answered the instant `version > since`, so a 200 the device
        // cannot act on (blocked digest, unfetchable image) is exactly the
        // response that can arrive back-to-back without pause. Only
        // dc_handle_poll_body's genuinely productive exits reset the
        // backoff; the rest fall into dc_enter_backoff, which is what puts
        // a floor under the retry rate. dc_backoff_reset here would have
        // pinned that floor at DC_BACKOFF_FLOOR_MS instead of letting it
        // grow.
        if (body.truncated) {
            // A poll body too long for DC_POLL_BODY_BYTES: `writeProtected`
            // is emitted last by readDesired(), so what got cut is exactly
            // the field whose absence fails open the day write-back lands.
            // Refuse to act on a partial instruction at all -- the same
            // "touch nothing" resolution every other malformed response
            // takes -- rather than parsing whatever prefix arrived.
            return dc_enter_backoff(c);
        }
#if WF_ROM_HOST
        // The combined board's ROM host before anything of the floppy's: the romJob out (and blanked), then its
        // Transfer cursors (dc_set_rom).
        if (c->_rom && c->_rom->take_body) c->_rom->take_body(c->_rom->ctx, body.buf);
#endif
        dc_take_quick_boot(c, body.buf);     // quick boot: FIRST -- its version, sha256, diskId and label must never be read as the body's
        dc_take_xfer(c, body.buf);           // PaulaNET Phase 4: lifted and blanked first, like the objects below
        dc_take_req(c, body.buf);
        dc_take_wifi(c, body.buf);           // Wi-Fi networks: lifted and blanked first, like req            // NET: volumes: lifted and blanked first, like xfer
        dc_take_second_drive(c, body.buf);   // lifted and BLANKED first: its keys must never shadow ours
        dc_take_orig_drive(c, body.buf);     // likewise
        dc_take_df1(c, body.buf);            // lifted and BLANKED too: its sha256 must never be read as desired's
        dc_take_fw_fields(c, body.buf);
        dc_take_nfc_write(c, body.buf);
        dc_take_next(c, body.buf);
        return dc_handle_poll_body(c, body.buf);

    default:
        // Any other/unlisted status: transient, never destructive.
        return dc_enter_backoff(c);
    }
}

// --- NFC tap-to-mount (spec 2026-09-25) -----------------------------------

void dc_set_poll_interrupt(device_client_t *c, bool (*fn)(void *ctx), void *ctx) {
    c->_poll_intr = fn;
    c->_poll_intr_ctx = ctx;
}

void dc_set_nfc_reader(device_client_t *c, const char *state) {
    // Copied, not kept as a pointer: two fixed words, and a copy cannot
    // dangle. Anything else is omitted -- the server's enum has no third
    // value, so sending one would only be dropped there.
    if (state && (strcmp(state, "present") == 0 || strcmp(state, "absent") == 0)) {
        snprintf(c->_nfc_reader, sizeof c->_nfc_reader, "%s", state);
    } else {
        c->_nfc_reader[0] = '\0';
    }
}

void dc_set_i2c_scan(device_client_t *c, const i2c_scan_t *scan) {
    c->_i2c = scan;
}

void dc_set_last_boot(device_client_t *c, const char *json_object) {
    c->_last_boot = json_object;
    c->_last_boot_owed = json_object != NULL && json_object[0] == '{';
}

bool dc_last_boot_owed(const device_client_t *c) { return c->_last_boot_owed; }

void dc_set_up_key(device_client_t *c, const char *key_hex) {
    c->_up_key = key_hex;
    c->_up_key_owed = key_hex != NULL && strlen(key_hex) >= 4;
}
bool dc_up_key_owed(const device_client_t *c) { return c->_up_key_owed; }

void dc_set_join_log(device_client_t *c, struct join_log *log) { c->_join_log = log; }

void dc_set_write_fail(device_client_t *c, const volatile uint32_t *word) {
    c->_write_fail = word;
    c->_write_fail_heard = 0;
}

void dc_set_nfc_fail(device_client_t *c, const char *reason) {
    if (!reason || !reason[0]) return;
    snprintf(c->_nfc_fail, sizeof c->_nfc_fail, "%s", reason);
    c->_nfc_fail_owed = true;
}

void dc_set_plays_hd(device_client_t *c, bool on) {
    c->_plays_hd = on;
}

void dc_set_sel1(device_client_t *c, bool wired, bool df1_seen) {
    c->_sel1_known = true;
    c->_sel1_wired = wired;
    c->_df1_seen = df1_seen;
}

bool dc_sel1_owed(const device_client_t *c) {
    return c->_sel1_known &&
           (!c->_sel1_sent_valid || c->_sel1_sent_wired != c->_sel1_wired ||
            c->_df1_sent_seen != c->_df1_seen);
}

void dc_set_net(device_client_t *c, const dc_net_t *n) {
    if (n) c->_net = *n;
    else memset(&c->_net, 0, sizeof c->_net);
}

uint32_t dc_net_driver_age_s(uint32_t now, uint32_t seen) {
    const int32_t d = (int32_t)(now - seen);
    return d < 0 ? 0u : (uint32_t)d / 1000u;
}

bool dc_net_owed(const device_client_t *c) {
    if (!c->_net_sent_valid) return c->_net.on;
    return c->_net_sent_on != c->_net.on ||
           (c->_net.on && (c->_net_sent_seen != c->_net.driver_seen || c->_net_sent_ip != c->_net.amiga_ip ||
                           c->_net_sent_shared != c->_net.shared));
}

#define DC_TAP_PATH       "/api/device/tap"
#define DC_TAP_WRITE_PATH "/api/device/tap-write"
#define DC_JSON           "application/json"

// The tap path, naming the boot (dc_set_boot): a tag tapped at the Kickstart screen goes out before the boot's first
// poll, and the server must hear of the boot first, or "No disk at startup" would empty DF0 after the tap mounted it.
// Quick boot's parameters ride it too, as on the poll (dc_qb_params): such a tap must also adopt the slot's disk.
static const char *dc_tap_path(const device_client_t *c) {
    // "/api/device/tap?" 16 + qb's DC_QB_PARAMS_MAX (117) + "&" + "boot=ffffffff&ota=1" 19 = 153
    static char path[160];
    static char bootp[24];  // static: see the STACK note above
    _Static_assert(sizeof DC_TAP_PATH - 1 + 1 + DC_QB_PARAMS_MAX + 1 + 19 < 160, "the widest tap path fits");
    dc_boot_params(c, bootp);
    int n = snprintf(path, sizeof path, "%s?", DC_TAP_PATH);
    n += dc_qb_params(c, path + n, sizeof path - (size_t)n, "");
    if (bootp[0]) snprintf(path + n, sizeof path - (size_t)n, "%s%s", path[n - 1] == '?' ? "" : "&", bootp);
    else if (path[n - 1] == '?') return DC_TAP_PATH;
    return path;
}

dc_tap_outcome_t dc_tap(device_client_t *c, const char *disk_id, char *title_out, int title_cap) {
    if (title_out && title_cap > 0) title_out[0] = '\0';
    // The tag codec already checked the shape; checked again because this is
    // what goes into hand-built JSON unescaped, and the server would answer
    // anything else with a 400 regardless.
    if (!disk_id || !nfc_disk_id_valid(disk_id)) return DC_TAP_FAILED;

    static char body[64];   // static: see the STACK note above
    int n = snprintf(body, sizeof body, "{\"diskId\":\"%s\"}", disk_id);
    if (n < 0 || n >= (int)sizeof body) return DC_TAP_FAILED;

    // The title is an unbounded games.title server-side, so this can clip
    // it -- harmless: `outcome` is emitted first (src/lib/nfc/store.ts), and
    // the title is clipped to the caller's buffer anyway.
    static char resp[256];
    int st = dc_post(c, dc_tap_path(c), DC_JSON, (const uint8_t *)body, n, resp, sizeof resp);
    // -1 (offline, incomplete), 400 invalid_body, 401 (dc_post halted), 5xx:
    // all "no answer" as far as the person at the reader is concerned.
    if (st < 200 || st >= 300) return DC_TAP_FAILED;

    char outcome[16];
    if (!json_str(resp, "outcome", outcome, sizeof outcome)) return DC_TAP_FAILED;
    dc_tap_outcome_t o;
    if      (strcmp(outcome, "mounting")  == 0) o = DC_TAP_MOUNTING;
    else if (strcmp(outcome, "already")   == 0) o = DC_TAP_ALREADY;
    else if (strcmp(outcome, "not_found") == 0) o = DC_TAP_NOT_FOUND;
    else if (strcmp(outcome, "too_long")  == 0) o = DC_TAP_TOO_LONG;
    else if (strcmp(outcome, "ignored")   == 0) o = DC_TAP_IGNORED;
    else return DC_TAP_FAILED;   // a word this build does not know is not a verdict
    if (title_out && title_cap > 0) json_str(resp, "title", title_out, title_cap);
    return o;
}

bool dc_tap_write_report(device_client_t *c, uint32_t seq, bool ok, const char *uid_hex,
                         const char *why) {
    // Escaped into buffers one byte over the server's bounds (uid <= 32,
    // reason <= 64): dc_json_escape stops before an escape sequence would
    // overflow, so what arrives decodes to at most those lengths, and a long
    // reason is clipped here instead of turning the whole report into a 400.
    static char uid_esc[33], why_esc[65];   // static: see the STACK note above
    dc_json_escape(uid_esc, sizeof uid_esc, uid_hex ? uid_hex : "");
    static char reason[80];
    reason[0] = '\0';
    if (!ok && why) {
        dc_json_escape(why_esc, sizeof why_esc, why);
        snprintf(reason, sizeof reason, ",\"reason\":\"%s\"", why_esc);
    }
    static char body[192];
    int n = snprintf(body, sizeof body, "{\"seq\":%lu,\"ok\":%s,\"uid\":\"%s\"%s}",
                     (unsigned long)seq, ok ? "true" : "false", uid_esc, reason);
    if (n < 0 || n >= (int)sizeof body) return false;
    int st = dc_post(c, DC_TAP_WRITE_PATH, DC_JSON, (const uint8_t *)body, n, NULL, 0);
    return st >= 200 && st < 300;
}

// Multi-disk §4.2: the Next-disk card. The server decides what "next" is (the
// same rule its poll `next` uses), so the board sends only the intent.
dc_tap_outcome_t dc_tap_next(device_client_t *c, uint32_t *disk_no, uint32_t *disk_count,
                             char *title_out, int title_cap) {
    if (title_out && title_cap > 0) title_out[0] = '\0';
    if (disk_no) *disk_no = 0;
    if (disk_count) *disk_count = 0;

    static const char body[] = "{\"action\":\"next\"}";
    static char resp[256];   // static: see the STACK note above
    int st = dc_post(c, dc_tap_path(c), DC_JSON, (const uint8_t *)body, (int)sizeof body - 1,
                     resp, sizeof resp);
    if (st < 200 || st >= 300) return DC_TAP_FAILED;

    char outcome[20];
    if (!json_str(resp, "outcome", outcome, sizeof outcome)) return DC_TAP_FAILED;
    dc_tap_outcome_t o;
    if      (strcmp(outcome, "mounting")        == 0) o = DC_TAP_MOUNTING;
    else if (strcmp(outcome, "single")          == 0) o = DC_TAP_SINGLE;
    else if (strcmp(outcome, "nothing_mounted") == 0) o = DC_TAP_NO_DISK;
    else if (strcmp(outcome, "already")         == 0) o = DC_TAP_ALREADY;
    else if (strcmp(outcome, "not_found")       == 0) o = DC_TAP_NOT_FOUND;
    else if (strcmp(outcome, "too_long")        == 0) o = DC_TAP_TOO_LONG;
    else if (strcmp(outcome, "ignored")         == 0) o = DC_TAP_IGNORED;
    else return DC_TAP_FAILED;   // a word this build does not know is not a verdict
    if (disk_no) json_u32(resp, "diskNo", disk_no);
    if (disk_count) json_u32(resp, "diskCount", disk_count);
    if (title_out && title_cap > 0) json_str(resp, "title", title_out, title_cap);
    return o;
}

void dc_set_preload_gate(device_client_t *c, bool (*fn)(void *ctx), void *ctx) {
    c->_preload_ok = fn;
    c->_preload_ok_ctx = ctx;
}

// What a background fetch (dc_preload_step, dc_df1_pick_step) does with a fetch that did not verify -- every
// dc_fetch_result_t but OK and INTERRUPTED, which each caller records in its own way. 400/404/422 or an invalid
// container hold the digest off its route: the net route's own block for SLOT_NET (`net`, dc_net_block, for
// DC_NET_RETRY_MS), else DF0's ring (dc_block_digest). 401 halts. Every other outcome backs off, and the backoff
// paces the retry. `what` prefixes the log. True: a request went out (or was due), whatever the answer.
static bool dc_bg_fetch_failed(device_client_t *c, dc_fetch_result_t res, int status, const char *sha, bool net,
                               const char *what) {
    bool block = false;
    if (res == DC_FETCH_INVALID) {
        wf_logf(WF_WARN, "%s: %.12s is not a valid WFMF or WFAD container", what, sha);
        block = true;
    } else if (res == DC_FETCH_STATUS) {
        if (status == 401) { c->state = DC_HALTED; return true; }   // 401 anywhere halts
        if (status == 400 || status == 404 || status == 422) {
            wf_logf(WF_WARN, "%s: server said %d for %.12s", what, status, sha);
            block = true;
        }
    }
    if (block) {
        if (net) {
            wf_logf(WF_WARN, "%s: %.12s held off its route for %lu s", what, sha,
                    (unsigned long)(DC_NET_RETRY_MS / 1000u));
            dc_net_block(c, sha);
        } else {
            wf_logf(WF_WARN, "%s: %.12s blocked, not retried", what, sha);
            dc_block_digest(c, sha);
        }
    }
    dc_enter_backoff(c);
    return true;
}

// Multi-disk §4.3. The same fetch as a swap (dc_fetch_into), minus the
// publish: rule 2 is untouched because the active slot is never referenced,
// and rule 1 because nothing here changes what is mounted. The gate is asked
// LAST, after every cheap check, and nothing is written before it says yes.
static bool dc_preload_step_inner(device_client_t *c);

// As dc_step: DF1 is reconciled on every return -- a verified preload is
// inserted, a dropped one stays ejected.
bool dc_preload_step(device_client_t *c) {
    c->df1_deferred = false;          // describes THIS step only
    bool did = dc_preload_step_inner(c);
    dc_df1_reconcile(c);
    return did;
}

static bool dc_preload_step_inner(device_client_t *c) {
    dc_preload_t *p = &c->preload;
    // Describes THIS step only (dc_step's poll_interrupted rule).
    p->interrupted = false;
    if (c->state != DC_IDLE_POLL) return false;
    // Final review m4: a forced refetch means the server's copy must be
    // fetched afresh on the next poll; nothing is preloaded meanwhile.
    if (c->_refetch) return false;
    if (p->next_sha256[0] == '\0') return false;
    const int target = dc_preload_target(c);
    if (target == SLOT_NONE) return false;
    if (strcmp(p->next_sha256, c->mounted_sha256) == 0) return false;
    if (p->slot != SLOT_NONE && p->slot == target &&
        strcmp(p->sha256, p->next_sha256) == 0) return false;   // already there
    if (dc_digest_is_blocked(c, p->next_sha256)) return false;
    if (!c->_preload_ok || !c->_preload_ok(c->_preload_ok_ctx)) return false;
    // DF1 (Task 15): the idle slot may be what DF1 serves. Eject and wait for
    // core0 before anything is dropped or written; false = nothing happened,
    // try on a later pass. The record is kept: it is what the status report
    // still truthfully says the slot holds.
    if (!dc_df1_release(c, target)) return false;

    // From here the idle slot is being overwritten: no record survives it.
    if (p->slot != SLOT_NONE) p->changed = true;   // the server was told "ready"
    dc_preload_drop(c);
    p->loading = true;
    // A copy: dc_fetch_into reads it for the whole transfer, and the log below
    // must name what was fetched even if something ever changes next_sha256.
    char sha[65];
    snprintf(sha, sizeof sha, "%s", p->next_sha256);
    wf_logf(WF_INFO, "preload: %.12s -> slot %d", sha, target);
    int status = 0;
    dc_fetch_result_t res = dc_fetch_into(c, sha, target, /*observe=*/false,
                                          /*interruptible=*/true, &status);
    p->loading = false;

    switch (res) {
    case DC_FETCH_INTERRUPTED:
        // Final review I1: a tap is waiting. Nothing failed, so no backoff
        // (that would hold the tap's own poll up to 60 s), and nothing was
        // verified, so no record. The state is what it was on entry
        // (dc_fetch_into moved it to DC_FETCHING). False: no result for the
        // caller to act on -- it rounds to the top and sends the tap; a later
        // idle pass preloads again.
        p->interrupted = true;
        c->state = DC_IDLE_POLL;
        return false;
    case DC_FETCH_OK:
        p->slot = target;
        p->changed = true;
        snprintf(p->sha256, sizeof p->sha256, "%s", sha);
        wf_logf(WF_INFO, "preload: %.12s verified in slot %d", sha, target);
        c->state = DC_IDLE_POLL;
        return true;
    default:
        // No record. Each route's own block (spec §4.3: no retry storm).
        return dc_bg_fetch_failed(c, res, status, sha, /*net=*/false, "preload");
    }
}

// --- DF1 any disk (spec 2026-10-14 §5): the pick step --------------------------------------------------------
//
// The same fetch as a preload (dc_fetch_into), into SLOT_NET from the net route, never published as DF0: rule 2 is
// untouched because DF0's active slot is never referenced, rule 1 because nothing here changes what DF0 holds.
static bool dc_df1_pick_step_inner(device_client_t *c);

// As dc_preload_step: DF1 is reconciled on every return -- a verified pick is inserted, a dropped one stays out.
bool dc_df1_pick_step(device_client_t *c) {
    c->df1_deferred = false;          // describes THIS step only
    bool did = dc_df1_pick_step_inner(c);
    dc_df1_reconcile(c);
    return did;
}

static bool dc_df1_pick_step_inner(device_client_t *c) {
    dc_df1_pick_t *k = &c->df1_pick;
    k->interrupted = false;           // describes THIS step only
    if (c->state != DC_IDLE_POLL || c->_refetch) return false;
    // On's disk mounted into DF1, or (fw 1.12.1) Network's driver disk: the same pick, the same route and slot.
    if ((c->_df1_mode != DF1_MODE_NEXT && c->_df1_mode != DF1_MODE_NET) || k->want_sha256[0] == '\0') return false;
    if (strcmp(k->sha256, k->want_sha256) == 0) return false;            // already in SLOT_NET, verified
    if (!psram_image_net_available()) {
        static bool said;
        if (!said) {
            said = true;
            wf_logf(WF_WARN, "df1: a disk mounted into DF1 needs DF1's own PSRAM slot, and this board has none");
        }
        return false;
    }
    if (dc_net_is_blocked(c, k->want_sha256)) return false;              // the net route's own block (ruling 9)
    if (!c->_preload_ok || !c->_preload_ok(c->_preload_ok_ctx)) return false;   // the preload gate (ruling 8)
    // DF1 may be serving SLOT_NET (the previous pick). Eject it and wait for core0 before a byte is written;
    // false = nothing happened, try on a later pass. The record is kept: it still says what SLOT_NET holds.
    if (!dc_df1_release(c, SLOT_NET)) return false;

    // From here SLOT_NET is being overwritten: no record survives it.
    if (k->sha256[0] != '\0') k->changed = true;
    k->sha256[0] = '\0';
    k->loading = true;
    // A copy: the log below must name what was fetched even if a later body changes want_sha256.
    char sha[65];
    snprintf(sha, sizeof sha, "%s", k->want_sha256);
    wf_logf(WF_INFO, "df1: loading %.12s -> slot %d", sha, SLOT_NET);
    int status = 0;
    dc_fetch_result_t res = dc_fetch_into(c, sha, SLOT_NET, /*observe=*/false, /*interruptible=*/true, &status);
    k->loading = false;

    switch (res) {
    case DC_FETCH_INTERRUPTED:
        // A tap or a write is waiting: nothing failed (no backoff), nothing verified (no record).
        k->interrupted = true;
        c->state = DC_IDLE_POLL;
        return false;
    case DC_FETCH_OK:
        snprintf(k->sha256, sizeof k->sha256, "%s", sha);
        k->changed = true;
        wf_logf(WF_INFO, "df1: %.12s verified in slot %d", sha, SLOT_NET);
        c->state = DC_IDLE_POLL;
        return true;
    default:
        // No record. The net route's own block, never DF0's ring (plan ruling 9).
        return dc_bg_fetch_failed(c, res, status, sha, /*net=*/true, "df1");
    }
}
