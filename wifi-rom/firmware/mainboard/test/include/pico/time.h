// Host stand-in for the pico-sdk's pico/time.h (test_console): a clock that never moves.
#pragma once
#include <stdint.h>
static inline uint64_t time_us_64(void) { return 0; }
