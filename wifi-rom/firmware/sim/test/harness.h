// Shared by the host tests (test_*.c): checks, the flash helpers and a way to put images into the store.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include "flash_host.h"
#include "rom_store.h"

extern int harness_checks, harness_failures;
#define CHECK(c) do { harness_checks++; if (!(c)) { harness_failures++; \
    printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#define HOST_ADD_FAIL 0xffffffffu   // host_add_image's refusal / CRC-failure value
#define K256 (256u * 1024u)

void host_reset_flash(void);   // a blank 16 MB flash, no cut armed

/*
 * Writes a WROM container the way the link's write path does (adapter/src/link.c: WRITE_BEGIN case 0x10 at
 * ~247, put_bytes/flush_page ~144-165, WRITE_END case 0x12 at ~269): refuses size 0, size & 3 and no room;
 * streams the payload a page at a time, erasing each sector as the stream reaches it; erases the sector after
 * the image; checks the CRC over flash; programs the header page last. Like WRITE_BEGIN, it compacts the store
 * first when the end lacks room but removed images' space would make it fit (rom_store_free). Returns the image's flash offset, or
 * HOST_ADD_FAIL if refused or the CRC failed. Flash calls may longjmp (flash_host_cut_after).
 */
uint32_t host_add_image(const uint8_t *payload, uint32_t size);
// As host_add_image, with the header's version word given: WROM_VERSION_ONCE writes a once image (link WRITE_BEGIN's
// flags bit 0; this does not delete other once images, as the link does).
uint32_t host_add_image_v(const uint8_t *payload, uint32_t size, uint32_t version);
// The write alone, at rom_store_end(), with none of the refusals (what older firmware could leave: a 33rd image).
uint32_t host_write_image(const uint8_t *payload, uint32_t size);

// Saves flash [0, len) / puts it back (no cut armed, op counter zeroed): a setup reused by a cut sweep. The
// flash past len must not have been written since the snapshot (it isn't restored).
void host_snapshot(uint32_t len);
void host_restore(void);

// A Kickstart-looking payload (0x1114 4ef9 ..., version in bytes 12-15), the rest pseudo-random from seed.
void make_payload(uint8_t *p, uint32_t size, uint16_t ver, uint16_t rev, unsigned seed);

// One test: name + function. run_tests prints "ok/FAIL: name" per test and the totals; returns the exit code.
typedef struct { const char *name; void (*fn)(void); } harness_test_t;
int run_tests(const harness_test_t *t, unsigned n);
