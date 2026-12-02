// The link's streaming self-test, the main board's side: see link_stream.h.
#include "link_stream.h"
#include "rom_psram.h"

#include <string.h>
#include "crc32.h"

static void le32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void le16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

void ls_pattern(uint8_t *out, uint32_t seq, uint16_t n) {
    for (uint32_t i = 0; i < n; i++) out[i] = lt_byte(seq, i);
}

size_t ls_frame_sink(uint8_t *out, uint32_t seq, const uint8_t *data, uint16_t n) {
    if (n > LT_SINK_MAX) return 0;
    out[0] = LT_CMD;
    out[1] = LT_SINK;
    le32(out + 2, seq);
    le16(out + 6, n);
    memcpy(out + LT_SINK_HEAD, data, n);
    le32(out + LT_SINK_HEAD + n, crc32_update(0, out + 2, 6u + n));
    return LT_SINK_FRAME(n);
}

size_t ls_frame_source(uint8_t out[8], uint32_t seq, uint16_t n) {
    out[0] = LT_CMD;
    out[1] = LT_SOURCE;
    le32(out + 2, seq);
    le16(out + 6, n);
    return 8;
}

bool ls_source_check(const uint8_t *b, size_t n, uint32_t seq, uint16_t len) {
    if (n != LT_SOURCE_ANSWER(len) || rd32(b) != seq || rd16(b + 4) != len) return false;
    if (crc32_update(0, b, 6u + len) != rd32(b + 6 + len)) return false;
    for (uint32_t i = 0; i < len; i++)
        if (b[6 + i] != lt_byte(seq, i)) return false;   // (a frame from the wrong place, CRC and all)
    return true;
}

// A failure the next try may put right: the answer lost or garbled on the way.
static bool transient(link_status_t s) { return s == LINK_E_TIMEOUT || s == LINK_E_PROTOCOL; }

link_status_t ls_sink(ls_xfer_t x, void *ctx, uint32_t bytes, uint16_t frame, ls_stats_t *st) {
    static ROM_PSRAM_COMBO("lsreq") uint8_t req[LT_SINK_FRAME(LT_SINK_MAX)];   // (PSRAM: built before each use)
    static ROM_PSRAM_COMBO("lsdata") uint8_t data[LT_SINK_MAX];
    uint8_t ans[24];
    size_t got;
    memset(st, 0, sizeof *st);
    if (frame == 0 || frame > LT_SINK_MAX) return LINK_E_ARGS;
    const uint8_t reset[2] = {LT_CMD, LT_RESET};
    link_status_t s = x(ctx, reset, 2, ans, sizeof ans, &got);
    if (s) return s;
    uint32_t frames = (bytes + frame - 1) / frame, seq = 0;
    int tries = 0;
    while (seq < frames) {
        uint16_t n = (uint16_t)(seq + 1 < frames || bytes % frame == 0 ? frame : bytes % frame);
        ls_pattern(data, seq, n);
        size_t len = ls_frame_sink(req, seq, data, n);
        if (++tries > LS_TRIES) return LINK_E_TIMEOUT;
        st->sent++;
        s = x(ctx, req, len, ans, sizeof ans, &got);
        if (transient(s)) { st->lost++; continue; }
        if (s) return s;
        if (got != 9) { st->lost++; continue; }
        uint32_t expected = rd32(ans + 1);
        switch (ans[0]) {
        case LT_TAKEN:
            st->frames++;
            st->bytes += n;
            seq++;
            tries = 0;
            break;
        case LT_DUP:    // taken before, its answer lost: on to the one it expects
            st->dups++;
            if (expected == seq + 1) { st->frames++; st->bytes += n; }
            seq = expected;
            tries = 0;
            break;
        case LT_CRC:
            st->crc++;
            break;
        case LT_GAP:    // frames lost before this one: back to the first it is missing
            st->gaps++;
            if (expected > seq) return LINK_E_PROTOCOL;
            for (uint32_t k = expected; k < seq; k++) {   // (counted as through when they first went: take them back)
                uint16_t m = (uint16_t)(k + 1 < frames || bytes % frame == 0 ? frame : bytes % frame);
                if (st->frames) { st->frames--; st->bytes -= m; }
            }
            seq = expected;
            break;
        default:
            return LINK_E_PROTOCOL;
        }
    }
    // The sink's own count must be what went through.
    const uint8_t stats[2] = {LT_CMD, LT_STATS};
    if ((s = x(ctx, stats, 2, ans, sizeof ans, &got))) return s;
    if (got != 24 || rd32(ans) != frames || rd32(ans + 4) != bytes || st->bytes != bytes) return LINK_E_CRC;
    return LINK_OK;
}

link_status_t ls_source(ls_xfer_t x, void *ctx, uint32_t bytes, uint16_t frame, ls_stats_t *st) {
    static ROM_PSRAM_COMBO("lsans") uint8_t ans[LT_SOURCE_ANSWER(LT_SOURCE_MAX)];   // (PSRAM: read into before each use)
    uint8_t req[8];
    size_t got;
    memset(st, 0, sizeof *st);
    if (frame == 0 || frame > LT_SOURCE_MAX) return LINK_E_ARGS;
    uint32_t frames = (bytes + frame - 1) / frame;
    for (uint32_t seq = 0; seq < frames;) {
        uint16_t n = (uint16_t)(seq + 1 < frames || bytes % frame == 0 ? frame : bytes % frame);
        int tries = 0;
        for (;;) {
            if (++tries > LS_TRIES) return LINK_E_TIMEOUT;
            st->sent++;
            link_status_t s = x(ctx, req, ls_frame_source(req, seq, n), ans, sizeof ans, &got);
            if (transient(s)) { st->lost++; continue; }
            if (s) return s;
            if (!ls_source_check(ans, got, seq, n)) { st->crc++; continue; }
            break;
        }
        st->frames++;
        st->bytes += n;
        seq++;
    }
    return LINK_OK;
}
