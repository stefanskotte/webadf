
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
#include "flash_qe.h"
#include "hardware/psram.h"
#include "hardware/timer.h"
#include "hardware/xip_cache.h"
#include "hardware/structs/qmi.h"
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
    uint8_t s3tx[2] = {0x15, 0}, s3[2] = {0};
    flash_do_cmd(s3tx, s3, 2);
    printf("flash     SR3 %02x (bit 7, HOLD/RST: %s)\n", s3[1], (s3[1] & 0x80) ? "pin 7 is /RESET" : "pin 7 is /HOLD");
    bool qe = s2[1] & 0x02;
    flash_ok = rx[1] == 0xc8 && rx[2] == 0x40 && rx[3] == 0x18 && qe;
    printf("flash     JEDEC %02x %02x %02x (%s), SR1 %02x, SR2 %02x, QE %u%s\n",
           rx[1], rx[2], rx[3], (rx[1] == 0xc8 && rx[2] == 0x40 && rx[3] == 0x18) ? "GD25Q128 ok" : "EXPECTED c8 40 18",
           s1[1], s2[1], qe, qe ? "" : " (QUAD READS OFF)");
}

/*
 * Compares the code as the CPU sees it through the XIP cache with the flash itself (uncached window).
 * Any mismatch means a cache line holding code has been corrupted. Runs from RAM.
 */
extern char __flash_binary_end;
static uint32_t bad_cached[4], bad_raw[4];
static uint32_t __no_inline_not_in_flash_func(xip_cache_mismatches)(uint32_t *first) {
    const volatile uint32_t *cached = (const volatile uint32_t *)XIP_BASE;
    const volatile uint32_t *raw = (const volatile uint32_t *)XIP_NOCACHE_NOALLOC_BASE;
    uint32_t words = ((uintptr_t)&__flash_binary_end - XIP_BASE) / 4, bad = 0;
    for (uint32_t i = 0; i < words; i++) {
        uint32_t c = cached[i], w = raw[i];
        if (c != w) {
            if (bad < 4) { bad_cached[bad] = c; bad_raw[bad] = w; }
            if (!bad) *first = XIP_BASE + i * 4;
            bad++;
        }
    }
    return bad;
}

typedef struct {
    uint32_t errors, first_bad, cache_before, cache_after, cache_first, read_us, sum;
} psram_result_t;

/*
 * Writes an address-derived pattern over all of PSRAM, then its inverse, and reads both back.
 * Runs from RAM, so a corrupted XIP cache can't crash it, and afterwards checks whether the
 * PSRAM traffic corrupted any cached code (then invalidates the cache so the rest runs cleanly).
 */
static void __no_inline_not_in_flash_func(psram_test_ram)(size_t size, psram_result_t *r) {
    volatile uint32_t *ps = PSRAM_UNCACHED;
    size_t words = size / 4;
    uint32_t first = 0;
    r->cache_before = xip_cache_mismatches(&first);
    for (int pass = 0; pass < 2; pass++) {
        uint32_t inv = pass ? 0xffffffffu : 0;
        for (size_t i = 0; i < words; i++)
            ps[i] = ((uint32_t)i * 0x9e3779b1u) ^ inv;
        for (size_t i = 0; i < words; i++) {
            if (ps[i] != (((uint32_t)i * 0x9e3779b1u) ^ inv)) {
                if (!r->errors) r->first_bad = i * 4;
                r->errors++;
            }
        }
    }
    uint32_t t0 = timer_hw->timerawl, sum = 0;
    for (size_t i = 0; i < (1u << 20) / 4; i++) sum += ps[i];
    r->read_us = timer_hw->timerawl - t0;
    r->sum = sum;
    r->cache_after = xip_cache_mismatches(&r->cache_first);
    xip_cache_invalidate_all();
}


/*
 * Which PSRAM traffic makes the next flash reads come back wrong? For each scenario: read 8 flash
 * words (uncached) as a baseline, do the PSRAM traffic, then read the same 8 words again and report
 * which differ. Runs from RAM.
 */
static uint32_t __no_inline_not_in_flash_func(qmi_scenario)(int sc) {
    const volatile uint32_t *raw = (const volatile uint32_t *)(XIP_NOCACHE_NOALLOC_BASE + 0x1000);
    volatile uint32_t *ps = PSRAM_UNCACHED;
    uint32_t base[8], mask = 0;
    for (int i = 0; i < 8; i++) base[i] = raw[i * 64];
    uint32_t n = sc == 0 ? 1 : sc == 1 ? 1 : sc == 2 ? 100000 : 100000;
    uint32_t sink = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (sc == 0 || sc == 2) ps[i & 0xfffff] = i; else sink += ps[i & 0xfffff];
    }
    for (int i = 0; i < 8; i++) if (raw[i * 64] != base[i]) mask |= 1u << i;
    (void)sink;
    return mask;
}

static void check_qmi(void) {
    static const char *const names[] = {"1 write", "1 read", "100k writes", "100k reads"};
    for (int sc = 0; sc < 4; sc++) {
        uint32_t m = qmi_scenario(sc);
        printf("qmi       after %-11s next 8 flash reads: %s (mask %02lx)\n", names[sc], m ? "WRONG" : "ok",
               (unsigned long)m);
    }
    xip_cache_invalidate_all();
}

static void check_psram(void) {
    size_t size = psram_get_size();
    if (size == 0) {
        psram_ok = false;
        printf("psram     NOT DETECTED\n");
        return;
    }
#ifdef PSRAM_TEST_HZ
    int rc = psram_configure_params(PSRAM_TEST_HZ, PICO_DEFAULT_PSRAM_MAX_SELECT, PICO_DEFAULT_PSRAM_MIN_DESELECT);
    printf("psram     clock limited to %u Hz (rc %d), M1 timing %08lx\n", (unsigned)PSRAM_TEST_HZ, rc,
           (unsigned long)qmi_hw->m[1].timing);
#endif
    psram_result_t r = {0};
    psram_test_ram(size, &r);
    psram_ok = r.errors == 0 && r.cache_after == 0;
    printf("psram     %u KB, %s", (unsigned)(size / 1024), r.errors ? "FAILED" : "ok");
    if (r.errors) printf(" (%lu bad words, first at 0x%06lx)", (unsigned long)r.errors, (unsigned long)r.first_bad);
    printf(", uncached read %lu KB/s (checksum %08lx)\n",
           (unsigned long)(1024ull * 1000000ull / (r.read_us ? r.read_us : 1)), (unsigned long)r.sum);
    printf("xip cache %lu bad code words before the PSRAM test, %lu after", (unsigned long)r.cache_before,
           (unsigned long)r.cache_after);
    if (r.cache_after) {
        printf(" (first at 0x%08lx) CACHE CORRUPTED BY PSRAM TRAFFIC", (unsigned long)r.cache_first);
        for (int i = 0; i < 4 && i < (int)r.cache_after; i++)
            printf("\n          cached %08lx, flash %08lx", (unsigned long)bad_cached[i], (unsigned long)bad_raw[i]);
    }
    printf("\n");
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

    if (flash_ensure_qe()) printf("flash     QE was 0: set it in SR2 (non-volatile)\n");
    check_qmi();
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
