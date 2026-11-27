#pragma once
#include <stdbool.h>
#include "pico/stdio/driver.h"
static inline void stdio_flush(void) {}
static inline void stdio_set_driver_enabled(stdio_driver_t *d, bool on) { (void)d; (void)on; }
