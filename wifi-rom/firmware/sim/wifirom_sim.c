/*
 * WinUAE model of the wifirom adapter.
 *
 * The adapter's own firmware sources (rom_store.c, rom_image.c, romswitch.c, the boot menu's, ...) are compiled into
 * WinUAE with WIFIROM_SIM and these stand-ins for the RP2350: the flash is a buffer loaded from (and
 * saved back to) a file, the ROM table is a buffer the emulated Kickstart reads come from, the clock is
 * emulated time. Every Kickstart read the CPU makes reaches romswitch_read() as on the real bus, and
 * romswitch_poll() runs once per frame.
 *
 * One file = one adapter (16-bit machine). Two files ("hi.bin,lo.bin") = a 32-bit pair: each read of a
 * longword reaches both adapters, the high word comes from the first, the low word from the second.
 * Each adapter's role comes from its own flash (firmware/tools/mkflash.py), as on the hardware.
 *
 * Hooked in WinUAE's memory.cpp (Kickstart bank) and logical_hooks.cpp (frames, scripted resets).
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "crc32.h"
#include "hardware/flash.h"
#include "link.h"
#include "link_stub.h"
#include "rom_bus.h"
#include "rom_image_sim.h"
#include "romswitch.h"

#define FLASH_BYTES (16u * 1024u * 1024u)

typedef struct {
    char path[512];
    uint8_t *flash;
    uint16_t table[ROM_TABLE_BYTES / 2];
    romswitch_t sw;
    uint32_t reads, last_idx;
    int role_cache;
    bool serving;
    const char *name;
} adapter_t;

static adapter_t ad[2];
static int n_ad;
static uint64_t now_us;

uint8_t *wifirom_sim_flash;
uint16_t *wifirom_sim_table;
int wifirom_sim_role_cache = -1;
static adapter_t *cur;

static void select_adapter(adapter_t *a) {
    if (cur) cur->role_cache = wifirom_sim_role_cache;
    cur = a;
    wifirom_sim_flash = a->flash;
    wifirom_sim_table = a->table;
    wifirom_sim_role_cache = a->role_cache;
}

uint64_t time_us_64(void) { return now_us; }

// The emulator can give the time to the CPU cycle (for the boot menu's timings) and wants to hear when the menu
// program starts and hands back (to dump chip RAM). Set by WinUAE (logical_hooks.cpp); both optional.
static uint64_t (*host_us)(void);
static void (*host_menu)(int ev);
void wifirom_sim_set_host(uint64_t (*us)(void), void (*menu)(int ev)) { host_us = us; host_menu = menu; }
uint32_t wifirom_sim_fine_us(void) { return (uint32_t)(host_us ? host_us() : now_us); }
void wifirom_sim_menu_event(int ev) { if (host_menu) host_menu(ev); }
// The adapters stop seeing ROM reads until this time (the reads still happen and are counted): as an adapter whose
// sampling sees nothing, to play a menu that makes no progress (the script's `deaf <ms>`).
static uint64_t deaf_until;
void wifirom_sim_deaf(unsigned ms) { deaf_until = now_us + (uint64_t)ms * 1000u; }
uint32_t rom_bus_reads(void) { return cur->reads; }
uint32_t rom_bus_last_word_index(void) { return cur->last_idx; }
uint32_t rom_bus_late(void) { return 0; }

static void save_flash(void) {
    FILE *f = fopen(cur->path, "r+b");
    if (!f) return;
    fwrite(cur->flash, 1, FLASH_BYTES, f);
    fclose(f);
}
void flash_range_erase(uint32_t off, size_t count) {
    if (off + count <= FLASH_BYTES) memset(cur->flash + off, 0xff, count);
    save_flash();
}
void flash_range_program(uint32_t off, const uint8_t *data, size_t count) {
    if (off + count <= FLASH_BYTES)
        for (size_t i = 0; i < count; i++) cur->flash[off + i] &= data[i];
    save_flash();
}

// printf from the firmware, labelled with the adapter it came from.
int wifirom_sim_printf(const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    fprintf(stderr, "wifirom[%s %.3fs] %s", cur ? cur->name : "-", now_us / 1e6, buf);
    return 0;
}

int wifirom_sim_init(const char *files) {
    char list[1100];
    snprintf(list, sizeof list, "%s", files);
    static const char *names[2] = {"A", "B"};
    for (char *p = strtok(list, ","); p && n_ad < 2; p = strtok(NULL, ",")) {
        adapter_t *a = &ad[n_ad];
        memset(a, 0, sizeof *a);
        snprintf(a->path, sizeof a->path, "%s", p);
        a->flash = malloc(FLASH_BYTES);
        memset(a->flash, 0xff, FLASH_BYTES);
        FILE *f = fopen(p, "rb");
        if (!f) { fprintf(stderr, "wifirom: can't open flash image %s\n", p); return 0; }
        size_t n = fread(a->flash, 1, FLASH_BYTES, f);
        fclose(f);
        a->name = names[n_ad];
        a->role_cache = -1;
        n_ad++;
        select_adapter(a);
        a->serving = romswitch_init(&a->sw) && romswitch_load(&a->sw, a->sw.current);
        if (a->serving) romswitch_power_on(&a->sw);   // the emulated Amiga's power-on comes next
        wifirom_sim_printf("flash %s (%zu KB): %d image(s), role %s, %s entry %d\n", p, n / 1024, a->sw.count,
                           rom_role_name(rom_role()), a->serving ? "serving" : "NOT serving", a->sw.current);
    }
    return n_ad;
}

static uint32_t read_impl(uint32_t ofs, int size);
static int trace_left = -1;
static const uint8_t *trace_ref;   // WIFIROM_TRACE_REF: the plain ROM file, to compare against

// A read the CPU makes at Kickstart offset `ofs` (0-0x7ffff), as `size` bytes. Returns the data.
// WIFIROM_TRACE=n prints the first n reads (with WIFIROM_TRACE_REF=<rom>: and what that ROM holds there).
uint32_t wifirom_sim_read(uint32_t ofs, int size) {
    if (trace_left < 0) {
        const char *t = getenv("WIFIROM_TRACE");
        trace_left = t ? atoi(t) : 0;
        const char *r = getenv("WIFIROM_TRACE_REF");
        if (r) {
            FILE *f = fopen(r, "rb");
            if (f) { uint8_t *b = malloc(1 << 20); fread(b, 1, 1 << 20, f); fclose(f); trace_ref = b; }
        }
    }
    uint32_t v = read_impl(ofs, size);
    if (trace_left > 0) {
        uint32_t want = 0;
        if (trace_ref)
            for (int i = 0; i < size; i++) want = want << 8 | trace_ref[(ofs + i) & 0x7ffff];
        if (trace_ref && want == v) return v;   // with a reference, only mismatches are printed
        trace_left--;
        fprintf(stderr, "wifirom-trace: ofs %05x size %d -> %0*x%s\n", ofs, size, size * 2, v,
                trace_ref && want != v ? " MISMATCH" : "");
    }
    return v;
}

static uint32_t read_impl(uint32_t ofs, int size) {
    // Byte by byte, through the bus cycles the access touches (a 68020 may read misaligned): one ROM
    // read per word on a 16-bit machine (one adapter), one per longword on a 32-bit one (a pair: the high
    // word is adapter A's, the low word B's, and both adapters see every read).
    uint32_t v = 0, unit_seen = ~0u;
    uint16_t w[2] = {0, 0};
    for (int b = 0; b < size; b++) {
        uint32_t o = (ofs + b) & 0x7ffff;
        uint32_t unit = n_ad == 1 ? o >> 1 : o >> 2;
        if (unit != unit_seen) {
            unit_seen = unit;
            uint32_t idx = unit & 0x3ffff;
            for (int k = 0; k < n_ad; k++) {
                select_adapter(&ad[k]);
                ad[k].reads++;
                ad[k].last_idx = idx;
                w[k] = ad[k].table[idx];
                if (now_us >= deaf_until) romswitch_read(&ad[k].sw, idx);
            }
        }
        uint16_t word = n_ad == 1 ? w[0] : w[(o >> 1) & 1];
        v = v << 8 | ((o & 1) ? (word & 0xff) : (word >> 8));
    }
    return v;
}

// As `swd.sh role` does over SWD: writes adapter k's role into its settings (the A/B sector not in use,
// keeping the selection), without telling the firmware; it reads it again at the next reset, as on the
// hardware.
void wifirom_sim_set_role(int k, int role) {
    if (k < 0 || k >= n_ad) return;
    uint8_t *f = ad[k].flash;
    uint32_t a[6], b[6], best[6] = {0, 0, 0xffffffffu, 0, 0, 0};
    memcpy(a, f + 0xFE000, 24);
    memcpy(b, f + 0xFF000, 24);
    bool va = a[0] == 0x54455357u && a[5] == ~(a[0] ^ a[1] ^ a[2] ^ a[3] ^ a[4]);
    bool vb = b[0] == 0x54455357u && b[5] == ~(b[0] ^ b[1] ^ b[2] ^ b[3] ^ b[4]);
    bool use_a = va && (!vb || a[1] - b[1] < 0x80000000u);
    if (use_a) memcpy(best, a, 24); else if (vb) memcpy(best, b, 24);
    uint32_t off = use_a ? 0xFF000 : 0xFE000;
    uint32_t w[6] = {0x54455357u, best[1] + 1, best[2], best[3], (uint32_t)role, 0};
    w[5] = ~(w[0] ^ w[1] ^ w[2] ^ w[3] ^ w[4]);
    memset(f + off, 0xff, 4096);
    memcpy(f + off, w, 24);
    adapter_t *keep = cur;
    select_adapter(&ad[k]);
    save_flash();
    if (keep) select_adapter(keep);
}

// As the link's RESTART: restart the running machine into image i, or into the boot menu (i == -1, RESTART 0xff),
// or the banner (i == -4, RESTART 0xfc).
int wifirom_sim_restart(int i) {
    int ok = 1;
    for (int k = 0; k < n_ad; k++) {
        select_adapter(&ad[k]);
        romswitch_t *s = &ad[k].sw;
        ok &= i == -1 ? romswitch_menu(s, false, s->current) : i == -4 ? romswitch_trap(s, -1, true)
            : i < 0 ? 0 : romswitch_trap(s, i, false);
    }
    return ok;
}

// As the link's SELECT: image i boots from the next reset (the default moves; what runs doesn't).
int wifirom_sim_select(int i) {
    int ok = 1;
    for (int k = 0; k < n_ad; k++) {
        select_adapter(&ad[k]);
        romswitch_t *s = &ad[k].sw;
        ok &= i >= 0 && i < s->count && rom_store_select(&s->entries[i]);
    }
    return ok;
}

// ---- a main board on adapter A's link (link.c, on the host stand-ins of sim/test/linkstub)

link_stub_dma_t link_stub_dma;
bool link_stub_ncs = true, link_stub_ready;
static link_buf_t lb;
static bool link_up;

// One exchange as the main board makes it (request, READY, the response read): the status, or -1 (no READY).
static int link_call(const uint8_t *req, uint32_t n, uint32_t *plen) {
    memcpy(lb.rx, req, n);
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - n;   // the receive DMA (channel 0) took n bytes
    link_poll();
    if (!link_stub_ready) return -1;
    uint32_t len = lb.tx[0] | lb.tx[1] << 8;
    *plen = len - 2;
    int st = lb.tx[3];
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - (2 + len);   // the response read: idle again
    link_poll();
    return st;
}

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void put_le32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

/*
 * The script's `fetch <file>[,<KB per frame>]`: a main board that answers the boot menu's want (HELLO proto 4) with
 * that image, as Task 2's watch will: once the menu wants exactly it (crc32 and size), WRITE_BEGIN (once), WRITE_DATA
 * a few KB a frame (default 16: about 800 KB/s), WRITE_END; a want that goes (Esc) stops the upload; afterwards it is
 * armed again (the next time the menu wants it). 16-bit (one adapter) only.
 */
static struct { uint8_t *img; uint32_t size, crc, pos, per_frame; bool on; } fx;

int wifirom_sim_fetch(const char *arg) {
    char path[512];
    unsigned kb = 16;
    snprintf(path, sizeof path, "%s", arg);
    char *comma = strrchr(path, ',');
    if (comma) { kb = (unsigned)atoi(comma + 1); *comma = 0; }
    FILE *f = fopen(path, "rb");
    if (!f || n_ad != 1) { if (f) fclose(f); fprintf(stderr, "wifirom: fetch: can't open %s (or not one adapter)\n", path); return 0; }
    free(fx.img);
    memset(&fx, 0, sizeof fx);
    fx.img = malloc(1024u * 1024u);
    fx.size = (uint32_t)fread(fx.img, 1, 1024u * 1024u, f);
    fclose(f);
    fx.crc = crc32_update(0, fx.img, fx.size);
    fx.per_frame = (kb ? kb : 1) * 1024u;
    select_adapter(&ad[0]);
    if (!link_up) { link_init(&lb, &ad[0].sw); link_up = true; }
    fprintf(stderr, "wifirom: fetch: %s armed (crc32 %08x, %u bytes, %u KB a frame)\n", path, fx.crc, fx.size, kb);
    return 1;
}

static void fetch_frame(void) {
    static uint8_t req[1 + 4 + 1024];
    uint32_t n;
    if (link_call((uint8_t[]){0x01}, 1, &n) != 0 || n < 26 + 9 || lb.tx[4] < 4) return;
    uint32_t wcrc = le32(lb.tx + 4 + n - 8), wsize = le32(lb.tx + 4 + n - 4);
    bool wanted = wcrc == fx.crc && wsize == fx.size;
    if (!fx.on) {
        if (!wanted) return;
        req[0] = 0x10;
        put_le32(req + 1, fx.size);
        put_le32(req + 5, fx.crc);
        req[9] = 1;   // once
        int st = link_call(req, 10, &n);
        fprintf(stderr, "wifirom: fetch: the menu wants it: WRITE_BEGIN %s (%d)\n", st ? "FAILED" : "ok", st);
        fx.on = st == 0;
        fx.pos = 0;
        return;
    }
    if (!wanted) { fprintf(stderr, "wifirom: fetch: the want went (at %u bytes): upload stopped\n", fx.pos); fx.on = false; return; }
    for (uint32_t sent = 0; sent < fx.per_frame && fx.pos < fx.size;) {
        uint32_t len = fx.size - fx.pos < 1024 ? fx.size - fx.pos : 1024;
        req[0] = 0x11;
        put_le32(req + 1, fx.pos);
        memcpy(req + 5, fx.img + fx.pos, len);
        int st = link_call(req, 5 + len, &n);
        if (st) { fprintf(stderr, "wifirom: fetch: WRITE_DATA at %u: %d, stopped\n", fx.pos, st); fx.on = false; return; }
        fx.pos += len;
        sent += len;
    }
    if (fx.pos < fx.size) return;
    int st = link_call((uint8_t[]){0x12}, 1, &n);
    fprintf(stderr, "wifirom: fetch: WRITE_END %s (%d), image %d\n", st ? "FAILED" : "ok", st, st ? -1 : (int8_t)lb.tx[4]);
    fx.on = false;
}

// Once per frame, with the emulated time since start.
void wifirom_sim_frame(uint64_t us) {
    now_us = us;
    for (int k = 0; k < n_ad; k++) {
        select_adapter(&ad[k]);
        if (ad[k].serving) romswitch_poll(&ad[k].sw);
    }
    if (fx.img && n_ad == 1) { select_adapter(&ad[0]); fetch_frame(); }
}
