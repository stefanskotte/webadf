#include "flash_host.h"

#include <stdlib.h>
#include <string.h>
#include "hardware/flash.h"
#include "pico/platform.h"

uint8_t *wifirom_sim_flash;
jmp_buf flash_host_cut_jmp;
static int ops_done, erases_done, cut_at;   // cut_at: 1-based op to cut, 0 = none armed
static size_t cut_bytes;

void flash_host_reset(void) {
    if (!wifirom_sim_flash) wifirom_sim_flash = malloc(FLASH_HOST_BYTES);
    if (!wifirom_sim_flash) abort();
    memset(wifirom_sim_flash, 0xff, FLASH_HOST_BYTES);
    ops_done = erases_done = cut_at = 0;
    cut_bytes = 0;
}

void flash_host_cut_after(int ops, size_t bytes) { ops_done = erases_done = 0; cut_at = ops; cut_bytes = bytes; }
int flash_host_ops(void) { return ops_done; }
int flash_host_erases(void) { return erases_done; }

// Counts the op; true if this is the one to tear.
static int begin_op(void) {
    ops_done++;
    return cut_at && ops_done == cut_at;
}

void flash_range_erase(uint32_t off, size_t count) {
    if (off % FLASH_SECTOR_SIZE || count % FLASH_SECTOR_SIZE || off + count > FLASH_HOST_BYTES) abort();
    int cut = begin_op();
    erases_done++;
    size_t n = cut ? (cut_bytes < count ? cut_bytes : count) : count;
    memset(wifirom_sim_flash + off, 0xff, n);
    if (cut) { cut_at = 0; longjmp(flash_host_cut_jmp, 1); }
}

void flash_range_program(uint32_t off, const uint8_t *data, size_t count) {
    if (off % FLASH_PAGE_SIZE || count % FLASH_PAGE_SIZE || off + count > FLASH_HOST_BYTES) abort();
    int cut = begin_op();
    size_t n = cut ? (cut_bytes < count ? cut_bytes : count) : count;
    for (size_t i = 0; i < n; i++) wifirom_sim_flash[off + i] &= data[i];   // NOR: programming only clears bits
    if (cut) { cut_at = 0; longjmp(flash_host_cut_jmp, 1); }
}
