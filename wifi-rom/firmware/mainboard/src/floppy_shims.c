/*
 * The two floppy-firmware symbols the shared networking sources call (wifi-floppy/firmware/src), for a board
 * that has no floppy:
 *   psram_active_slot()      config/token stores refuse flash writes while a disk is mounted: never, here.
 *   fw_rom_request_reboot()  portal_net.c's fatal setup failure: the floppy defers it to core0's fw_rom_service;
 *                            here a watchdog reboot (the log is drained by then or lost either way).
 */
#include <stdint.h>
#include "hardware/watchdog.h"
#include "pico/platform.h"
#include "psram_image.h"
#include "fw_rom.h"

int psram_active_slot(void) { return SLOT_NONE; }

void fw_rom_request_reboot(uint32_t flash_update_off) {
    (void)flash_update_off;
    watchdog_reboot(0, 0, 100);
    for (;;) tight_loop_contents();
}
