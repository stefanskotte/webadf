/*
 * wifirom ROM adapter: serve a Kickstart image on the ROM socket.
 *
 * At power-on: make sure the flash's QE bit is set, copy the selected image from flash into SRAM
 * (checking its CRC), then hand the bus to PIO + DMA (see rom_bus.pio). The CPU only reports status
 * over RTT and blinks the LED. It never waits for the main board, so an adapter boots on its own
 * (issue #1).
 *
 * If the store holds no valid image, nothing on the socket is ever driven: the LED double-blinks and the
 * Amiga simply won't boot, as with an empty socket.
 *
 * Several images can be stored (rom_store.h). Holding Ctrl+Amiga+Amiga for 2-10 s steps to the next one,
 * with a banner on screen saying which (romswitch.h). The image being served never changes while the
 * Amiga runs: only while it is held in reset.
 *
 * LED (led.c): slow breath = serving; quick pulse = switch banner armed; double blink = no valid image,
 * not driving.
 */
#include <stdio.h>
#include "flash_qe.h"
#include "hardware/clocks.h"
#include "hardware/resets.h"
#include "hardware/structs/timer.h"
#include "hardware/regs/addressmap.h"
#include "pico/stdlib.h"
#include "rom_bus.h"
#include "romswitch.h"
#include "led.h"
#include "link.h"

#ifndef ROMSERVE_SYS_KHZ
#define ROMSERVE_SYS_KHZ 200000  // 150 ns /OE-to-data with the sync bypass (benchtest); faster buys nothing
#endif

// While the banner or the boot menu is followed in romswitch_poll's tight loop (once a millisecond): keep the LED
// pulsing, and answer the main board, so its calls don't time out meanwhile (link.c: BUSY for anything that would
// change the store or the table; HELLO reports the phase).
void romswitch_busy_ms(const romswitch_t *s) {
    led_update(romswitch_banner_up(s) ? LED_BANNER : LED_SERVING, time_us_32() / 1000);
    link_poll();
}

int main(void) {
    rom_bus_set_clock_khz(ROMSERVE_SYS_KHZ);
    // Keep the timers running while a debugger has a core halted (e.g. while openocd writes an image
    // to flash with the Amiga running): otherwise every sleep here would stop until both cores run.
    timer0_hw->dbgpause = 0;
    timer1_hw->dbgpause = 0;
    stdio_init_all();

    led_init();

    bool qe_set = flash_ensure_qe();
    // The switch state lives in the USB controller's 4 KB RAM: this firmware has no USB, and the
    // scratch SRAM holding everything else is full (main SRAM is the ROM table).
    unreset_block_wait(RESETS_RESET_USBCTRL_BITS);
    romswitch_t *swp = (romswitch_t *)USBCTRL_DPRAM_BASE;
    _Static_assert(sizeof(romswitch_t) <= 4096, "romswitch_t must fit the USB RAM");
#define sw (*swp)
    // The link's buffers follow it in the same RAM.
    link_buf_t *linkb = (link_buf_t *)(USBCTRL_DPRAM_BASE + ((sizeof(romswitch_t) + 15) & ~15u));
    _Static_assert(((sizeof(romswitch_t) + 15) & ~15u) + sizeof(link_buf_t) <= 4096, "switch state + link must fit the USB RAM");
    bool serving = romswitch_init(&sw) && romswitch_load(&sw, sw.current);
    if (serving) romswitch_power_on(&sw);   // the start-up check watches for the Amiga's first vector fetch
    if (serving) rom_bus_start();
    uint32_t ready_ms = to_ms_since_boot(get_absolute_time());
    link_init(linkb, &sw);   // works without an image too: that is how a first image can arrive
    link_log_init();         // printf goes over the link as well as RTT
    // A compaction step cut short by a power loss is closed now (the bus already serves from SRAM; no image moves),
    // so the store is settled whether or not an upload ever comes (swd.sh won't change an unsettled one).
    if (rom_store_compacting()) printf("store     closing a compaction step cut short: %s\n", rom_store_settle() ? "done" : "FAILED");

    uint32_t report_at = time_us_32() - 2000000u, scan_at = time_us_32();
    for (;;) {
        uint32_t now = time_us_32();
        link_poll();
        if (serving) romswitch_poll(&sw);
        else if (now - scan_at >= 1000000u && (scan_at = now, romswitch_init(&sw)) && romswitch_load(&sw, sw.current)) {
            // An image has been written to a blank adapter: serve it. The Amiga, if on, has been stuck with
            // an empty socket, so this can't disturb it; it boots at its next reset.
            rom_bus_start();
            serving = true;
            ready_ms = to_ms_since_boot(get_absolute_time());
        }
        led_update(!serving ? LED_NO_IMAGE : romswitch_banner_up(&sw) ? LED_BANNER : LED_SERVING, now / 1000);
        sleep_us(500);
        if (now - report_at < 2000000u) continue;
        report_at = now;
        link_log_quiet(true);
        printf("\n=== wifirom romserve, up %lu s, clk_sys %lu kHz ===\n",
               (unsigned long)(time_us_64() / 1000000), (unsigned long)(clock_get_hz(clk_sys) / 1000));
        if (qe_set) printf("flash     QE was 0 and has been set\n");
        printf("role      %s\n", rom_role_name(rom_role()));
        int named = rom_store_order_len();
        printf("store     %d image%s, %d servable, in menu order", sw.count, sw.count == 1 ? "" : "s", romswitch_servable_count(&sw));
        if (named) printf(" (%d named, the rest in store order)\n", named);
        else printf(" (store order: none arranged)\n");
        for (int i = 0; i < sw.count; i++) {
            const rom_entry_t *e = &sw.entries[i];
            const char *name = e->kick ? rom_kickstart_name(e->ver, e->rev) : NULL;
            printf("  %c %2d  @%07lx %4lu KB crc32 %08lx  %s", i == sw.current ? '>' : (i == sw.pending ? '+' : ' '), i,
                   (unsigned long)e->offset, (unsigned long)(e->size / 1024), (unsigned long)e->crc32,
                   name ? name : (e->kick ? "Kickstart" : "?"));
            if (e->kick) printf(" (%u.%u)", e->ver, e->rev);
            printf("%s\n", rom_entry_servable(e) ? "" : "  [wrong size for this role]");
        }
        if (serving) {
            printf("serving   entry %d (crc32 %08lx) since %lu ms after power-on\n", sw.current,
                   (unsigned long)sw.serving_crc, (unsigned long)ready_ms);
            printf("bus       %lu reads, %lu late, last word 0x%05lx\n", (unsigned long)rom_bus_reads(),
                   (unsigned long)rom_bus_late(), (unsigned long)rom_bus_last_word_index());
            printf("link      %lu frames, %lu errors\n", (unsigned long)linkb->frames, (unsigned long)linkb->errors);
            printf("switch    %lu switched, %lu cancelled, %lu aborted, %lu half swaps\n",
                   (unsigned long)sw.switches, (unsigned long)sw.cancels, (unsigned long)sw.aborts,
                   (unsigned long)sw.role_flips);
        } else {
            printf("bus       NOT DRIVEN (write an image with: firmware/tools/swd.sh rom <kickstart.rom>)\n");
        }
        link_log_quiet(false);
    }
}
