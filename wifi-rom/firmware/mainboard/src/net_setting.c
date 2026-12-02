// `rom net on|off` kept across restarts, and the web app's romnet switch: see net_setting.h.
#include "net_setting.h"

#include <string.h>

#define MAGIC_V1 0x524E4554u   // "RNET": on, port (before the web app's switch: read as seq 0)
#define MAGIC_V2 0x524E4532u   // "RNE2": on, port, and the web app's seq (romNet.seq) it carries

static void put32(uint8_t *o, uint32_t v) { o[0] = (uint8_t)(v >> 24); o[1] = (uint8_t)(v >> 16); o[2] = (uint8_t)(v >> 8); o[3] = (uint8_t)v; }
static uint32_t get32(const uint8_t *i) { return (uint32_t)i[0] << 24 | (uint32_t)i[1] << 16 | (uint32_t)i[2] << 8 | i[3]; }

void net_setting_encode(bool on, int port, uint32_t seq, uint8_t out[NET_SETTING_BYTES]) {
    put32(out, MAGIC_V2);
    out[4] = on ? 1 : 0; out[5] = (uint8_t)port; out[6] = (uint8_t)~out[4]; out[7] = (uint8_t)~out[5];
    put32(out + 8, seq);
    put32(out + 12, ~seq);
}

bool net_setting_decode(const uint8_t in[NET_SETTING_BYTES], bool *on, int *port, uint32_t *seq) {
    uint32_t m = get32(in);
    if ((m != MAGIC_V1 && m != MAGIC_V2) || in[6] != (uint8_t)~in[4] || in[7] != (uint8_t)~in[5] || in[4] > 1 || in[5] > 1)
        return false;
    uint32_t s = 0;
    if (m == MAGIC_V2) {
        s = get32(in + 8);
        if (get32(in + 12) != ~s) return false;
    }
    *on = in[4] == 1;
    *port = in[5];
    *seq = s;
    return true;
}

bool net_setting_web(uint32_t seq, bool on, int want_port) {
    int port;
    const bool cur = net_setting_on(&port);
    const uint32_t ack = net_setting_ack();
    if (seq == ack) return false;   // handled (or never chosen in the web app, and nothing to reset)
    // seq 0: the web app has never chosen (a re-paired board carrying the old row's ack): the ack is reset, the switch
    // stays as the board has it (its default, or the console's word).
    // A port named (0 A, 1 B) is taken with the switch; -1 (none named) keeps the record's.
    net_setting_want_seq(seq ? on : cur, seq && (want_port == 0 || want_port == 1) ? want_port : port, seq);
    return true;
}

#ifdef NET_SETTING_HOST   // (the host tests: kept in memory, written at once)
#ifndef NET_SETTING_HOST_DEFAULT_ON
#define NET_SETTING_HOST_DEFAULT_ON 0
#endif
static uint8_t s_rec[NET_SETTING_BYTES];
void net_setting_host_reset(void) { memset(s_rec, 0, sizeof s_rec); }
static bool host_read(bool *on, int *port, uint32_t *seq) {
    *on = false; *port = 0; *seq = 0;
    if (net_setting_decode(s_rec, on, port, seq)) return true;
    *on = NET_SETTING_HOST_DEFAULT_ON; *port = 0; *seq = 0;
    return false;
}
bool net_setting_on(int *port) { bool on; uint32_t s; host_read(&on, port, &s); return on; }
uint32_t net_setting_ack(void) { bool on; int p; uint32_t s; host_read(&on, &p, &s); return s; }
void net_setting_want_seq(bool on, int port, uint32_t seq) { net_setting_encode(on, port, seq, s_rec); }
void net_setting_want(bool on, int port) { net_setting_want_seq(on, port, net_setting_ack()); }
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
// With no record stored: off on the main board (`rom net on` or the web app turns it on); the combined board, which has
// no rom console, starts on port A instead (NET_SETTING_DEFAULT_ON) until the web app says otherwise.
#ifndef NET_SETTING_DEFAULT_ON
#define NET_SETTING_DEFAULT_ON 0
#endif

// The wanted setting, and its generation: a want is owed while s_want_gen differs from s_done_gen. The service takes a
// want by its generation (s_done_gen = the one it read), so a want that arrives while it reads, or while the flash is
// written, keeps a newer generation and is written at the next service -- never dropped (review 2026-12-02 item 13: a
// plain owed flag cleared after the read lost a web change that landed in between).
static volatile bool s_want_on;
static volatile int s_want_port;
static volatile uint32_t s_want_seq;
static volatile uint32_t s_want_gen, s_done_gen;
static bool owed(void) { return s_want_gen != s_done_gen; }

// Read once and kept (the console asks every pass; a flash read under core0's flash write would stall it). NOTRANSLATE:
// from a partitioned (A/B) boot XIP_BASE is the running partition, and the top of flash past it faults (bench 6af5bcd8
// and 939892eb: core1 hard-faulted at its first idle pass, the USB console dead; key_store.c's note).
static bool s_read, s_on;
static int s_port;
static uint32_t s_seq;
static void stored_read(void) {
    if (s_read) return;
    bool on = false;
    int p = 0;
    uint32_t q = 0;
    if (net_setting_decode((const uint8_t *)(XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE + NS_FLASH_OFFSET), &on, &p, &q)) {
        s_on = on; s_port = p; s_seq = q;
    } else if (NET_SETTING_DEFAULT_ON) {
        s_on = true; s_port = 0; s_seq = 0;
    }
    s_read = true;
}

// A wanted setting counts at once (the router follows it now); the flash catches up at the next service, which on the
// combined board waits for an idle drive.
bool net_setting_on(int *port) {
    stored_read();
    if (owed()) { *port = s_want_port; return s_want_on; }
    *port = s_port;
    return s_on;
}

uint32_t net_setting_ack(void) {
    stored_read();
    return owed() ? s_want_seq : s_seq;
}

void net_setting_want_seq(bool on, int port, uint32_t seq) {
    s_want_on = on; s_want_port = port; s_want_seq = seq;
    __sync_synchronize();   // the want whole before its generation moves (the service reads them in that order)
    s_want_gen++;
}
void net_setting_want(bool on, int port) { net_setting_want_seq(on, port, net_setting_ack()); }

static void program(void *page) {
    flash_range_erase(NS_FLASH_OFFSET, FLASH_SECTOR_SIZE);
    flash_range_program(NS_FLASH_OFFSET, (const uint8_t *)page, FLASH_PAGE_SIZE);
}

bool net_setting_service(void) {
    if (!owed()) return false;
    stored_read();
    // The latest want, read whole: its generation before and after (a want written meanwhile: read again).
    uint32_t gen;
    bool on;
    int port;
    uint32_t seq;
    do {
        gen = s_want_gen;
        __sync_synchronize();
        on = s_want_on;
        port = s_want_port;
        seq = s_want_seq;
        __sync_synchronize();
    } while (gen != s_want_gen);
#ifdef NET_SETTING_TEST_WINDOW
    NET_SETTING_TEST_WINDOW();   // (test_net_setting: another core's want lands here, after the read)
#endif
    const bool was_on = s_on;
    const int was_port = s_port;
    const uint32_t was_seq = s_seq;
    // The kept view moves first, then the flag: a reader on the other core sees the new setting throughout (never the
    // old one for the length of the write, which would switch the router off and on again).
    s_on = on; s_port = port; s_seq = seq;
    s_done_gen = gen;   // (a want after gen stays owed: written at the next service)
    if (on == was_on && (!on || port == was_port) && seq == was_seq) return false;   // (already so: no write)
    static uint8_t page[FLASH_PAGE_SIZE];
    memset(page, 0xFF, sizeof page);
    net_setting_encode(on, port, seq, page);
    // A failed write: back to the stored record, the switch and the ack too, so the server's next body asks again.
    if (flash_safe_execute(program, page, 1000) != PICO_OK) { s_on = was_on; s_port = was_port; s_seq = was_seq; }
    return true;
}
#endif
