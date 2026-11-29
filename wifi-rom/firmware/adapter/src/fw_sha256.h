#pragma once
#include <stddef.h>
#include <stdint.h>

/*
 * SHA-256 (FIPS 180-4), small: the firmware update's check (fw_slot.c) hashes the slot it wrote, read back from flash.
 * The context is 108 bytes and lives on the caller's stack for the one call that needs it (the adapter has no RAM to
 * keep one); the block transform keeps a 16-word schedule, not 64. (Not the floppy's sha256.c: its schedule is a
 * 256-byte static, and the main board, which builds both source trees, needs the names apart.)
 */
typedef struct {
    uint32_t h[8];
    uint64_t len;        // bytes hashed so far
    uint8_t buf[64];
    uint32_t n;          // bytes in buf
} fw_sha256_t;

void fw_sha256_init(fw_sha256_t *s);
void fw_sha256_update(fw_sha256_t *s, const uint8_t *d, size_t n);
void fw_sha256_final(fw_sha256_t *s, uint8_t out[32]);
