/*
 * wifirom: debugprobe's CDC port bridged to the adapter link (SPI over the FFC) instead of a UART.
 * build.sh copies this over debugprobe's src/cdc_uart.c, so main.c is unchanged: the probe keeps its
 * CMSIS-DAP (SWD + RTT) and gains the link on the same USB connection.
 *
 * Host -> bridge:  A5, len lo, len hi, frame[len]        one request frame for the adapter
 *                  A6, ms lo, ms hi                       hold the Amiga's /RESET low for ms (GP20, Q1),
 *                                                         answered 5A 0 0 0 when released
 * Bridge -> host:  5A, status, len lo, len hi, resp[len]  the adapter's response, as it sent it
 *   status: 0 ok, 1 no READY from the adapter (timeout), 2 adapter not powered (VSENSE low), 3 bad frame
 * Opening the port at 1200 baud reboots this Pico into BOOTSEL, so new firmware can be loaded with
 * picotool without pressing the button.
 *
 * The link (firmware/adapter/src/link.c): SPI mode 3 at 1 MHz, this side the master. Send the request
 * with nCS low; the adapter raises READY when its response is loaded; read it with nCS low (2 length
 * bytes, then that many); READY drops when the adapter has seen the read end.
 * Port A: SPI0 on GP4 (MISO), GP6 (SCK), GP7 (MOSI), nCS GP5 driven as a GPIO, READY GP3, VSENSE_A GP26.
 * Port B: SPI1 on GP12/14/15, nCS GP13, READY GP11, VSENSE_B GP27.
 * Every link pin stays an input (Hi-Z) until the port's 5 V is seen, as the main board requires.
 */
#include <pico/stdlib.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "tusb.h"
#include "hardware/adc.h"
#include "hardware/spi.h"
#include "pico/bootrom.h"
#include "probe_config.h"

#if WIFIROM_PORT == 0
#define LINK_SPI   spi0
#define PIN_MISO   4
#define PIN_NCS    5
#define PIN_SCK    6
#define PIN_MOSI   7
#define PIN_READY  3
#define VSENSE_ADC 0   // GP26
#else
#define LINK_SPI   spi1
#define PIN_MISO   12
#define PIN_NCS    13
#define PIN_SCK    14
#define PIN_MOSI   15
#define PIN_READY  11
#define VSENSE_ADC 1   // GP27
#endif

#define FRAME_MAX 1100

TaskHandle_t uart_taskhandle;
static uint8_t host[FRAME_MAX + 3];
static uint32_t host_len;
static uint8_t resp[FRAME_MAX + 4];
static bool link_on;

#define PIN_RESET_OUT 20   // high = Q1 pulls the Amiga's /RESET low
#define PIN_RESET_IN  21   // the Amiga's /RESET, through 10k

static void amiga_reset(uint32_t ms) {
    gpio_put(PIN_RESET_OUT, 1);
    vTaskDelay(pdMS_TO_TICKS(ms));
    gpio_put(PIN_RESET_OUT, 0);
    uint8_t r[4] = {0x5a, 0, 0, 0};
    tud_cdc_write(r, 4);
    tud_cdc_write_flush();
}

static bool adapter_powered(void) {
    adc_select_input(VSENSE_ADC);
    uint16_t v = adc_read();            // 12 bit, 3.3 V full scale; the port's 5 V is halved
    return v > 2482;                    // above 2.0 V on the pin, 4.0 V on the port
}

static void link_pins(bool on) {
    if (on == link_on) return;
    link_on = on;
    if (on) {
        spi_init(LINK_SPI, 1000000);
        spi_set_format(LINK_SPI, 8, SPI_CPOL_1, SPI_CPHA_1, SPI_MSB_FIRST);
        gpio_set_function(PIN_MISO, GPIO_FUNC_SPI);
        gpio_set_function(PIN_SCK, GPIO_FUNC_SPI);
        gpio_set_function(PIN_MOSI, GPIO_FUNC_SPI);
        gpio_init(PIN_NCS);
        gpio_put(PIN_NCS, 1);
        gpio_set_dir(PIN_NCS, GPIO_OUT);
    } else {
        spi_deinit(LINK_SPI);
        const uint pins[] = {PIN_MISO, PIN_SCK, PIN_MOSI, PIN_NCS};
        for (int i = 0; i < 4; i++) { gpio_init(pins[i]); gpio_disable_pulls(pins[i]); }
    }
}

static bool wait_ready(bool level, uint32_t ms) {
    uint32_t t0 = to_ms_since_boot(get_absolute_time());
    while (gpio_get(PIN_READY) != level) {
        if (to_ms_since_boot(get_absolute_time()) - t0 > ms) return false;
        vTaskDelay(1);
    }
    return true;
}

static void reply(uint8_t status, const uint8_t *d, uint32_t n) {
    uint8_t h[4] = {0x5a, status, (uint8_t)n, (uint8_t)(n >> 8)};
    uint32_t done = 0;
    const uint8_t *parts[2] = {h, d};
    uint32_t lens[2] = {4, n};
    for (int k = 0; k < 2; k++) {
        done = 0;
        while (done < lens[k]) {
            uint32_t w = tud_cdc_write(parts[k] + done, lens[k] - done);
            done += w;
            tud_cdc_write_flush();
            if (!w) vTaskDelay(1);
        }
    }
}

// One exchange: send frame, wait for READY, read the response, wait for READY to drop.
static void exchange(const uint8_t *frame, uint32_t n) {
    if (!adapter_powered()) { link_pins(false); reply(2, NULL, 0); return; }
    link_pins(true);
    if (!wait_ready(false, 200)) { reply(1, NULL, 0); return; }   // a previous response never read
    gpio_put(PIN_NCS, 0);
    spi_write_blocking(LINK_SPI, frame, n);
    gpio_put(PIN_NCS, 1);
    if (!wait_ready(true, 20000)) { reply(1, NULL, 0); return; }  // erases and CRCs can take a while
    gpio_put(PIN_NCS, 0);
    spi_read_blocking(LINK_SPI, 0, resp, 2);
    uint32_t len = resp[0] | resp[1] << 8;
    if (len > FRAME_MAX) len = FRAME_MAX;
    spi_read_blocking(LINK_SPI, 0, resp + 2, len);
    gpio_put(PIN_NCS, 1);
    wait_ready(false, 200);
    reply(0, resp, 2 + len);
}

void cdc_uart_init(void) {
    gpio_init(PIN_RESET_OUT);
    gpio_put(PIN_RESET_OUT, 0);
    gpio_set_dir(PIN_RESET_OUT, GPIO_OUT);
    gpio_init(PIN_RESET_IN);
    gpio_set_dir(PIN_RESET_IN, GPIO_IN);
    adc_init();
    adc_gpio_init(26 + VSENSE_ADC);
    gpio_init(PIN_READY);
    gpio_set_dir(PIN_READY, GPIO_IN);
    gpio_pull_down(PIN_READY);   // no adapter: not ready
    link_on = true;
    link_pins(false);
}

bool cdc_task(void) {
    if (!tud_cdc_connected()) { host_len = 0; return false; }
    while (tud_cdc_available() && host_len < sizeof host) {
        uint32_t n = tud_cdc_read(host + host_len, sizeof host - host_len);
        host_len += n;
        if (host_len && host[0] != 0xa5 && host[0] != 0xa6) { host_len = 0; reply(3, NULL, 0); }   // resync
    }
    if (host_len >= 3 && host[0] == 0xa6) {
        uint32_t ms = host[1] | host[2] << 8;
        memmove(host, host + 3, host_len - 3);
        host_len -= 3;
        amiga_reset(ms ? ms : 500);
        return true;
    }
    if (host_len >= 3) {
        uint32_t n = host[1] | host[2] << 8;
        if (n == 0 || n > FRAME_MAX) { host_len = 0; reply(3, NULL, 0); return true; }
        if (host_len >= 3 + n) {
            exchange(host + 3, n);
            memmove(host, host + 3 + n, host_len - 3 - n);
            host_len -= 3 + n;
            return true;
        }
    }
    return false;
}

void cdc_thread(void *ptr) {
    (void)ptr;
    while (1) {
        if (!cdc_task()) vTaskDelay(1);
    }
}

void tud_cdc_line_coding_cb(uint8_t itf, cdc_line_coding_t const *line_coding) {
    (void)itf;
    if (line_coding->bit_rate == 1200) reset_usb_boot(0, 0);   // "1200 baud touch": into BOOTSEL
}

void tud_cdc_line_state_cb(uint8_t itf, bool dtr, bool rts) { (void)itf; (void)dtr; (void)rts; }
void tud_cdc_send_break_cb(uint8_t itf, uint16_t wValue) { (void)itf; (void)wValue; }
