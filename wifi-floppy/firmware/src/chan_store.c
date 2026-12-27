// See chan_store.h. One program page: magic(4) . CHAN_NETS x { net(4) . channel(1) } . crc32(4); the CRC covers all
// before it.
#include "chan_store.h"
#include <stddef.h>
#include <string.h>

#define CHAN_MAGIC 0x48434657u   // "WFCH" in memory order
#define CHAN_BODY  (4 + CHAN_NETS * 5)
#define CHAN_RECORD_LEN (CHAN_BODY + 4)

static void write_u32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint32_t read_u32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint32_t crc32_bitwise(const uint8_t *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; bit++) { uint32_t mask = -(crc & 1u); crc = (crc >> 1) ^ (0xEDB88320u & mask); }
    }
    return ~crc;
}

static uint32_t net_id(const char *ssid) { return crc32_bitwise((const uint8_t *)ssid, strlen(ssid)); }
static bool ch_ok(uint8_t ch) { return ch >= 1 && ch <= 14; }
static int find(const chan_rec_t *r, uint32_t id) {
    for (int i = 0; i < CHAN_NETS; i++) if (r->ch[i] && r->net[i] == id) return i;
    return -1;
}
static void take_out(chan_rec_t *r, int at) {   // the later ones move up: the order they were added in stays
    for (int i = at; i < CHAN_NETS - 1; i++) { r->net[i] = r->net[i + 1]; r->ch[i] = r->ch[i + 1]; }
    r->net[CHAN_NETS - 1] = 0;
    r->ch[CHAN_NETS - 1] = 0;
}

uint8_t chan_rec_get(const chan_rec_t *r, const char *ssid) {
    const int i = find(r, net_id(ssid));
    return i >= 0 && ch_ok(r->ch[i]) ? r->ch[i] : 0;
}

bool chan_rec_learn(chan_rec_t *r, const char *ssid, uint8_t ch, int32_t rssi) {
    if (!ch_ok(ch)) return false;
    const uint32_t id = net_id(ssid);
    const int at = find(r, id);
    if (rssi < CHAN_RSSI_KEEP) {
        if (at < 0 || (r->ch[at] == ch && rssi >= CHAN_RSSI_DROP)) return false;
        take_out(r, at);
        return true;
    }
    if (at >= 0) {
        if (r->ch[at] == ch) return false;
        r->ch[at] = ch;
        return true;
    }
    if (r->ch[CHAN_NETS - 1]) take_out(r, 0);
    int free = 0;
    while (r->ch[free]) free++;
    r->net[free] = id;
    r->ch[free] = ch;
    return true;
}

static bool page_load(const uint8_t *page, chan_rec_t *out) {
    memset(out, 0, sizeof *out);
    if (read_u32(page) != CHAN_MAGIC || crc32_bitwise(page, CHAN_BODY) != read_u32(page + CHAN_BODY)) return false;
    for (int i = 0; i < CHAN_NETS; i++) {
        out->net[i] = read_u32(page + 4 + i * 5);
        out->ch[i] = page[4 + i * 5 + 4];
    }
    return true;
}
static void page_build(uint8_t *page, size_t len, const chan_rec_t *r) {
    memset(page, 0xFF, len);
    write_u32(page, CHAN_MAGIC);
    for (int i = 0; i < CHAN_NETS; i++) {
        write_u32(page + 4 + i * 5, r->net[i]);
        page[4 + i * 5 + 4] = r->ch[i];
    }
    write_u32(page + CHAN_BODY, crc32_bitwise(page, CHAN_BODY));
}

#ifndef WFMF_HOST_TEST
#include "hardware/flash.h"
#include "hardware/address_mapped.h"   // XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE
#include "pico/flash.h"                // flash_safe_execute

// Sector -11: -1..-8 are the floppy's (drive_store.c's map), -9 and -10 the combined board's (rom_combo.c).
#define CHAN_FLASH_OFFSET (PICO_FLASH_SIZE_BYTES - 11 * FLASH_SECTOR_SIZE)
_Static_assert(CHAN_RECORD_LEN <= FLASH_PAGE_SIZE, "the record is one page");

static void do_program(void *param) {
    flash_range_erase(CHAN_FLASH_OFFSET, FLASH_SECTOR_SIZE);
    flash_range_program(CHAN_FLASH_OFFSET, param, FLASH_PAGE_SIZE);
}
bool chan_store_load(chan_rec_t *out) {
    // NOTRANSLATE: see config_store_load() (partitioned boots fault on XIP_BASE).
    return page_load((const uint8_t *)(XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE + CHAN_FLASH_OFFSET), out);
}
bool chan_store_save(const chan_rec_t *r) {
    static uint8_t page[FLASH_PAGE_SIZE];   // static: see config_store_save()
    page_build(page, sizeof page, r);
    return flash_safe_execute(do_program, page, 1000) == PICO_OK;
}
#else   // WFMF_HOST_TEST
static uint8_t g_page[CHAN_RECORD_LEN];
static bool g_init;
static void ensure_init(void) { if (!g_init) { memset(g_page, 0xFF, sizeof g_page); g_init = true; } }
bool chan_store_load(chan_rec_t *out) { ensure_init(); return page_load(g_page, out); }
bool chan_store_save(const chan_rec_t *r) { ensure_init(); page_build(g_page, sizeof g_page, r); return true; }
void chan_store_erase_for_test(void) { memset(g_page, 0xFF, sizeof g_page); g_init = true; }
uint8_t *chan_store_page_for_test(int *len) { ensure_init(); *len = (int)sizeof g_page; return g_page; }
#endif
