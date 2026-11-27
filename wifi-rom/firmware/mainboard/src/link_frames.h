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
