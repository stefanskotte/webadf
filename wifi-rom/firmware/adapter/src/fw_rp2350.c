// The boot ROM and watchdog under fw_slot.c, on the adapter (the host tests bring their own fw_hw_*).
#include <stdio.h>
#include "pico/stdlib.h"
#include "boot/bootrom_constants.h"
#include "boot/picoboot_constants.h"
#include "fw_slot.h"
#include "hardware/structs/powman.h"
#include "hardware/structs/psm.h"
#include "hardware/structs/watchdog.h"
#include "pico/bootrom.h"

// How this boot came (fw_slot.h FW_RESET_*): POWMAN's CHIP_RESET names the last reset's source; the watchdog's REASON is
// 0 only after a hardware reset (rom_reboot, FW_BOOT's and the switch's, and the trial's watchdog, which the boot ROM
// reverts by, all set it). A power-on: POR or brown-out, no RUN-pin reset (swd.sh's, the main board's), no watchdog
// reason, and the boot ROM's normal boot (a debugger's SYSRESETREQ warm reset or a flash-update boot is not).
static uint8_t reset_kind(const boot_info_t *bi) {
    uint32_t r = powman_hw->chip_reset;
    if (watchdog_hw->reason) return FW_RESET_WATCHDOG;
    if ((r & (POWMAN_CHIP_RESET_HAD_POR_BITS | POWMAN_CHIP_RESET_HAD_BOR_BITS)) && !(r & POWMAN_CHIP_RESET_HAD_RUN_LOW_BITS) &&
        (bi->boot_type & 0x7f) == BOOT_TYPE_NORMAL)
        return FW_RESET_POWER_ON;
    return FW_RESET_OTHER;
}

void fw_rp2350_init(fw_slot_t *f) {
    boot_info_t bi = {0};
    int partition = -1;
    bool pending = false;
    bool got = rom_get_boot_info(&bi);   // a quick boot ROM query: no flash access
    if (got) {
        partition = bi.partition;
        pending = (bi.tbyb_and_update_info & BOOT_TBYB_AND_UPDATE_FLAG_BUY_PENDING) != 0;
    }
    fw_slot_init(f, partition, pending);
    f->reset = got ? reset_kind(&bi) : FW_RESET_OTHER;
}

void fw_rp2350_report(const fw_slot_t *f) {
    boot_info_t bi = {0};
    rom_get_boot_info(&bi);
    static const char *const KIND[] = {"other", "power-on", "watchdog"};
    printf("fw        reset: CHIP_RESET 0x%08lx, WATCHDOG_REASON 0x%lx, boot_type 0x%02x: %s%s\n",
           (unsigned long)powman_hw->chip_reset, (unsigned long)watchdog_hw->reason, bi.boot_type,
           KIND[(f->reset & 0x7f) < 3 ? (f->reset & 0x7f) : 0],
           f->reset & FW_RESET_REFUSED ? "; the switch into the staged image was REFUSED by the boot ROM (an attempt used)" : "");
    if (f->slot == FW_SLOT_NONE) printf("fw        booted unpartitioned: no update over the link (swd.sh install)\n");
    else printf("fw        slot %c%s%s\n", "AB"[f->slot], f->trial ? ", ON TRIAL (buys at the first HELLO or after 60 s serving)" : "",
                f->stage == FW_STAGE_STAGED ? ", a new image staged in the other (taken at the next power-on)"
                : f->stage == FW_STAGE_REVERTED ? ", the image staged in the other did not keep itself (reverted)" : "");
}

// The watchdog by its registers, as the SDK's watchdog_enable/update/disable do, but without its static load value
// (4 bytes of .bss the adapter's RAM hasn't got): the load is always FW_WATCHDOG_MS. Paused while a debugger halts the
// cores: openocd halts the adapter for its flash work (swd.sh roms, rom, ...), which must not revert a trial. (The
// floppy runs its watchdog unpaused; it has no debugger attached in the field.)
#define WD_LOAD (FW_WATCHDOG_MS * 1000u)   // RP2350: one tick per us (no RP2040-E1 doubling)
_Static_assert(WD_LOAD <= WATCHDOG_LOAD_BITS, "the watchdog's load is 24 bits");
void fw_hw_watchdog_start(uint32_t ms) {
    (void)ms;   // always FW_WATCHDOG_MS (the only caller): fw_hw_watchdog_feed reloads WD_LOAD
    hw_clear_bits(&watchdog_hw->ctrl, WATCHDOG_CTRL_ENABLE_BITS);
    hw_set_bits(&psm_hw->wdsel, PSM_WDSEL_BITS & ~(PSM_WDSEL_ROSC_BITS | PSM_WDSEL_XOSC_BITS));   // all but the oscillators
    hw_set_bits(&watchdog_hw->ctrl, WATCHDOG_CTRL_PAUSE_DBG0_BITS | WATCHDOG_CTRL_PAUSE_DBG1_BITS | WATCHDOG_CTRL_PAUSE_JTAG_BITS);
    watchdog_hw->load = WD_LOAD;
    hw_set_bits(&watchdog_hw->ctrl, WATCHDOG_CTRL_ENABLE_BITS);
}
void fw_hw_watchdog_feed(void) { watchdog_hw->load = WD_LOAD; }
void fw_hw_watchdog_stop(void) { hw_clear_bits(&watchdog_hw->ctrl, WATCHDOG_CTRL_ENABLE_BITS); }

int fw_hw_reboot_flash_update(uint32_t slot_off, uint32_t delay_ms) {
    stdio_flush();
    // A flash-update boot of the slot: the boot ROM starts its TBYB image on trial (buy pending). The address is an XIP
    // one, the start of the updated region. rom_reboot schedules the reset on the watchdog: nothing may feed it now
    // (NO_RETURN_ON_SUCCESS: it doesn't come back). FW_BOOT gives 10 ms for the link's last bytes; the power-on switch 1.
    int rc = rom_reboot(REBOOT2_FLAG_REBOOT_TYPE_FLASH_UPDATE | REBOOT2_FLAG_NO_RETURN_ON_SUCCESS, delay_ms, XIP_BASE + slot_off, 0);
    printf("fw        reboot into the new slot refused by the boot ROM (%d)\n", rc);
    return rc;
}
