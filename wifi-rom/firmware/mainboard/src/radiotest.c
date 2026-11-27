// Bench test: the radio brought up on core1 (as the main board's firmware does), core0 printing.
#include <stdio.h>
#include "pico/cyw43_arch.h"
#include "pico/flash.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"

static volatile int step;
static int scan_cb(void *env, const cyw43_ev_scan_result_t *r) { return 0; }

static void core1(void) {
#ifdef RT_FLASH_SAFE
    flash_safe_execute_core_init();
#endif
    step = 1;
    int r = cyw43_arch_init();
    step = r ? -1 : 2;
    cyw43_arch_enable_sta_mode();
    step = 3;
    cyw43_wifi_scan_options_t o = {0};
    cyw43_wifi_scan(&cyw43_state, &o, NULL, scan_cb);
    step = 4;
    for (;;) tight_loop_contents();
}
static __attribute__((aligned(32))) uint32_t stack1[4096];

int main(void) {
    stdio_init_all();
    for (int i = 0; i < 50 && !stdio_usb_connected(); i++) sleep_ms(100);
    sleep_ms(1000);
#ifdef RT_FLASH_SAFE
    flash_safe_execute_core_init();
#endif
#ifdef RT_OWN_STACK
    multicore_launch_core1_with_stack(core1, stack1, sizeof stack1);
#else
    multicore_launch_core1(core1);
#endif
    while (true) { sleep_ms(1000); printf("radiotest: core1 step %d\n", step); }
}
