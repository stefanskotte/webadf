/*
 * wifirom ROM adapter: serve a Kickstart image on the ROM socket.
 *
 * At power-on: make sure the flash's QE bit is set, copy the image from the flash slot into SRAM
 * (checking its CRC), then hand the bus to PIO + DMA (see rom_bus.pio). The CPU only reports status
 * over RTT and blinks the LED. It never waits for the main board, so an adapter boots on its own
 * (issue #1).
 *
 * If the slot holds no valid image, nothing on the socket is ever driven: the LED blinks fast and the
 * Amiga simply won't boot, as with an empty socket.
 *
 * LED: slow blink (1 Hz) = serving; fast blink (8 Hz) = no valid image, not driving.
 */
#include <stdio.h>
#include "flash_qe.h"
#include "hardware/clocks.h"
#include "pico/stdlib.h"
#include "rom_bus.h"

#ifndef ROMSERVE_SYS_KHZ
#define ROMSERVE_SYS_KHZ 200000  // 150 ns /OE-to-data with the sync bypass (benchtest); faster buys nothing
#endif

int main(void) {
    rom_bus_set_clock_khz(ROMSERVE_SYS_KHZ);
    stdio_init_all();

    gpio_init(PICO_DEFAULT_LED_PIN);
    gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT);
    gpio_put(PICO_DEFAULT_LED_PIN, 1);  // off (active low)

    // Link to the main board: not used yet. Inputs, READY held low ("not ready").
    for (uint p = WIFIROM_LINK_MOSI_PIN; p <= WIFIROM_LINK_READY_PIN; p++) {
        gpio_init(p);
        gpio_disable_pulls(p);
    }
    gpio_pull_down(WIFIROM_LINK_READY_PIN);

    bool qe_set = flash_ensure_qe();
    rom_image_t img;
    rom_image_load(&img);
    bool serving = img.status == ROM_OK;
    if (serving) rom_bus_start();
    uint32_t ready_ms = to_ms_since_boot(get_absolute_time());

    for (uint32_t n = 0;; n++) {
        if (n % 4 == 0) {
            printf("\n=== wifirom romserve, up %lu s, clk_sys %lu kHz ===\n",
                   (unsigned long)(time_us_64() / 1000000), (unsigned long)(clock_get_hz(clk_sys) / 1000));
            if (qe_set) printf("flash     QE was 0 and has been set\n");
            printf("image     %s", rom_status_str(img.status));
            if (img.status == ROM_OK || img.status == ROM_BAD_CRC)
                printf(", %lu KB, crc32 %08lx, loaded in %lu ms", (unsigned long)(img.size / 1024),
                       (unsigned long)img.crc32, (unsigned long)(img.load_us / 1000));
            printf("\n");
            if (serving) {
                printf("first     %04x %04x %04x %04x\n", img.first[0], img.first[1], img.first[2], img.first[3]);
                printf("serving   since %lu ms after power-on\n", (unsigned long)ready_ms);
                printf("bus       %lu reads, %lu late, last word 0x%05lx\n", (unsigned long)rom_bus_reads(),
                       (unsigned long)rom_bus_late(), (unsigned long)rom_bus_last_word_index());
            } else {
                printf("bus       NOT DRIVEN (write an image with: firmware/tools/swd.sh rom <kickstart.rom>)\n");
            }
        }
        // 0.5 s of LED per iteration, a report every 2 s
        uint half_ms = serving ? 250 : 62;
        for (uint t = 0; t < 500; t += 2 * half_ms) {
            gpio_put(PICO_DEFAULT_LED_PIN, 0);
            sleep_ms(half_ms);
            gpio_put(PICO_DEFAULT_LED_PIN, 1);
            sleep_ms(half_ms);
        }
    }
}
