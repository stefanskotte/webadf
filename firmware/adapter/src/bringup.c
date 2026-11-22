/*
 * wifirom ROM adapter: bring-up checks.
 *
 * Prints a report over RTT every few seconds (read it with tools/rtt.sh):
 *   - chip revision and unique ID
 *   - clk_sys and the crystal's measured frequency (Y1 should read 12000 kHz)
 *   - the flash's JEDEC ID and status registers (GD25Q128E: C8 40 18, QE = 1)
 *   - an 8 MB PSRAM test (U4, APS6404L) and its uncached read speed
 *   - every ROM socket pin's level, and how often it toggled in 100 ms
 *
 * Safe in an Amiga: every socket pin is an input with no pulls, so the adapter drives nothing.
 * (The Amiga will not boot with it fitted, because nothing answers ROM reads.)
 *
 * LED (GP45): a slow blink means all checks passed, a fast blink means one failed.
 */
#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "pico/unique_id.h"
#include "hardware/clocks.h"
#include "hardware/flash.h"
#include "hardware/psram.h"
#include "hardware/structs/sio.h"

#define PSRAM_UNCACHED ((volatile uint32_t *)(XIP_NOCACHE_NOALLOC_BASE + 0x01000000u))  // XIP_CS1, uncached

static const char *const pin_names[WIFIROM_SOCKET_PIN_COUNT] = {
    "D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7",
    "D8", "D9", "D10", "D11", "D12", "D13", "D14", "D15",
    "/OE", "/CE",
    "A0", "A1", "A2", "A3", "A4", "A5", "A6", "A7", "A8",
    "A9", "A10", "A11", "A12", "A13", "A14", "A15", "A16", "A17",
    "/BYTE", "A18", "A19",
};

static bool flash_ok, psram_ok, xosc_ok;

static inline uint64_t read_socket(void) {
    return (uint64_t)sio_hw->gpio_in | ((uint64_t)sio_hw->gpio_hi_in << 32);
}

static void check_chip(void) {
    char id[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
    pico_get_unique_board_id_string(id, sizeof id);
    printf("chip      RP2350 rev A%u, unique id %s\n", rp2350_chip_version(), id);
}

static void check_clocks(void) {
    uint32_t xosc_khz = frequency_count_khz(CLOCKS_FC0_SRC_VALUE_XOSC_CLKSRC);
    uint32_t sys_khz = frequency_count_khz(CLOCKS_FC0_SRC_VALUE_CLK_SYS);
    xosc_ok = xosc_khz > 11950 && xosc_khz < 12050;
    printf("clocks    xosc %lu kHz (%s), clk_sys %lu kHz\n",
           (unsigned long)xosc_khz, xosc_ok ? "ok" : "EXPECTED 12000", (unsigned long)sys_khz);
}

static void check_flash(void) {
    uint8_t tx[4] = {0x9f, 0, 0, 0}, rx[4] = {0};
    flash_do_cmd(tx, rx, 4);
    uint8_t s1tx[2] = {0x05, 0}, s1[2] = {0};
    uint8_t s2tx[2] = {0x35, 0}, s2[2] = {0};
    flash_do_cmd(s1tx, s1, 2);
    flash_do_cmd(s2tx, s2, 2);
    bool qe = s2[1] & 0x02;
    flash_ok = rx[1] == 0xc8 && rx[2] == 0x40 && rx[3] == 0x18 && qe;
    printf("flash     JEDEC %02x %02x %02x (%s), SR1 %02x, SR2 %02x, QE %u%s\n",
           rx[1], rx[2], rx[3], (rx[1] == 0xc8 && rx[2] == 0x40 && rx[3] == 0x18) ? "GD25Q128 ok" : "EXPECTED c8 40 18",
           s1[1], s2[1], qe, qe ? "" : " (QUAD READS OFF)");
}

/* Writes an address-derived pattern over all 8 MB, then its inverse, and reads both back. */
static void check_psram(void) {
    size_t size = psram_get_size();
    if (size == 0) {
        psram_ok = false;
        printf("psram     NOT DETECTED\n");
        return;
    }
    size_t words = size / 4;
    uint32_t errors = 0, first_bad = 0;
    for (int pass = 0; pass < 2; pass++) {
        uint32_t inv = pass ? 0xffffffffu : 0;
        for (size_t i = 0; i < words; i++)
            PSRAM_UNCACHED[i] = ((uint32_t)i * 0x9e3779b1u) ^ inv;
        for (size_t i = 0; i < words; i++) {
            if (PSRAM_UNCACHED[i] != (((uint32_t)i * 0x9e3779b1u) ^ inv)) {
                if (!errors) first_bad = i * 4;
                errors++;
            }
        }
    }
    uint64_t t0 = time_us_64();
    uint32_t sum = 0;
    for (size_t i = 0; i < (1u << 20) / 4; i++) sum += PSRAM_UNCACHED[i];
    uint64_t us = time_us_64() - t0;
    psram_ok = errors == 0;
    printf("psram     %u KB, %s", (unsigned)(size / 1024), errors ? "FAILED" : "ok");
    if (errors) printf(" (%lu bad words, first at 0x%06lx)", (unsigned long)errors, (unsigned long)first_bad);
    printf(", uncached read %lu KB/s (checksum %08lx)\n",
           (unsigned long)(1024ull * 1000000ull / (us ? us : 1)), (unsigned long)sum);
}

/* Levels and toggle counts over 100 ms. In an Amiga that is running, A0-A17 and /OE should move. */
static void check_socket(void) {
    uint32_t toggles[WIFIROM_SOCKET_PIN_COUNT] = {0};
    uint64_t mask = (1ull << WIFIROM_SOCKET_PIN_COUNT) - 1;
    uint64_t prev = read_socket() & mask, now = prev;
    absolute_time_t end = make_timeout_time_ms(100);
    while (!time_reached(end)) {
        now = read_socket() & mask;
        uint64_t diff = now ^ prev;
        while (diff) {
            int b = __builtin_ctzll(diff);
            toggles[b]++;
            diff &= diff - 1;
        }
        prev = now;
    }
    printf("socket    level (toggles in 100 ms); unplugged pins float, so their levels mean nothing\n");
    for (int i = 0; i < WIFIROM_SOCKET_PIN_COUNT; i++) {
        printf("  %-5s %u (%5lu)%s", pin_names[i], (unsigned)((now >> i) & 1), (unsigned long)toggles[i],
               (i % 6 == 5 || i == WIFIROM_SOCKET_PIN_COUNT - 1) ? "\n" : "  ");
    }
}

int main(void) {
    stdio_init_all();

    gpio_init(PICO_DEFAULT_LED_PIN);
    gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT);
    gpio_put(PICO_DEFAULT_LED_PIN, 1);  // off

    // Socket pins: inputs, no pulls, so nothing is driven or loaded.
    for (uint p = 0; p < WIFIROM_SOCKET_PIN_COUNT; p++) {
        gpio_init(p);
        gpio_disable_pulls(p);
    }
    // Link pins: inputs too, for now. A small pull-down on READY so the main board reads "not ready".
    for (uint p = WIFIROM_LINK_MOSI_PIN; p <= WIFIROM_LINK_READY_PIN; p++) {
        gpio_init(p);
        gpio_disable_pulls(p);
    }
    gpio_pull_down(WIFIROM_LINK_READY_PIN);

    check_psram();  // once: it overwrites all of PSRAM

    for (uint32_t n = 0;; n++) {
        printf("\n=== wifirom adapter bring-up, report %lu, up %llu s ===\n",
               (unsigned long)n, (unsigned long long)(time_us_64() / 1000000));
        check_chip();
        check_clocks();
        check_flash();
        printf("psram     %s (tested once at boot)\n", psram_ok ? "ok" : "FAILED");
        check_socket();
        bool all_ok = flash_ok && psram_ok && xosc_ok;
        printf("result    %s\n", all_ok ? "ALL OK" : "CHECK FAILURES ABOVE");

        // About 5 s of LED: 1 Hz if all is well, 8 Hz if not.
        uint half_ms = all_ok ? 500 : 62;
        for (uint t = 0; t < 5000; t += 2 * half_ms) {
            gpio_put(PICO_DEFAULT_LED_PIN, 0);
            sleep_ms(half_ms);
            gpio_put(PICO_DEFAULT_LED_PIN, 1);
            sleep_ms(half_ms);
        }
    }
}
