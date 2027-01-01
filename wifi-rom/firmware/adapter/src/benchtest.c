/*
 * wifirom ROM adapter: bench loopback test of the ROM serving path.
 *
 *   !!! BENCH ONLY. NEVER FLASH THIS TO AN ADAPTER THAT IS IN AN AMIGA, OR WILL BE PUT IN ONE. !!!
 *   It DRIVES the socket's /OE and A0-A17 pins itself, which would fight the Amiga's CPU.
 *   The socket must be empty (bench supply on pins 22/12 only). Reflash romserve afterwards.
 *
 * The CPU plays the Amiga: it puts an address on A0-A17 (GP18-35), pulls /OE (GP16) low, and times
 * how long the PIO + DMA path takes to put the right word on D0-D15. Because the pins are both driven
 * and read on the same chip, this exercises the real pads, PIOs and DMA, as in a machine.
 *
 * benchtest_rev5 (BENCH_REV5) plays an A500 rev 3/5 instead: A17 goes out on GP36 (/BYTE, pin 31 of a 40-pin socket)
 * and GP35 is left alone, so every read of the upper half goes through rom_bus.pio's a17_copy.
 *
 * Uses the image in the flash slot if there is one, otherwise a known pattern.
 * Results over RTT; LED slow blink = all reads correct, fast blink = errors.
 */
#include <stdio.h>
#include "flash_qe.h"
#include "hardware/clocks.h"
#include "hardware/sync.h"
#include "hardware/structs/sio.h"
#include "hardware/structs/systick.h"
#include "pico/stdlib.h"
#include "rom_bus.h"
#include "rom_store.h"

#ifndef ROMSERVE_SYS_KHZ
#define ROMSERVE_SYS_KHZ 200000
#endif

#define A_MASK_LO (0x3fffu << 18)  // A0-A13 on GP18-31
#ifdef BENCH_REV5
#define A_MASK_HI 0x17u            // A14-A16 on GP32-34, A17 on GP36
#define A_HI(idx) (((idx) >> 14 & 7) | ((idx) >> 17 & 1) << 4)
#else
#define A_MASK_HI 0xfu             // A14-A17 on GP32-35
#define A_HI(idx) ((idx) >> 14 & 0xf)
#endif
#define TIMEOUT_SPINS 5000

static inline uint32_t systick_now(void) { return systick_hw->cvr; }

static inline void put_address(uint32_t idx) {
    sio_hw->gpio_out = (sio_hw->gpio_out & ~A_MASK_LO) | ((idx & 0x3fff) << 18);
    sio_hw->gpio_hi_out = (sio_hw->gpio_hi_out & ~A_MASK_HI) | A_HI(idx);
}

static inline uint16_t data_pins(void) { return (uint16_t)sio_hw->gpio_in; }

typedef struct {
    uint32_t errors, timeouts, not_released, timed, lat_min, lat_max, first_err_idx, hist[6];
    uint16_t first_err_got, first_err_want;
    uint64_t lat_sum;
} pass_result_t;

// One pass over every address. Runs from RAM with interrupts off, so neither an XIP cache miss nor an
// interrupt on this core can stretch a measurement: what's timed is the PIO + DMA path only.
static void __no_inline_not_in_flash_func(run_pass)(pass_result_t *pr, uint32_t mhz) {
    uint32_t errors = 0, timeouts = 0, not_released = 0, timed = 0;
    uint32_t lat_min = ~0u, lat_max = 0, first_err_idx = 0, hist[6] = {0};
    uint16_t first_err_got = 0, first_err_want = 0;
    uint64_t lat_sum = 0;
    uint32_t irq = save_and_disable_interrupts();

    for (uint32_t idx = 0; idx < ROM_TABLE_BYTES / 2; idx++) {
        uint16_t want = ROM_TABLE[idx];
        put_address(idx);
        for (volatile int d = 0; d < 4; d++) {}  // address setup before /OE, as on the 68k bus

        uint32_t t0 = systick_now();
        sio_hw->gpio_clr = 1u << WIFIROM_NOE_PIN;
        uint32_t spins = 0;
        uint16_t got = data_pins();
        while (got != want && ++spins < TIMEOUT_SPINS) got = data_pins();
        uint32_t t1 = systick_now();
        for (volatile int d = 0; d < 8; d++) {}  // hold /OE a little, then check the word is still right
        uint16_t held = data_pins();
        sio_hw->gpio_set = 1u << WIFIROM_NOE_PIN;

        if (spins >= TIMEOUT_SPINS || held != want) {
            if (!errors) { first_err_idx = idx; first_err_got = spins >= TIMEOUT_SPINS ? got : held; first_err_want = want; }
            errors++;
            if (spins >= TIMEOUT_SPINS) timeouts++;
        } else if (want != 0xffff) {  // 0xffff matches a released bus immediately: can't time it
            uint32_t cyc = (t0 - t1) & 0x00ffffff;
            lat_sum += cyc;
            timed++;
            if (cyc < lat_min) lat_min = cyc;
            if (cyc > lat_max) lat_max = cyc;
            uint32_t ns = cyc * 1000 / mhz;
            hist[ns < 150 ? 0 : ns < 200 ? 1 : ns < 250 ? 2 : ns < 300 ? 3 : ns < 400 ? 4 : 5]++;
        }

        // The bus must be let go after /OE rises (pull-ups are weak, so allow a while).
        uint32_t r = 0;
        while (data_pins() != 0xffff && ++r < TIMEOUT_SPINS) {}
        if (r >= TIMEOUT_SPINS) not_released++;
    }

    restore_interrupts(irq);
    *pr = (pass_result_t){errors, timeouts, not_released, timed, lat_min, lat_max, first_err_idx,
                          {hist[0], hist[1], hist[2], hist[3], hist[4], hist[5]}, first_err_got, first_err_want, lat_sum};
}

int main(void) {
    rom_bus_set_clock_khz(ROMSERVE_SYS_KHZ);
    stdio_init_all();
    gpio_init(PICO_DEFAULT_LED_PIN);
    gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT);
    gpio_put(PICO_DEFAULT_LED_PIN, 1);

    flash_ensure_qe();
    rom_entry_t entries[4];
    int n = rom_store_scan(entries, 4), sel = rom_store_selected(entries, n);
    rom_image_t img;
    rom_image_load(&img, sel >= 0 ? &entries[sel] : NULL);
    bool use_image = img.status == ROM_OK;
    if (!use_image) rom_table_fill_pattern();
    rom_bus_start();

    // Now take over /OE and A0-A17 as outputs (the bus PIOs still read them as inputs).
    gpio_put(WIFIROM_NOE_PIN, 1);
    gpio_set_dir(WIFIROM_NOE_PIN, GPIO_OUT);
    for (uint p = WIFIROM_A_BASE_PIN; p < WIFIROM_A_BASE_PIN + 18; p++) {
#ifdef BENCH_REV5
        uint q = p == WIFIROM_A_BASE_PIN + 17 ? WIFIROM_NBYTE_PIN : p;
#else
        uint q = p;
#endif
        gpio_init(q);   // (GP35 back from a17_copy's PIO)
        gpio_put(q, 0);
        gpio_set_dir(q, GPIO_OUT);
    }
#ifndef BENCH_REV5
    gpio_pull_up(WIFIROM_NBYTE_PIN);   // as +5 V there on a later board: a17_copy must never start
#endif
    // Pull-ups on D0-D15, so a released bus reads 0xffff.
    for (uint p = WIFIROM_D_BASE_PIN; p < WIFIROM_D_BASE_PIN + 16; p++) gpio_pull_up(p);

    systick_hw->rvr = 0x00ffffff;
    systick_hw->cvr = 0;
    systick_hw->csr = 0x5;  // enable, processor clock

    uint32_t mhz = clock_get_hz(clk_sys) / 1000000;
    for (uint32_t pass = 0;; pass++) {
        pass_result_t pr;
        uint32_t reads0 = rom_bus_reads(), late0 = rom_bus_late();
        run_pass(&pr, mhz);
        uint32_t errors = pr.errors, timeouts = pr.timeouts, not_released = pr.not_released, timed = pr.timed;
        uint32_t lat_min = pr.lat_min, lat_max = pr.lat_max, first_err_idx = pr.first_err_idx;
        uint16_t first_err_got = pr.first_err_got, first_err_want = pr.first_err_want;
        uint64_t lat_sum = pr.lat_sum;
        uint32_t *hist = pr.hist;
        uint32_t reads = rom_bus_reads() - reads0, late = rom_bus_late() - late0;
        bool ok = errors == 0 && not_released == 0;
        printf("\n=== wifirom BENCH LOOPBACK (drives the socket: never in an Amiga), pass %lu ===\n",
               (unsigned long)pass);
        printf("table     %s\n", use_image ? "image from the flash slot" : "test pattern (no valid image in the slot)");
        if (use_image) printf("image     %lu KB, crc32 %08lx\n", (unsigned long)(img.size / 1024), (unsigned long)img.crc32);
        printf("clk_sys   %lu MHz\n", (unsigned long)mhz);
        printf("reads     %lu addresses, PIO counted %lu /OE pulses, %lu late\n",
               (unsigned long)(ROM_TABLE_BYTES / 2), (unsigned long)reads, (unsigned long)late);
        printf("errors    %lu (%lu timeouts), bus not released %lu\n", (unsigned long)errors,
               (unsigned long)timeouts, (unsigned long)not_released);
        if (errors)
            printf("first     word 0x%05lx: got %04x, want %04x\n", (unsigned long)first_err_idx, first_err_got,
                   first_err_want);
        if (timed)
            printf("latency   /OE low -> data valid: min %lu ns, avg %lu ns, max %lu ns (%lu timed)\n",
                   (unsigned long)(lat_min * 1000 / mhz), (unsigned long)(lat_sum * 1000 / timed / mhz),
                   (unsigned long)(lat_max * 1000 / mhz), (unsigned long)timed);
        if (timed)
            printf("histogram <150 ns %lu, <200 %lu, <250 %lu, <300 %lu, <400 %lu, >=400 %lu\n",
                   (unsigned long)hist[0], (unsigned long)hist[1], (unsigned long)hist[2], (unsigned long)hist[3],
                   (unsigned long)hist[4], (unsigned long)hist[5]);
        printf("sync      input synchronisers %s on /OE and A0-A17\n", ROM_BUS_SYNC_BYPASS ? "BYPASSED" : "on");
#ifdef BENCH_REV5
        printf("socket    A500 rev 3/5 played (A17 on GP36): %s\n", rom_bus_rev5() ? "found" : "NOT FOUND");
        ok = ok && rom_bus_rev5();
#else
        printf("socket    standard: %s\n", rom_bus_rev5() ? "TAKEN FOR A REV 3/5" : "ok");
        ok = ok && !rom_bus_rev5();
#endif
        printf("result    %s\n", ok ? "ALL OK" : "FAILED");

        uint half_ms = ok ? 500 : 62;
        for (uint t = 0; t < 2000; t += 2 * half_ms) {
            gpio_put(PICO_DEFAULT_LED_PIN, 0);
            sleep_ms(half_ms);
            gpio_put(PICO_DEFAULT_LED_PIN, 1);
            sleep_ms(half_ms);
        }
    }
}
