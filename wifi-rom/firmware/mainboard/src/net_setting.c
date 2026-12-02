// `rom net on|off` kept across restarts: see net_setting.h.
#include "net_setting.h"

#include <string.h>

#define MAGIC 0x524E4554u   // "RNET"

void net_setting_encode(bool on, int port, uint8_t out[NET_SETTING_BYTES]) {
    out[0] = (uint8_t)(MAGIC >> 24); out[1] = (uint8_t)(MAGIC >> 16); out[2] = (uint8_t)(MAGIC >> 8); out[3] = (uint8_t)MAGIC;
    out[4] = on ? 1 : 0; out[5] = (uint8_t)port; out[6] = (uint8_t)~out[4]; out[7] = (uint8_t)~out[5];
}

bool net_setting_decode(const uint8_t in[NET_SETTING_BYTES], bool *on, int *port) {
    uint32_t m = (uint32_t)in[0] << 24 | (uint32_t)in[1] << 16 | (uint32_t)in[2] << 8 | in[3];
    if (m != MAGIC || in[6] != (uint8_t)~in[4] || in[7] != (uint8_t)~in[5] || in[4] > 1 || in[5] > 1) return false;
    *on = in[4] == 1;
    *port = in[5];
    return true;
}

#ifdef NET_SETTING_HOST   // (the host tests: kept in memory)
static uint8_t s_rec[NET_SETTING_BYTES];
bool net_setting_on(int *port) { bool on = false; *port = 0; return net_setting_decode(s_rec, &on, port) && on; }
void net_setting_want(bool on, int port) { net_setting_encode(on, port, s_rec); }
bool net_setting_service(void) { return false; }
#else
#include "hardware/flash.h"
#include "hardware/address_mapped.h"   // XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE
#include "pico/flash.h"
// The sector, counted from the top (net_setting.h): the seventh on the main board; the combined board (WF_ROM_HOST)
// names its own, clear of the floppy's stores (its CMakeLists.txt passes NET_SETTING_SECTOR_FROM_TOP).
#ifndef NET_SETTING_SECTOR_FROM_TOP
#define NET_SETTING_SECTOR_FROM_TOP 7
#endif
#define NS_FLASH_OFFSET (PICO_FLASH_SIZE_BYTES - NET_SETTING_SECTOR_FROM_TOP * FLASH_SECTOR_SIZE)
// With no record stored: off on the main board (`rom net on` turns it on); the combined board, which has no rom console
// to say so, may start on port A instead (NET_SETTING_DEFAULT_ON).
#ifndef NET_SETTING_DEFAULT_ON
#define NET_SETTING_DEFAULT_ON 0
#endif

static volatile bool s_owed, s_want_on;
static volatile int s_want_port;

// Read once and kept (the console asks every pass; a flash read under core0's flash write would stall it). NOTRANSLATE:
// from a partitioned (A/B) boot XIP_BASE is the running partition, and the top of flash past it faults (bench 6af5bcd8
// and 939892eb: core1 hard-faulted at its first idle pass, the USB console dead; key_store.c's note).
static bool s_read, s_on;
static int s_port;
bool net_setting_on(int *port) {
    if (!s_read) {
        bool on = false;
        int p = 0;
        if (net_setting_decode((const uint8_t *)(XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE + NS_FLASH_OFFSET), &on, &p)) { s_on = on; s_port = p; }
        else if (NET_SETTING_DEFAULT_ON) { s_on = true; s_port = 0; }
        s_read = true;
    }
    *port = s_port;
    return s_on;
}

void net_setting_want(bool on, int port) { s_want_on = on; s_want_port = port; s_owed = true; }

static void program(void *page) {
    flash_range_erase(NS_FLASH_OFFSET, FLASH_SECTOR_SIZE);
    flash_range_program(NS_FLASH_OFFSET, (const uint8_t *)page, FLASH_PAGE_SIZE);
}

bool net_setting_service(void) {
    if (!s_owed) return false;
    s_owed = false;
    int port;
    bool on = net_setting_on(&port);
    if (on == s_want_on && (!on || port == s_want_port)) return false;   // (already so: no write)
    static uint8_t page[FLASH_PAGE_SIZE];
    memset(page, 0xFF, sizeof page);
    net_setting_encode(s_want_on, s_want_port, page);
    if (flash_safe_execute(program, page, 1000) == PICO_OK) { s_on = s_want_on; s_port = s_want_port; }
    return true;
}
#endif
