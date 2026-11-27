// WinUAE model of the wifirom adapter: emulated time instead of the RP2350 timer (see wifirom_sim.c).
#pragma once
#include <stdint.h>
typedef uint64_t absolute_time_t;
uint64_t time_us_64(void);
static inline absolute_time_t get_absolute_time(void) { return time_us_64(); }
static inline uint32_t to_ms_since_boot(absolute_time_t t) { return (uint32_t)(t / 1000); }
