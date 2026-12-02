// swd_io_t on a Pico's GPIOs: see swd_pico.h.
#include "swd_pico.h"

#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "hardware/sync.h"
#include "pico/platform.h"

static uint32_t s_half_cycles = 64;   // swd_pico_begin: SWD_PICO_HALF_NS at clk_sys

static inline void half(void) { busy_wait_at_least_cycles(s_half_cycles); }

static void io_out(void *ctx, uint32_t v, int n) {
    const swd_pico_t *p = ctx;
    for (int i = 0; i < n; i++, v >>= 1) {
        gpio_put(p->swdio, v & 1u);
        gpio_put(p->swclk, 0);
        half();
        gpio_put(p->swclk, 1);
        half();
    }
}

static uint32_t io_in(void *ctx, int n) {
    const swd_pico_t *p = ctx;
    uint32_t v = 0;
    for (int i = 0; i < n; i++) {
        gpio_put(p->swclk, 0);
        half();
        v |= (uint32_t)gpio_get(p->swdio) << i;
        gpio_put(p->swclk, 1);
        half();
    }
    return v;
}

static void io_turn(void *ctx, bool host_after) {
    const swd_pico_t *p = ctx;
    gpio_set_dir(p->swdio, GPIO_IN);   // released (the pull-up holds it)
    gpio_put(p->swclk, 0);
    half();
    gpio_put(p->swclk, 1);
    half();
    if (host_after) gpio_set_dir(p->swdio, GPIO_OUT);
}

void swd_pico_begin(swd_pico_t *p, swd_io_t *io, unsigned swdio, unsigned swclk) {
    p->swdio = swdio;
    p->swclk = swclk;
    s_half_cycles = (uint32_t)((uint64_t)clock_get_hz(clk_sys) * SWD_PICO_HALF_NS / 1000000000u) + 1u;
    gpio_init(swclk);
    gpio_put(swclk, 1);
    gpio_set_dir(swclk, GPIO_OUT);
    gpio_init(swdio);
    gpio_pull_up(swdio);   // a released SWDIO reads 1 (the adapter pulls it up too)
    gpio_put(swdio, 1);
    gpio_set_dir(swdio, GPIO_OUT);
    io->out = io_out;
    io->in = io_in;
    io->turn = io_turn;
    io->ctx = p;
}

void swd_pico_end(swd_pico_t *p) {
    const unsigned pins[2] = {p->swdio, p->swclk};
    for (int i = 0; i < 2; i++) {
        gpio_init(pins[i]);
        gpio_disable_pulls(pins[i]);
    }
}
