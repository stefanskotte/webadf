#include "flash_host.h"

#include <stdlib.h>
#include <string.h>
#include "hardware/flash.h"
#include "pico/platform.h"

uint8_t *wifirom_sim_flash;
jmp_buf flash_host_cut_jmp;
static int ops_done, cut_at;   // cut_at: 1-based op to cut, 0 = none

void flash_host_reset(void) {
    if (!wifirom_sim_flash) wifirom_sim_flash = malloc(FLASH_HOST_BYTES);
    memset(wifirom_sim_flash, 0xff, FLASH_HOST_BYTES);
    ops_done = cut_at = 0;
}

void flash_host_cut_after(int ops) { ops_done = 0; cut_at = ops; }
int flash_host_ops(void) { return ops_done; }

static int cutting(void) { return cut_at && ++ops_done == cut_at; }

void flash_range_erase(uint32_t off, size_t count) {
    if (off % FLASH_SECTOR_SIZE || count % FLASH_SECTOR_SIZE || off + count > FLASH_HOST_BYTES) abort();
    int cut = cutting();
    if (!cut && !cut_at) ops_done++;
    memset(wifirom_sim_flash + off, 0xff, cut ? count / 2 : count);   // a cut erase clears half the range
    if (cut) { cut_at = 0; longjmp(flash_host_cut_jmp, 1); }
}

void flash_range_program(uint32_t off, const uint8_t *data, size_t count) {
    if (off % FLASH_PAGE_SIZE || count % FLASH_PAGE_SIZE || off + count > FLASH_HOST_BYTES) abort();
    int cut = cutting();
    if (!cut && !cut_at) ops_done++;
    size_t n = cut ? count / 32 : count;   // a cut program lands 8 bytes of a page: a header torn after magic+version
    for (size_t i = 0; i < n; i++) wifirom_sim_flash[off + i] &= data[i];
    if (cut) { cut_at = 0; longjmp(flash_host_cut_jmp, 1); }
}
