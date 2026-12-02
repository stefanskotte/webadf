// Host stand-ins for the flash calls net_setting.c's device half makes (test_net_setting): a small flash in memory, and
// flash_safe_execute calling the test's hook in the middle of the write (another core's want landing meanwhile).
#pragma once
#include <stddef.h>
#include <stdint.h>
#define PICO_OK 0
#define FLASH_SECTOR_SIZE 4096u
#define FLASH_PAGE_SIZE 256u
#define PICO_FLASH_SIZE_BYTES (16u * FLASH_SECTOR_SIZE)
extern uint8_t ns_flash[PICO_FLASH_SIZE_BYTES];
extern int ns_writes, ns_fail_next;
extern void (*ns_during_write)(void);
#define XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE ((uintptr_t)ns_flash)
static inline void flash_range_erase(uint32_t off, size_t n) { for (size_t i = 0; i < n; i++) ns_flash[off + i] = 0xFF; }
static inline void flash_range_program(uint32_t off, const uint8_t *d, size_t n) {
    for (size_t i = 0; i < n; i++) ns_flash[off + i] = d[i];
}
static inline int flash_safe_execute(void (*fn)(void *), void *p, uint32_t ms) {
    (void)ms;
    if (ns_fail_next) { ns_fail_next = 0; return -1; }
    if (ns_during_write) { void (*h)(void) = ns_during_write; ns_during_write = NULL; h(); }
    fn(p);
    ns_writes++;
    return PICO_OK;
}
