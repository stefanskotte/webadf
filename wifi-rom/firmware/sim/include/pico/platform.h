// WinUAE model of the wifirom adapter: the adapter's flash, memory-mapped as XIP would be.
#pragma once
#include <stdint.h>
extern uint8_t *wifirom_sim_flash;
#define XIP_BASE ((uintptr_t)wifirom_sim_flash)
// The untranslated window (rom_store.h ROM_FLASH_RAW): on the host there is no translation, so the same bytes.
#define XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE XIP_BASE
#define __no_inline_not_in_flash_func(f) f
#define __not_in_flash_func(f) f
