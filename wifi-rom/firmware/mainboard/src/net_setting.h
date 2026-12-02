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

/*
 * The web app's romnet switch (Board settings, ROM section; 2026-12-02): the poll carries &romNetAck=<seq> (the seq this
 * record holds, or the one waiting to be written: net_setting_ack), and every body to such a poll carries
 * "romNet":{"seq":N,"on":true|false,"port":"A"|"B"}. A seq other than the ack is applied (net_setting_web): the switch and its seq
 * together, kept in one record, so the console's later word stands until the web app saves again, and a restart does
 * not apply the web app's last word a second time. seq 0 means the web app never chose: only the ack is reset (a
 * re-paired board), the switch stays. The port (the adapter romnet runs on) comes with the switch from the web app as
 * it does from the console's `rom a|b net on`; port A by default.
 */
#define NET_SETTING_BYTES 16
// The record (pure): magic, on, port, both inverted, seq and its inverse ("RNE2"); the first record ("RNET", 8 bytes)
// still reads, as seq 0. False: none, or not this one's.
void net_setting_encode(bool on, int port, uint32_t seq, uint8_t out[NET_SETTING_BYTES]);
bool net_setting_decode(const uint8_t in[NET_SETTING_BYTES], bool *on, int *port, uint32_t *seq);

bool net_setting_on(int *port);          // the setting (a wanted one at once; the stored one; off when none)
uint32_t net_setting_ack(void);          // the web app's seq it holds (romNetAck)
void net_setting_want(bool on, int port);   // to be saved, keeping the seq (the console)
void net_setting_want_seq(bool on, int port, uint32_t seq);
// A body's romNet (seq, on, port 0/1, or -1: the record's): applied when seq is not the ack. True when something
// changed (a status is owed).
bool net_setting_web(uint32_t seq, bool on, int port);
bool net_setting_service(void);          // writes it if asked and different; true when it wrote (a lockout ran)
#ifdef NET_SETTING_HOST
void net_setting_host_reset(void);       // (the host tests: nothing stored)
#endif
