// See link_frames.h. Little-endian throughout, as the adapter reads them.
#include "link_frames.h"

#include <string.h>
#include "crc32.h"

static uint8_t *put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
    return p + 4;
}

size_t link_frame_arrange(uint8_t out[LINK_ARRANGE_FRAME_MAX], const link_ref_t *order, int n, const link_ref_t *def) {
    if (n < 0 || n > LINK_MAX_IMAGES) return 0;
    uint8_t *p = out;
    *p++ = 0x08;
    *p++ = (uint8_t)n;
    for (int i = 0; i < n; i++) { p = put32(p, order[i].crc); p = put32(p, order[i].size); }
    *p++ = def != NULL;
    if (def) { p = put32(p, def->crc); p = put32(p, def->size); }
    return (size_t)(p - out);
}

size_t link_frame_read(uint8_t out[LINK_READ_FRAME], link_ref_t img, uint32_t pos, uint16_t len) {
    uint8_t *p = out;
    *p++ = 0x09;
    p = put32(p, img.crc);
    p = put32(p, img.size);
    p = put32(p, pos);
    *p++ = (uint8_t)len;
    *p++ = (uint8_t)(len >> 8);
    return (size_t)(p - out);
}

size_t link_frame_menu_set(uint8_t out[LINK_MENU_SET_FRAME], uint16_t offset, uint16_t total, const uint8_t *data,
                           size_t len) {
    if (len > LINK_MENU_PIECE) return 0;
    out[0] = 0x0A;
    out[1] = (uint8_t)offset; out[2] = (uint8_t)(offset >> 8);
    out[3] = (uint8_t)total; out[4] = (uint8_t)(total >> 8);
    if (len) memcpy(out + 5, data, len);
    return 5 + len;
}

size_t link_frame_menu_get(uint8_t out[LINK_MENU_GET_FRAME], uint16_t offset) {
    out[0] = 0x0B;
    out[1] = (uint8_t)offset; out[2] = (uint8_t)(offset >> 8);
    return 3;
}

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

bool link_parse_hello(const uint8_t *b, size_t n, link_hello_t *h) {
    if (n < 26) return false;
    memset(h, 0, sizeof *h);
    h->proto = b[0]; h->role = b[1]; h->count = b[2]; h->current = (int8_t)b[3]; h->selected = (int8_t)b[4];
    h->phase = b[5];
    h->serving_crc = le32(b + 6); h->reads = le32(b + 10); h->late = le32(b + 14); h->switches = le32(b + 18);
    h->free = le32(b + 22);
    if (h->proto == LINK_PROTO_WANT && n < 26 + 1 + 8) return false;
    if (h->proto >= LINK_PROTO_PAGE && n < 26 + 1 + 1) return false;
    size_t nul = 26;   // the fw string ends at its NUL (proto 4) or at the end (before)
    while (nul < n && b[nul]) nul++;
    size_t fl = nul - 26 < sizeof h->fw - 1 ? nul - 26 : sizeof h->fw - 1;
    memcpy(h->fw, b + 26, fl);
    h->fw[fl] = 0;
    if (h->proto < LINK_PROTO_WANT || nul >= n) return true;   // no want (or no NUL: none readable)
    const uint8_t *w = b + nul + 1;
    size_t rest = n - nul - 1;
    if (h->proto >= LINK_PROTO_FW) {
        // proto 6: the fw byte after the want, so 2 (kind 0), 10 (kind 1) or 7 (kind 2) bytes; any other length
        // carries neither (a clipped or garbled answer)
        size_t want = w[0] == 0 ? 1 : w[0] == 1 ? 9 : w[0] == 2 ? 6 : 0;
        if (!want || rest != want + 1) return true;
        uint8_t f = w[want];
        h->fw_known = true;
        h->fw_slot = f & 3;
        h->fw_trial = (f & 4) != 0;
        h->fw_ready = (f & 8) != 0;
        h->fw_staged = (f & 16) != 0;
        h->fw_reverted = (f & 32) != 0;
        rest = want;   // the want as proto 5 reads it
    }
    if (h->proto == LINK_PROTO_WANT) {   // proto 4: the fetch's crc and size, nothing else
        if (rest == 8) { h->want_crc = le32(w); h->want_size = le32(w + 4); }
    } else if (w[0] == 1 && rest == 9) {   // proto 5, kind 1: a fetch
        h->want_crc = le32(w + 1);
        h->want_size = le32(w + 5);
    } else if (w[0] == 2 && rest == 6) {   // kind 2: a page of the library
        h->want_page = true;
        h->want_offset = le32(w + 1);
        h->want_limit = w[5];
    }
    return true;
}

bool link_parse_list(const uint8_t *b, size_t n, link_list_t *l) {
    if (n < 3 || b[0] > LINK_MAX_IMAGES || n < 3 + 17u * b[0]) return false;
    l->count = b[0]; l->selected = (int8_t)b[1]; l->current = (int8_t)b[2];
    for (int i = 0; i < l->count; i++) {
        const uint8_t *e = b + 3 + 17 * i;
        link_image_t *m = &l->img[i];
        m->offset = le32(e); m->size = le32(e + 4); m->crc32 = le32(e + 8);
        m->ver = (uint16_t)(e[12] | e[13] << 8); m->rev = (uint16_t)(e[14] | e[15] << 8);
        m->kick = e[16] & 1; m->servable = e[16] & 2; m->once = e[16] & 4;
    }
    return true;
}

size_t link_frame_lib_page(uint8_t out[LINK_LIB_PAGE_FRAME], uint32_t total, uint32_t offset, const link_lib_entry_t *e,
                           int n) {
    if (n < 0 || n > LINK_LIB_PAGE_MAX) return 0;
    uint8_t *p = out;
    *p++ = 0x0C;
    p = put32(p, total);
    p = put32(p, offset);
    *p++ = (uint8_t)n;
    for (int k = 0; k < n; k++) {
        if (e[k].len > LINK_LIB_NAME_MAX) return 0;
        p = put32(p, e[k].crc);
        p = put32(p, e[k].size);
        *p++ = e[k].len;
        memcpy(p, e[k].name, e[k].len);
        p += e[k].len;
    }
    return (size_t)(p - out);
}

link_status_t link_upload_frames(link_send_t send, void *ctx, uint8_t req[LINK_UPLOAD_FRAME], const uint8_t *img,
                                 uint32_t size, uint8_t flags, int *index,
                                 void (*progress)(uint32_t done, uint32_t total)) {
    uint8_t b[8];
    size_t n = 0;
    req[0] = 0x10;
    put32(req + 1, size);
    put32(req + 5, crc32_update(0, img, size));
    req[9] = flags;
    link_status_t s = send(ctx, req, flags ? 10 : 9, b, sizeof b, &n);
    if (s) return s;
    for (uint32_t pos = 0; pos < size; pos += LINK_UPLOAD_BLOCK) {
        uint32_t k = size - pos < LINK_UPLOAD_BLOCK ? size - pos : LINK_UPLOAD_BLOCK;
        req[0] = 0x11;
        put32(req + 1, pos);
        memcpy(req + 5, img + pos, k);
        if ((s = send(ctx, req, 5 + k, NULL, 0, NULL))) return s;
        if (progress) progress(pos + k, size);
    }
    req[0] = 0x12;
    n = 0;
    if ((s = send(ctx, req, 1, b, sizeof b, &n))) return s;
    if (n < 1) return LINK_E_PROTOCOL;
    if (index) *index = (int8_t)b[0];
    return LINK_OK;
}

size_t link_frame_fw_begin(uint8_t out[LINK_FW_BEGIN_FRAME], uint32_t size, const uint8_t sha256[32]) {
    out[0] = 0x13;
    put32(out + 1, size);
    memcpy(out + 5, sha256, 32);
    return LINK_FW_BEGIN_FRAME;
}

size_t link_frame_fw_data(uint8_t out[LINK_UPLOAD_FRAME], uint32_t pos, const uint8_t *data, size_t len) {
    if (len == 0 || len > LINK_UPLOAD_BLOCK) return 0;
    out[0] = 0x14;
    put32(out + 1, pos);
    memcpy(out + 5, data, len);
    return 5 + len;
}
