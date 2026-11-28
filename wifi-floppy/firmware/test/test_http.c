#include "harness.h"
#include "../src/http.h"
#include <string.h>

static uint8_t body[4096];
static int body_len;
static void sink(void *ctx, const uint8_t *b, int n) {
    (void)ctx; memcpy(body + body_len, b, n); body_len += n;
}
#define FEED(r, s) http_resp_feed((r), (const uint8_t *)(s), (int)strlen(s), sink, NULL)

static void test_content_length_body(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    CHECK(FEED(&r, "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello"), "should parse");
    CHECK_EQ_INT(r.status, 200);
    CHECK(r.body_complete, "body should be complete at content-length");
    CHECK_EQ_INT(body_len, 5);
    CHECK(memcmp(body, "hello", 5) == 0, "body bytes");
}

static void test_chunked_body(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    CHECK(FEED(&r, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
                   "5\r\nhello\r\n3\r\n123\r\n0\r\n\r\n"), "should parse");
    CHECK_EQ_INT(body_len, 8);
    CHECK(r.body_complete, "zero chunk terminates the body");
}

static void test_split_across_feeds(void) {
    // The real transport delivers arbitrary fragments; a status line split
    // mid-token must not lose the status.
    http_resp_t r; http_resp_init(&r); body_len = 0;
    FEED(&r, "HTTP/1.1 20");
    FEED(&r, "4 No Content\r\n\r\n");
    CHECK_EQ_INT(r.status, 204);
}

static void test_204_has_no_body(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    FEED(&r, "HTTP/1.1 204 No Content\r\n\r\n");
    CHECK(r.body_complete, "204 is complete with no body");
    CHECK_EQ_INT(body_len, 0);
}

static void test_request_includes_bearer(void) {
    char out[512];
    int n = http_build_request(out, sizeof out, "GET", "/api/device/poll?since=0",
                               "webadf.vercel.app", "tok123", NULL);
    CHECK(n > 0, "should build");
    CHECK(strstr(out, "Authorization: Bearer tok123\r\n") != NULL, "bearer header");
    CHECK(strstr(out, "Host: webadf.vercel.app\r\n") != NULL, "host header");
}

static void test_request_refuses_overflow(void) {
    char out[32];
    CHECK_EQ_INT(http_build_request(out, sizeof out, "GET", "/very/long/path",
                                    "webadf.vercel.app", "tok", NULL), -1);
}

// --- Edge cases the brief's tests don't cover ---

// Live probe (webadf.vercel.app) returns headers with mixed case
// ("Transfer-Encoding", not "transfer-encoding"); the parser must not
// silently miss framing because of case.
static void test_header_names_case_insensitive(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    CHECK(FEED(&r, "HTTP/1.1 200 OK\r\nCONTENT-LENGTH: 5\r\n\r\nhello"), "should parse");
    CHECK(r.body_complete, "mixed-case Content-Length still frames the body");
    CHECK_EQ_INT(body_len, 5);
}

static void test_304_has_no_body(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    FEED(&r, "HTTP/1.1 304 Not Modified\r\nContent-Length: 100\r\n\r\n");
    CHECK(r.body_complete, "304 completes with no body even though "
                            "Content-Length claims one");
    CHECK_EQ_INT(body_len, 0);
}

// A feed boundary can land anywhere, including inside a header name and
// between the \r and \n of any terminator -- not just inside the status
// line's number, which is the only split the brief's own test exercises.
static void test_split_inside_header_name_and_terminators(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    CHECK(FEED(&r, "HTTP/1.1 200 OK\r"), "first fragment ends mid-terminator");
    CHECK(FEED(&r, "\nConten"), "second fragment splits inside a header name");
    CHECK(FEED(&r, "t-Length: 5\r"), "third fragment ends right before \\n");
    CHECK(FEED(&r, "\n\r"), "fourth fragment: blank-line terminator's \\r only");
    CHECK(FEED(&r, "\nhel"), "fifth fragment: \\n then a partial body");
    CHECK(FEED(&r, "lo"), "sixth fragment completes the body");
    CHECK_EQ_INT(r.status, 200);
    CHECK(r.body_complete, "body complete after all fragments delivered");
    CHECK_EQ_INT(body_len, 5);
    CHECK(memcmp(body, "hello", 5) == 0, "body bytes reassembled across splits");
}

// A chunk-size line (hex digits, not decimal) split mid-number, plus a chunk
// boundary split right at the terminating CRLF -- neither is the same code
// path as the status-line split the brief's test covers.
static void test_chunked_split_inside_size_line_and_boundary(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    CHECK(FEED(&r, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"),
          "headers parse");
    // Chunk size 0x10 (16) split before its second hex digit.
    CHECK(FEED(&r, "1"), "chunk-size line split before its second hex digit");
    CHECK(FEED(&r, "0\r\n0123456789012345"), "rest of size line plus full chunk data");
    CHECK(FEED(&r, "\r"), "chunk terminator split: \\r only");
    CHECK(FEED(&r, "\n0\r\n\r\n"), "\\n, then the terminating zero chunk");
    CHECK_EQ_INT(body_len, 16);
    CHECK(memcmp(body, "0123456789012345", 16) == 0, "chunk body bytes");
    CHECK(r.body_complete, "zero chunk terminates the body");
}

static void head_for_a_binary_body(void) {
    char out[512];
    int n = http_build_head(out, sizeof out, "POST", "/api/device/write?track=3",
                            "h.example", "tok", "application/octet-stream", 5632);
    CHECK(n > 0, "fits");
    CHECK(strcmp(out,
        "POST /api/device/write?track=3 HTTP/1.1\r\n"
        "Host: h.example\r\n"
        "Authorization: Bearer tok\r\n"
        "Content-Type: application/octet-stream\r\n"
        "Content-Length: 5632\r\n"
        "Connection: keep-alive\r\n"
        "\r\n") == 0, "exact head");
    CHECK_EQ_INT(n, (long)strlen(out));
}

static void head_for_an_empty_post_still_says_zero(void) {
    char out[512];
    int n = http_build_head(out, sizeof out, "POST", "/c", "h", "tok", NULL, 0);
    CHECK(n > 0, "fits");
    CHECK(strstr(out, "Content-Length: 0\r\n") != NULL,
          "a POST with no body must still say so, or a proxy may wait for one");
    CHECK(strstr(out, "Content-Type") == NULL, "no type when there is no body");
}

static void head_that_does_not_fit_is_refused(void) {
    char out[40];
    CHECK_EQ_INT(http_build_head(out, sizeof out, "POST", "/a/long/path", "host", "tok",
                                 "application/octet-stream", 1), -1);
}

// Multiple small chunks, each split across its own feed boundary -- the
// case the real transport (arbitrary TCP/TLS record fragments) produces
// constantly, unlike the brief's single-feed chunked test.
static void test_chunked_multiple_chunks_byte_at_a_time(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    const char *msg = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
                       "3\r\nfoo\r\n3\r\nbar\r\n0\r\n\r\n";
    for (size_t i = 0; i < strlen(msg); i++) {
        CHECK(http_resp_feed(&r, (const uint8_t *)&msg[i], 1, sink, NULL),
              "byte-at-a-time feed should parse");
    }
    CHECK_EQ_INT(body_len, 6);
    CHECK(memcmp(body, "foobar", 6) == 0, "chunk bytes concatenated in order");
    CHECK(r.body_complete, "zero chunk terminates the body");
}

// No Content-Length and no Transfer-Encoding at all: the response can't be
// framed further, so it must be treated as complete right after headers
// rather than hanging forever waiting for a body that will never be
// delimited.
static void test_no_framing_header_completes_after_headers(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    FEED(&r, "HTTP/1.1 200 OK\r\n\r\n");
    CHECK(r.headers_done, "headers parsed");
    CHECK(r.body_complete, "no framing header means no further body to wait for");
    CHECK_EQ_INT(body_len, 0);
}

// --- Code review round 1: integer-overflow regressions ---

// A Content-Length that wraps `long` negative must not be treated as a
// small-or-zero body and reported complete. This is the reviewer's exact
// repro: 18446744073709551611 wraps signed 64-bit `long` to -5, and the old
// start_body_phase() fell through its `else` (neither == 0 nor > 0) straight
// to body_complete = true with nothing read.
static void test_content_length_overflow_rejected(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    bool ok = FEED(&r, "HTTP/1.1 200 OK\r\nContent-Length: 18446744073709551611"
                       "\r\n\r\nhelloworldXXXXXXXXXX");
    CHECK(!ok, "an overflowing Content-Length must be refused, not accepted");
    CHECK(!r.body_complete, "must not report a truncated body as complete");
    CHECK_EQ_INT(body_len, 0);

    // Also cover the sanity ceiling on its own: a value that is merely
    // absurd (far beyond anything this device ever legitimately fetches),
    // with no `long` wraparound involved, must be refused too -- not
    // accepted just because the arithmetic happened not to overflow.
    http_resp_t r2; http_resp_init(&r2); body_len = 0;
    bool ok2 = FEED(&r2, "HTTP/1.1 200 OK\r\nContent-Length: 999999999\r\n\r\n");
    CHECK(!ok2, "a Content-Length far beyond any legitimate body must be refused");
    CHECK(!r2.body_complete, "must not report completion for a rejected response");
}

// A chunk-size line whose hex value overflows must be rejected outright,
// the same way a bad hex digit already was -- not silently truncated to a
// small `int` (`ffffffffffffffff` wraps to -1 as a 64-bit `long`, and the
// old code's unguarded `size = size * 16 + d` produced exactly that), which
// would otherwise leave ST_CHUNK_DATA computing `int want = -1` and never
// advancing: every future feed keeps returning true while discarding all
// input, forever.
static void test_chunk_size_overflow_rejected(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    CHECK(FEED(&r, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"),
          "headers parse");
    bool ok = FEED(&r, "ffffffffffffffff\r\nhello");
    CHECK(!ok, "an overflowing chunk size must be refused, not silently stalled");
    CHECK(!r.body_complete, "must not report completion for a rejected response");
    CHECK_EQ_INT(body_len, 0);
}

// Minor: an overlong trailer line (after the terminating zero chunk) must
// not grow `_linelen` without bound. It never indexes the line buffer in
// this state, so the old code could not corrupt memory, but an unbounded
// signed-int counter is still a latent overflow (undefined behaviour once
// it wraps) for no reason -- it only ever needs to tell "was this line
// blank" apart from "was there anything on it", so it should cap at the
// line buffer's own size like every other line-accumulating state does.
static void test_chunk_trailer_linelen_bounded(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    CHECK(FEED(&r, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n"),
          "headers plus the terminating zero chunk parse");
    char junk[600];
    memset(junk, 'x', sizeof junk);
    CHECK(http_resp_feed(&r, (const uint8_t *)junk, (int)sizeof junk, sink, NULL),
          "an overlong, not-yet-terminated trailer line is not itself an error");
    CHECK(r._linelen <= (int)sizeof(r._linebuf),
          "_linelen must be capped at the line buffer size, not grown unbounded");
}

// I7: a 1xx is an INTERIM response -- no body, terminated by its own blank
// line, with the real response still to come on the same connection. Parsed
// as the status line it would be reported as THE response, `body_complete`
// declared with no framing header at all (start_body_phase's "nothing
// further can be delimited" arm), and the socket handed back with the actual
// response still inbound -- so every later response would belong to the
// previous request.
static void test_1xx_is_not_the_response(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    CHECK(FEED(&r, "HTTP/1.1 100 Continue\r\n\r\n"
                   "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello"),
          "an interim response followed by the real one parses");
    CHECK_EQ_INT(r.status, 200);
    CHECK(r.body_complete, "the final response's body is framed normally");
    CHECK_EQ_INT(body_len, 5);
    CHECK(memcmp(body, "hello", 5) == 0, "the body is the FINAL response's body");
}

// 103 Early Hints carries headers of its own (Link:, typically). None of
// them belong to the final response -- in particular a Content-Length or a
// Connection there must not frame or close anything.
// The on_header hook: every header of the final response, trimmed, and none of a 1xx's (the hook survives its restart).
static char hdr_seen[256];
static int hdr_count;
static void hdr_hook(void *ctx, const char *name, const char *val, int vlen) {
    (void)ctx;
    size_t o = strlen(hdr_seen);
    snprintf(hdr_seen + o, sizeof hdr_seen - o, "%s=%.*s;", name, vlen, val);
    hdr_count++;
}
static void test_header_hook(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    hdr_seen[0] = 0; hdr_count = 0;
    r.on_header = hdr_hook;
    CHECK(FEED(&r, "HTTP/1.1 103 Early Hints\r\nX-Rom-Sha256: early\r\n\r\n"
                   "HTTP/1.1 200 OK\r\nX-Rom-Sha256:  abc  \r\nContent-Length: 2\r\n\r\nhi"), "parses");
    CHECK_EQ_INT(r.status, 200);
    CHECK_EQ_INT(hdr_count, 2);
    CHECK(strcmp(hdr_seen, "X-Rom-Sha256=abc;Content-Length=2;") == 0, "the final response's headers, trimmed");
    CHECK(r.on_header == hdr_hook, "kept across the 1xx");
    // no hook: nothing breaks
    http_resp_t q; http_resp_init(&q);
    CHECK(FEED(&q, "HTTP/1.1 200 OK\r\nX-A: b\r\nContent-Length: 0\r\n\r\n"), "parses without a hook");
}

static void test_103_early_hints_headers_do_not_leak(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    CHECK(FEED(&r, "HTTP/1.1 103 Early Hints\r\n"
                   "Link: </s.css>; rel=preload\r\n"
                   "Connection: close\r\n"
                   "\r\n"
                   "HTTP/1.1 204 No Content\r\n\r\n"),
          "early hints then the real response parses");
    CHECK_EQ_INT(r.status, 204);
    CHECK(r.body_complete, "204 completes at the headers");
    CHECK(!r.connection_close,
          "an interim response's Connection: close is not the final response's");
    CHECK_EQ_INT(body_len, 0);
}

// The same, split at every awkward boundary the transport can deliver:
// mid-status-line, between \r and \n, and across the interim/final seam.
static void test_1xx_split_across_feeds(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    CHECK(FEED(&r, "HTTP/1.1 10"), "half an interim status line");
    CHECK(FEED(&r, "0 Continue\r"), "the rest of it, up to the CR");
    CHECK(FEED(&r, "\n\r"), "its blank line, split");
    CHECK(FEED(&r, "\nHTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nhi"), "the real one");
    CHECK_EQ_INT(r.status, 200);
    CHECK(r.body_complete, "the final response still frames");
    CHECK_EQ_INT(body_len, 2);
}

// I7: `Connection: close` says the peer is going away after this response.
// The parser records it; device_client.c is what acts on it (it abandons the
// connection instead of keeping it).
static void test_connection_close_is_recorded(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    CHECK(FEED(&r, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok"),
          "should parse");
    CHECK(r.connection_close, "Connection: close must be visible to the caller");
    CHECK(r.body_complete, "and the body still frames normally");
}

static void test_connection_keep_alive_is_not_close(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    CHECK(FEED(&r, "HTTP/1.1 204 No Content\r\nConnection: keep-alive\r\n\r\n"),
          "should parse");
    CHECK(!r.connection_close, "keep-alive is not close");
}

// A list, and the case that a prefix test would get wrong: "close" is a
// token anywhere in it, and "close" must not be found inside a longer token.
static void test_connection_close_inside_a_token_list(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    CHECK(FEED(&r, "HTTP/1.1 204 No Content\r\nCONNECTION: keep-alive, Close \r\n\r\n"),
          "should parse");
    CHECK(r.connection_close, "close as a later token, odd case and spacing, still counts");

    http_resp_t r2; http_resp_init(&r2);
    CHECK(FEED(&r2, "HTTP/1.1 204 No Content\r\nConnection: close-enough\r\n\r\n"),
          "should parse");
    CHECK(!r2.connection_close, "a longer token that merely starts with close is not close");
}

// Round 2, Important 1. `body_complete` is set at the end of the headers
// when nothing can delimit a body -- honest as a parser verdict, and
// unusable as a keep-alive signal, because the body is still on its way.
// has_explicit_framing is what tells the two apart.
static void test_close_delimited_is_complete_but_not_framed(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    CHECK(FEED(&r, "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n\r\n"), "should parse");
    CHECK(r.body_complete, "http.c still reports completion -- nothing can be delimited");
    CHECK(!r.has_explicit_framing,
          "but a close-delimited response was never framed, and must not be kept");
}

static void test_explicit_framing_is_recorded(void) {
    struct { const char *raw; const char *what; } ok[] = {
        { "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nhi",           "content-length" },
        { "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n",             "content-length 0" },
        { "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n", "chunked" },
        { "HTTP/1.1 204 No Content\r\n\r\n",                          "204" },
        { "HTTP/1.1 304 Not Modified\r\n\r\n",                        "304" },
    };
    for (unsigned i = 0; i < sizeof ok / sizeof ok[0]; i++) {
        http_resp_t r; http_resp_init(&r); body_len = 0;
        CHECK(FEED(&r, ok[i].raw), ok[i].what);
        CHECK(r.has_explicit_framing, ok[i].what);
    }
}

// "Transfer-Encoding: gzip, chunked" is RFC-legal -- chunked is required to
// be the LAST coding applied, so it is routinely not the first token. A
// prefix test saw "gzip", left `chunked` false, found no Content-Length
// either, and framed the whole thing as close-delimited: complete at the end
// of the headers, with every body byte still to come.
static void test_transfer_encoding_list_is_chunked(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    CHECK(FEED(&r, "HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip, chunked\r\n\r\n"
                   "5\r\nhello\r\n0\r\n\r\n"), "should parse");
    CHECK(r.chunked, "chunked is chunked wherever it sits in the list");
    CHECK(r.has_explicit_framing, "and that counts as explicit framing");
    CHECK(r.body_complete, "the zero chunk terminates the body");
    CHECK_EQ_INT(body_len, 5);
}

static void test_transfer_encoding_not_chunked_is_not_framed(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    CHECK(FEED(&r, "HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip\r\n\r\n"), "should parse");
    CHECK(!r.chunked, "gzip alone is not chunked");
    CHECK(!r.has_explicit_framing, "and gzip alone delimits nothing");
}

// Round 2, Minor 3. Bytes after the end of a complete response used to be
// discarded silently, so by the time the transport decided whether to keep
// the connection they were gone and "drained to the last byte" could not be
// checked at all.
static void test_bytes_after_completion_are_recorded(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    CHECK(FEED(&r, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nhi"), "should parse");
    CHECK(!r.extra_after_complete, "nothing arrived after this one");
    CHECK(FEED(&r, "HTTP/1.1 200 OK\r\n"), "trailing bytes are not themselves an error");
    CHECK(r.extra_after_complete, "but they must be recorded");
}

static void test_bytes_after_completion_in_the_same_feed(void) {
    http_resp_t r; http_resp_init(&r); body_len = 0;
    CHECK(FEED(&r, "HTTP/1.1 204 No Content\r\n\r\nleftovers"), "should parse");
    CHECK(r.body_complete, "204 completes at the headers");
    CHECK(r.extra_after_complete, "the leftovers in the same buffer count too");
}

int main(void) {
    RUN(test_content_length_body); RUN(test_chunked_body);
    RUN(test_split_across_feeds); RUN(test_204_has_no_body);
    RUN(test_request_includes_bearer); RUN(test_request_refuses_overflow);
    RUN(test_header_names_case_insensitive); RUN(test_304_has_no_body);
    RUN(test_split_inside_header_name_and_terminators);
    RUN(test_chunked_split_inside_size_line_and_boundary);
    RUN(test_chunked_multiple_chunks_byte_at_a_time);
    RUN(test_no_framing_header_completes_after_headers);
    RUN(test_content_length_overflow_rejected);
    RUN(test_chunk_size_overflow_rejected);
    RUN(test_chunk_trailer_linelen_bounded);
    RUN(test_1xx_is_not_the_response);
    RUN(test_103_early_hints_headers_do_not_leak);
    RUN(test_header_hook);
    RUN(test_1xx_split_across_feeds);
    RUN(test_connection_close_is_recorded);
    RUN(test_connection_keep_alive_is_not_close);
    RUN(test_connection_close_inside_a_token_list);
    RUN(test_close_delimited_is_complete_but_not_framed);
    RUN(test_explicit_framing_is_recorded);
    RUN(test_transfer_encoding_list_is_chunked);
    RUN(test_transfer_encoding_not_chunked_is_not_framed);
    RUN(test_bytes_after_completion_are_recorded);
    RUN(test_bytes_after_completion_in_the_same_feed);
    RUN(head_for_a_binary_body); RUN(head_for_an_empty_post_still_says_zero);
    RUN(head_that_does_not_fit_is_refused);
    return REPORT();
}
