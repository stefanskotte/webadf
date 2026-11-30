// Host stand-in for the pico-sdk's pico/time.h (test_console): a clock that never moves, and sleeps that take no time.
#pragma once
#include <stdint.h>
static inline uint64_t time_us_64(void) { return 0; }
static inline void sleep_ms(uint32_t ms) { (void)ms; }
static inline uint32_t time_us_32(void) { return 0; }
