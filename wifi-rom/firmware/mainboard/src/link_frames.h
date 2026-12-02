#pragma once
/*
 * The request frames of the adapter link that carry more than a byte or two, built here apart from the SPI side
 * (adapter_link.c) so the host tests can pin their bytes against the adapter's layout (firmware/adapter/src/link.c,
 * the comment at the top). Pure.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "adapter_link.h"

#define LINK_ARRANGE_FRAME_MAX (2 + 8 * LINK_MAX_IMAGES + 9)
#define LINK_READ_FRAME        15

// ARRANGE: 0x08, n, n x {crc, size}, has_default, {crc, size} (left out without a default). Returns its length,
// 0 if n is out of range.
size_t link_frame_arrange(uint8_t out[LINK_ARRANGE_FRAME_MAX], const link_ref_t *order, int n, const link_ref_t *def);
// READ: 0x09, crc, size, pos, len u16. Returns its length (LINK_READ_FRAME).
size_t link_frame_read(uint8_t out[LINK_READ_FRAME], link_ref_t img, uint32_t pos, uint16_t len);

// MENU_SET: 0x0A, offset u16, total u16, data (len <= LINK_MENU_PIECE). Returns its length, 0 if len is out of range.
#define LINK_MENU_PIECE      512
#define LINK_MENU_SET_FRAME  (5 + LINK_MENU_PIECE)
size_t link_frame_menu_set(uint8_t out[LINK_MENU_SET_FRAME], uint16_t offset, uint16_t total, const uint8_t *data,
                           size_t len);
// MENU_GET: 0x0B, offset u16. Returns its length (3).
#define LINK_MENU_GET_FRAME  3
size_t link_frame_menu_get(uint8_t out[LINK_MENU_GET_FRAME], uint16_t offset);

// HELLO's answer (payload after cmd and status, n bytes) into h (proto 6: then the fw byte, after the want: fw_known,
// and the want read only when the whole tail has one of its three lengths): the fixed 26 bytes, the fw string, and from proto 4 a
// NUL then the want. Proto 4: want_crc u32, want_size u32, taken only when exactly 8 bytes follow the NUL that ends the
// fw string. Proto 5: want_kind u8, then kind 1 (a fetch) crc u32, size u32; kind 2 (a library page) offset u32,
// limit u8; kind 0 nothing: taken only when exactly the bytes of its kind follow the NUL (1, 9 or 6). Anything else:
// no want, so a garbled or clipped answer never names an image or a page. The fw string is kept up to 47 characters
// however long it is. False if it is too short. LINK_HELLO_MAX: the most any HELLO payload can be (the
// adapter's response buffer, link.h LINK_TX_MAX 600, less its 4-byte head): read into a buffer of at least that.
#define LINK_HELLO_MAX 596
bool link_parse_hello(const uint8_t *b, size_t n, link_hello_t *h);

// LIST's answer (payload, n bytes): count u8, selected i8, current i8, then 17 bytes an image. False if it doesn't add
// up (count over LINK_MAX_IMAGES, or shorter than count images). LINK_LIST_MAX: the most a LIST payload can be.
#define LINK_LIST_MAX (3 + 17 * LINK_MAX_IMAGES)
bool link_parse_list(const uint8_t *b, size_t n, link_list_t *l);

// LIB_PAGE: 0x0C, total u32, offset u32, n u8, n x {crc u32, size u32, len u8, name[len]}. Returns its length, 0 if n
// is out of range (over LINK_LIB_PAGE_MAX) or a name's len over LINK_LIB_NAME_MAX.
#define LINK_LIB_PAGE_FRAME (10 + LINK_LIB_PAGE_MAX * (9 + LINK_LIB_NAME_MAX))
size_t link_frame_lib_page(uint8_t out[LINK_LIB_PAGE_FRAME], uint32_t total, uint32_t offset, const link_lib_entry_t *e,
                           int n);

// One upload's frames: WRITE_BEGIN size crc [flags] (the flags byte only when not 0: an adapter before proto 3 takes
// the 8-byte form only), WRITE_DATA pos + up to LINK_UPLOAD_BLOCK bytes each, WRITE_END -> *index. Each frame goes out
// through send exactly once; the first status other than LINK_OK ends the upload and is returned (send decides
// whether a BUSY is waited out: adapter_link.c's link_upload does, the boot menu's fetch doesn't). progress (may be
// NULL) after each WRITE_DATA with the bytes sent so far. req is the frame buffer (LINK_UPLOAD_FRAME bytes).
#define LINK_UPLOAD_BLOCK 1024
#define LINK_UPLOAD_FRAME (5 + LINK_UPLOAD_BLOCK)
typedef link_status_t (*link_send_t)(void *ctx, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got);
link_status_t link_upload_frames(link_send_t send, void *ctx, uint8_t req[LINK_UPLOAD_FRAME], const uint8_t *img,
                                 uint32_t size, uint8_t flags, int *index,
                                 void (*progress)(uint32_t done, uint32_t total));

// The adapter's own firmware (proto 6): FW_BEGIN 0x13 size u32, sha256[32]; FW_DATA 0x14 pos u32 + 1..LINK_UPLOAD_BLOCK
// bytes (0 if len is out of range); FW_END (0x15) and FW_BOOT (0x16) are the command byte alone.
#define LINK_FW_BEGIN_FRAME 37
size_t link_frame_fw_begin(uint8_t out[LINK_FW_BEGIN_FRAME], uint32_t size, const uint8_t sha256[32]);
size_t link_frame_fw_data(uint8_t out[LINK_UPLOAD_FRAME], uint32_t pos, const uint8_t *data, size_t len);
