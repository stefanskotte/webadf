#pragma once
/*
 * `rom net on|off` kept across restarts (bench c71534f7: after a main-board restart the router was off, the Amiga's
 * driver kept sending, and with nothing POLLing the link was BUSY for good; and for real users romnet must come back by
 * itself after an update or a power blip). A sector of its own, the seventh from the top (the floppy's boot trail there,
 * unused on this board; inside the top sectors the install UF2 never writes, outside both partitions). Written by core0
 * only (net_setting_service in its loop: flash_safe_execute parks core1, set up for it), asked for from anywhere.
 * The combined board (WiFiFloppy + ROM, WF_ROM_HOST) keeps it in a sector of its own past the floppy's eight
 * (NET_SETTING_SECTOR_FROM_TOP, wifi-floppy/firmware/src/rom_combo.c's flash map) and calls net_setting_service from its
 * network core only while the drive is idle (the floppy's flash-write rule).
 */
#include <stdbool.h>
#include <stdint.h>

#define NET_SETTING_BYTES 8
// The record (pure): magic, on, port, and both inverted. False: none, or not this one's.
void net_setting_encode(bool on, int port, uint8_t out[NET_SETTING_BYTES]);
bool net_setting_decode(const uint8_t in[NET_SETTING_BYTES], bool *on, int *port);

bool net_setting_on(int *port);          // the saved setting (off when none)
void net_setting_want(bool on, int port);   // to be saved (core0's next service)
bool net_setting_service(void);          // core0: writes it if asked and different; true when it wrote (a lockout ran)
