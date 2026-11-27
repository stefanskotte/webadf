#pragma once
#include "pico/time.h"
static inline uint32_t time_us_32(void) { return (uint32_t)time_us_64(); }
