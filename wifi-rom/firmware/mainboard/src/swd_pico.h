#pragma once
/*
 * swd_io_t on two of a Pico's GPIOs (bit-banged, on the calling core: the combined board's core1, never core0), for
 * the adapter rescue (adapter_rescue.h). CMSIS-DAP's timing: SWCLK idles high; the host sets SWDIO, then SWCLK low and
 * high (the target samples on the rising edge); a read samples SWDIO while SWCLK is low. About 1 MHz (SWD_PICO_HALF_NS
 * each half): slow edges and a long FFC are fine, and an install takes a few seconds.
 *
 * swd_pico_begin takes the pins (SWCLK an output high, SWDIO an output high), swd_pico_end lets them go (inputs, no
 * pulls: as the board leaves them). Only while the port's 5 V is there: the caller checks.
 */
#include <stdbool.h>
#include "swd_wire.h"

#define SWD_PICO_HALF_NS 450u

typedef struct {
    unsigned swdio, swclk;
} swd_pico_t;

// io's ctx is p (which must outlive the session).
void swd_pico_begin(swd_pico_t *p, swd_io_t *io, unsigned swdio, unsigned swclk);
void swd_pico_end(swd_pico_t *p);
