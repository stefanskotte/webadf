// See link_frames.h. Little-endian throughout, as the adapter reads them.
#include "link_frames.h"

#include <string.h>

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
