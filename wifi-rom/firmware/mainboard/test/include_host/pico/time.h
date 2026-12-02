// Host stand-in for the pico-sdk's pico/time.h (test_host): sleeps move the test's clock (test_host.c s_clock).
#pragma once
#include <stdint.h>
extern uint32_t s_clock;
static inline void sleep_ms(uint32_t ms) { s_clock += ms; }
static inline void sleep_us(uint64_t us) { (void)us; }
