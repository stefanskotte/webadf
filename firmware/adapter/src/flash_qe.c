#include "flash_qe.h"
#include "hardware/flash.h"
#include "pico/platform.h"

// Runs from RAM: the flash can't serve XIP while its status register is being written.
bool __no_inline_not_in_flash_func(flash_ensure_qe)(void) {
    uint8_t s2tx[2] = {0x35, 0}, s2[2] = {0};
    flash_do_cmd(s2tx, s2, 2);
    if (s2[1] & 0x02) return false;
    uint8_t wren[1] = {0x06}, wr[2] = {0x31, (uint8_t)(s2[1] | 0x02)}, rx[2];
    flash_do_cmd(wren, rx, 1);
    flash_do_cmd(wr, rx, 2);
    uint8_t s1tx[2] = {0x05, 0}, s1[2];
    do { flash_do_cmd(s1tx, s1, 2); } while (s1[1] & 0x01);  // wait for WIP to clear
    return true;
}
