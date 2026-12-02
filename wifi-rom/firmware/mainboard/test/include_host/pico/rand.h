// Host stand-in for the pico-sdk's pico/rand.h (test_host).
#pragma once
#include <stdint.h>
static inline uint32_t get_rand_32(void) { return 0x0a1b2c3du; }
