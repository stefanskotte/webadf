#pragma once
#include <stddef.h>
#include <stdint.h>

// One-shot or incremental: crc = crc32_update(0, buf, len); crc = crc32_update(crc, more, n);
uint32_t crc32_update(uint32_t crc, const void *data, size_t len);

// Fast path for word loops: start with 0xffffffff, feed words, finish with ~value.
uint32_t crc32_step_word(uint32_t crc_inverted, uint32_t w);
