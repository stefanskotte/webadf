/*
 * The floppy-firmware symbols the shared sources call (wifi-floppy/firmware/src), for a board that has no floppy:
 *   psram_active_slot()   config/token stores and fw_state refuse flash writes while a disk is mounted: never, here.
 *   bt_hw_mark()          fw_rom.c's boot trail (the floppy's POWMAN stage words, boot_trail_hw.c): this board keeps
 *                         none.
 * (fw_rom_request_reboot, portal_net.c's fatal setup failure, is fw_rom.c's own now: core1's fw_rom_service performs
 * it, as the floppy's core0 does.)
 */
#include <stdint.h>
#include "psram_image.h"
#include "boot_trail.h"

int psram_active_slot(void) { return SLOT_NONE; }

void bt_hw_mark(int core, int stage) {
    (void)core;
    (void)stage;
}
