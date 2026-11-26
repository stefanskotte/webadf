// WinUAE model of the wifirom adapter: the adapter's flash, memory-mapped as XIP would be.
#pragma once
#include <stdint.h>
extern uint8_t *wifirom_sim_flash;
#define XIP_BASE ((uintptr_t)wifirom_sim_flash)
#define __no_inline_not_in_flash_func(f) f
#define __not_in_flash_func(f) f
