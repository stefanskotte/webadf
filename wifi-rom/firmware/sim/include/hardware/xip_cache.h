#pragma once
#include <stdint.h>
// Host stand-in: no cache to flush. Counted (a weak definition, one per program), so a test can check that a hot path
// never flushes it (menu_config.c's record lookup does).
__attribute__((weak)) uint32_t wifirom_sim_xip_flushes;
static inline void xip_cache_invalidate_all(void) { wifirom_sim_xip_flushes++; }
