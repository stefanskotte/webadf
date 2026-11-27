#pragma once
/*
 * The request frames of the adapter link that carry more than a byte or two, built here apart from the SPI side
 * (adapter_link.c) so the host tests can pin their bytes against the adapter's layout (firmware/adapter/src/link.c,
 * the comment at the top). Pure.
 */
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
