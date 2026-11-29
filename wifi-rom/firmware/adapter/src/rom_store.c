/*
 * The image store (rom_store.h) and its compaction.
 *
 * COMPACTION: removed images' space made usable again, power-safe at every single flash operation.
 *
 * The store is a chain: from ROM_STORE_START, each WROM header's size says where the next one is; the chain ends
 * at the first sector without a valid header. A removed image keeps its header with the magic cleared to 0, so the
 * chain still walks over it. A header can't be rewritten without erasing its sector, and erasing a sector in the
 * chain would cut off every image after it; so space in the middle of the chain can't simply be reused.
 *
 * The bridge. The settings (A/B, atomic: rom_store.c below) may hold a bridge {from, to}: the walk, arriving at
 * `from`, carries on at `to` (to = ROM_STORE_END: the walk ends at `from`). Every walk (scan, end, live checks)
 * honours it. With a bridge over a stretch, nothing in it is part of the store, so it can be erased and written
 * freely; and moving the bridge in one settings write can make a new copy appear and the old one disappear at the
 * same instant. Settings with a bridge are written as 'WST3' (v2 plus the bridge, below); without one as 'WST2', as
 * before, so a store at rest looks exactly as it did.
 *
 * A step (rom_store_compact_step) plans from the live images' offsets and sizes (plan_next), then does one of:
 *   SLIDE  the first live image after a gap fits in the gap: move it down to the gap's start (dst < src).
 *   DETOUR it doesn't fit, but fits at the end: move it to the end (dst = end); the gap grows by its size and it
 *          comes back down later. (Only an image whose gap is too small; with no room at the end it stays put and
 *          the planner looks at the next gap after it.)
 *   TRIM   nothing live after the last gap: erase the sector at the gap's start, the chain ends there.
 * A move of image C (header at src, span S = header + payload rounded up to 4 KB) to dst:
 *   1. settings: bridge over where the copy goes (SLIDE: dst -> src, the gap; DETOUR: dst -> END, past the end).
 *   2. erase [dst, dst+S) (and for a DETOUR the sector after it, so the chain ends there); copy the payload page
 *      by page through a 256-byte buffer; check its CRC over flash; then program the header (and read it back).
 *   3. settings, the switch-over, ONE write: the bridge now hides the old copy (SLIDE: dst+S -> src+S; DETOUR:
 *      src -> src+S), and the order and default name dst where they named src. C is at dst from this write on.
 *      Then the on-move hook runs (link.c: romswitch's serving_offset and entries follow).
 *   4. close the bridge: a filler (a removed-image header, magic 0, spanning exactly from -> to) is written at the
 *      bridge's start (erase that one sector, program the header, read it back); for a bridge to END that sector
 *      is just erased. Then settings without a bridge.
 * Every compaction settings write also writes out the whole menu order (named images first, then the others in
 * store order, as rom_store_order sorts them) with live offsets only, and drops a default that isn't live: a
 * DETOUR changes the store order, which must not change the menu; and an offset reused later must never inherit a
 * removed image's place. A TRIM does the same write first, then the erase.
 *
 * Power cut after any op: before 3, the old copy is the one in the chain and the new one is behind the bridge;
 * from 3 on, the new one is in the chain and the old one behind the bridge. The settings switch at one program,
 * so the walk, the order and the default always agree: each live image is listed exactly once (never twice), with
 * its good CRC, and the default stays put. The live image's only copy is never erased: the stretch a step erases
 * is always behind the bridge or past the end. A bridge left by a cut is closed (step 4 alone, rom_store_settle) at
 * the next start (romserve.c), by the next WRITE_BEGIN, or by the next step: a copy not yet switched over is
 * dropped (the filler goes over it), one switched over stays. Each bridge-changing settings write is read back: a
 * write that didn't take (no power cut, a flash fault) ends the step as a failure, before anything depends on it.
 * swd.sh (romstore.tcl) reads WST3 and walks the bridge, but refuses to change the store while one is left; older
 * firmware reads only WST2 and would see the store wrong only in that state.
 *
 * rom_store_free runs the same planner on the offsets alone (no flash writes) to say what compaction reaches.
 * THE TABLE: a scan lists at most ROM_STORE_MAX images, so an add is refused once that many are live
 * (rom_store_full; free is 0). A store with more (left by older firmware) is compacted only by SLIDEs of the first
 * ROM_STORE_MAX into gaps before them: no DETOUR (its end is past images the planner doesn't know) and no TRIM (it
 * would cut them off).
 * Copies a damaged image (bad CRC) can't make: the step fails, the store is left whole (bridge closed), and it
 * stays where it is.
 */
#include "rom_store.h"

#include <string.h>
#include "crc32.h"
#include "hardware/flash.h"
#include "hardware/xip_cache.h"
#include "hardware/sync.h"
#include "pico/platform.h"
#include "rom_bus.h"

#define SELECT_MAGIC 0x4c455357u  // 'WSEL'

const uint8_t *rom_entry_data(const rom_entry_t *e) {
    return (const uint8_t *)(ROM_FLASH_RAW + e->offset + 16);
}

bool rom_store_read(const rom_entry_t *e, uint32_t pos, uint32_t len, uint8_t *out) {
    if (!e || len > ROM_READ_MAX || pos > e->size || len > e->size - pos) return false;
    const uint8_t *src = rom_entry_data(e) + pos;
    volatile uint8_t *dst = out;
    for (uint32_t i = 0; i < len; i++) dst[i] = src[i];
    return true;
}

bool rom_store_delete(const rom_entry_t *e) {
    uint8_t page[FLASH_PAGE_SIZE];
    memset(page, 0xff, sizeof page);
    memset(page, 0, 4);   // the magic word: 0 = deleted; programming only clears bits, so no erase
    page[4] = (uint8_t)WROM_VERSION;   // and the version word 1 (a once image's 0xFFFF0001 -> 1; a kept one's: as it is)
    page[5] = page[6] = page[7] = 0;
    uint32_t irq = save_and_disable_interrupts();
    flash_range_program(e->offset, page, FLASH_PAGE_SIZE);
    restore_interrupts(irq);
    xip_cache_invalidate_all();
    return *(const volatile uint32_t *)(ROM_FLASH_RAW + e->offset) == 0;
}

bool rom_entry_crc_ok(const rom_entry_t *e) {
    const volatile uint32_t *w = (const volatile uint32_t *)rom_entry_data(e);
    uint32_t crc = 0xffffffffu;
    for (uint32_t i = 0; i < e->size / 4; i++) crc = crc32_step_word(crc, w[i]);
    return ~crc == e->crc32;
}


/*
 * Settings: two sectors, A (ROM_SETTINGS_A) and B (ROM_SELECT_OFFSET), so a power loss while one is being
 * rewritten leaves the other. Each holds, as little-endian words (v2, what is written):
 *   [0] 'WST2'  [1] sequence  [2] selected offset (~0 = none)  [3] its CRC  [4] role  [5] n
 *   [6 .. 6+n) the menu order, as image offsets  [6+n] check
 * with check = ~(xor of all the words before it), n <= ROM_STORE_MAX. The older v1 record ('WSET', words
 * [0]-[4] as above, [5] check, no order) still reads. The valid one with the higher sequence wins; a write
 * goes to the other. The oldest single-sector format ('WSEL' + 'ROLE' in B) is read when neither is valid.
 */
#define SET_MAGIC 0x54455357u   // 'WSET' (v1)
#define SET2_MAGIC 0x32545357u  // 'WST2'
#define SET3_MAGIC 0x33545357u  // 'WST3': v2 + the compaction bridge
#define ROLE_MAGIC 0x454c4f52u  // 'ROLE' (old format)
#define NONE 0xffffffffu

typedef struct {
    uint32_t seq, sel_off, sel_crc, role;
    int where;                       // 0 A, 1 B, -1 none
    int n;                           // menu order length
    const volatile uint32_t *order;  // its n offsets, read in place (XIP): no copy in the scarce RAM
    uint32_t bfrom, bto;             // the bridge (compaction under way, design at the top), NONE if none
} settings_t;

static bool read_set(uint32_t off, settings_t *o, int where) {
    const volatile uint32_t *w = (const volatile uint32_t *)(ROM_FLASH_RAW + off);
    uint32_t hdr = 6;
    o->bfrom = o->bto = NONE;
    if (w[0] == SET_MAGIC) {
        if (w[5] != ~(w[0] ^ w[1] ^ w[2] ^ w[3] ^ w[4]) || w[4] > ROM_ROLE_32_LO) return false;
        o->n = 0;
    } else if (w[0] == SET2_MAGIC || w[0] == SET3_MAGIC) {
        uint32_t n = w[5];
        if (n > ROM_STORE_MAX || w[4] > ROM_ROLE_32_LO) return false;
        if (w[0] == SET3_MAGIC) {
            hdr = 8;
            uint32_t f = w[6], t = w[7];
            if (f < ROM_STORE_START || t <= f || t > ROM_STORE_END || ((f | t) & (ROM_STORE_ALIGN - 1))) return false;
            o->bfrom = f; o->bto = t;
        }
        uint32_t x = 0;
        for (uint32_t i = 0; i < hdr + n; i++) x ^= w[i];
        if (w[hdr + n] != ~x) return false;
        o->n = (int)n;
    } else {
        return false;
    }
    o->seq = w[1]; o->sel_off = w[2]; o->sel_crc = w[3]; o->role = w[4]; o->where = where;
    o->order = w + hdr;
    return true;
}

static settings_t settings_now(void) {
    settings_t a, b, d = {0, ~0u, 0, ROM_ROLE_16, -1, 0, 0, NONE, NONE};
    bool va = read_set(ROM_SETTINGS_A, &a, 0), vb = read_set(ROM_SELECT_OFFSET, &b, 1);
    if (va && vb) return a.seq - b.seq < 0x80000000u ? a : b;   // newer by sequence (wrap-safe)
    if (va) return a;
    if (vb) return b;
    const volatile uint32_t *s = (const volatile uint32_t *)(ROM_FLASH_RAW + ROM_SELECT_OFFSET);   // old format
    if (s[0] == SELECT_MAGIC && s[3] == ~s[1]) { d.sel_off = s[1]; d.sel_crc = s[2]; }
    if (s[4] == ROLE_MAGIC && s[6] == ~s[5] && s[5] <= ROM_ROLE_32_LO) d.role = s[5];
    return d;
}

// Writes new settings into the sector not holding the current ones, with the current sequence plus 1: v2, or
// v3 with a bridge (bfrom != NONE). `order` may point into the current record (the other sector): it is copied
// before the erase. The ROM bus keeps serving from SRAM (PIO + DMA) while XIP is off.
static void settings_write(uint32_t sel_off, uint32_t sel_crc, rom_role_t role, const volatile uint32_t *order, int n,
                           uint32_t bfrom, uint32_t bto) {
    settings_t cur = settings_now();
    uint32_t off = cur.where == 0 ? ROM_SELECT_OFFSET : ROM_SETTINGS_A;
    uint32_t page[FLASH_PAGE_SIZE / 4];
    int hdr = bfrom == NONE ? 6 : 8;
    memset(page, 0xff, sizeof page);
    page[0] = bfrom == NONE ? SET2_MAGIC : SET3_MAGIC;
    page[1] = cur.seq + 1;
    page[2] = sel_off;
    page[3] = sel_crc;
    page[4] = role;
    page[5] = (uint32_t)n;
    page[6] = bfrom;
    page[7] = bto;
    for (int i = 0; i < n; i++) page[hdr + i] = order[i];
    uint32_t x = 0;
    for (int i = 0; i < hdr + n; i++) x ^= page[i];
    page[hdr + n] = ~x;
    uint32_t irq = save_and_disable_interrupts();
    flash_range_erase(off, FLASH_SECTOR_SIZE);
    flash_range_program(off, (const uint8_t *)page, FLASH_PAGE_SIZE);
    restore_interrupts(irq);
    xip_cache_invalidate_all();
}

int rom_store_order(rom_entry_t *e, int n) {
    settings_t st = settings_now();
    int k = 0;   // e[0..k) are in place
    for (int j = 0; j < st.n; j++) {
        uint32_t want = st.order[j];
        for (int i = k; i < n; i++)
            // bubble it down to k, keeping the rest in store order (a once image is never placed by the order)
            if (e[i].offset == want && !e[i].once) {
                // (swaps, not a shift: GCC makes a shift into memmove, which the SDK puts in the full RAM)
                for (int m = i; m > k; m--) { rom_entry_t t = e[m]; e[m] = e[m - 1]; e[m - 1] = t; }
                k++;
                break;
            }
    }
    return n;
}

int rom_store_order_len(void) { return settings_now().n; }

// ---- the walk: the chain of headers from ROM_STORE_START, over removed images, across the bridge if any

typedef struct {
    uint32_t off;             // the node being looked at
    uint32_t size, crc;       // its header's (walk_node)
    bool live;                // magic set (not removed)
    bool once;                // a once image (version word WROM_VERSION_ONCE)
    bool stop;                // arrived at a bridge to the end
    uint32_t bfrom, bto;
} walk_t;

static inline uint32_t span_of(uint32_t size) { return (16 + size + ROM_STORE_ALIGN - 1) & ~(ROM_STORE_ALIGN - 1); }

static void walk_jump(walk_t *w) {
    if (w->off != w->bfrom) return;
    if (w->bto >= ROM_STORE_END) w->stop = true;
    else w->off = w->bto;
}

static void walk_begin(walk_t *w) {
    // The store may have been rewritten behind the XIP cache (over SWD, while this firmware ran).
    xip_cache_invalidate_all();
    settings_t st = settings_now();
    w->bfrom = st.bfrom;
    w->bto = st.bto;
    w->stop = false;
    w->off = ROM_STORE_START;
    walk_jump(w);
}

// True if there is a header (live or removed) at w->off. A header is written last, so an image cut off by a
// power loss has none and the chain ends there (the next write reuses the space).
// Removed: any magic that is a bit-subset of 'WROM' other than 'WROM' itself (0, and every delete torn by a power cut:
// a delete only clears WROM's bits, and never touches the size word, so the walk can still step over it). A header
// being written goes from erased (0xFFFFFFFF) towards WROM, so a torn one has bits outside WROM: the chain ends there,
// as an erased word does. Only the exact magic is live (served, listed, kept).
static bool walk_node(walk_t *w) {
    if (w->stop || w->off + 16 > ROM_STORE_END) return false;
    const volatile uint32_t *h = (const volatile uint32_t *)(ROM_FLASH_RAW + w->off);
    if ((h[0] & ~WROM_MAGIC) != 0 || (h[1] & 0xffffu) != WROM_VERSION) return false;   // version 1 or once
    uint32_t size = h[2];
    if (size == 0 || size > ROM_STORE_END - w->off - 16 || (size & 3)) return false;
    w->size = size;
    w->crc = h[3];
    w->live = h[0] == WROM_MAGIC;
    w->once = h[1] == WROM_VERSION_ONCE;
    return true;
}

static void walk_next(walk_t *w) {
    w->off += span_of(w->size);
    walk_jump(w);
}

int rom_store_scan(rom_entry_t *e, int max) {
    int n = 0;
    walk_t w;
    for (walk_begin(&w); n < max && walk_node(&w); walk_next(&w)) {
        if (!w.live) continue;   // removed: magic cleared to 0
        rom_entry_t *r = &e[n++];
        memset(r, 0, sizeof *r);
        r->offset = w.off;
        r->size = w.size;
        r->crc32 = w.crc;
        r->once = w.once;
        const uint8_t *p = rom_entry_data(r);
        if (w.size >= 16 && p[0] == 0x11 && (p[1] & 0xf0) == 0x10 && p[2] == 0x4e && p[3] == 0xf9) {
            r->kick = true;
            r->ver = (uint16_t)(p[12] << 8 | p[13]);
            r->rev = (uint16_t)(p[14] << 8 | p[15]);
        }
    }
    return n;
}

uint32_t rom_store_end(void) {
    walk_t w;
    for (walk_begin(&w); walk_node(&w); walk_next(&w)) {}
    return w.off;
}

// True if a live (not removed) image's header is at `off` (and, if check_crc, has this CRC).
static bool live_image(uint32_t off, uint32_t crc, bool check_crc) {
    walk_t w;
    for (walk_begin(&w); w.off <= off && walk_node(&w); walk_next(&w))
        if (w.off == off) return w.live && (!check_crc || w.crc == crc);
    return false;
}

bool rom_store_arrange(const uint32_t *offsets, int n, const rom_entry_t *def) {
    if (n < 0 || n > ROM_STORE_MAX) return false;
    xip_cache_invalidate_all();
    for (int j = 0; j < n; j++) {
        if (!live_image(offsets[j], 0, false)) return false;
        for (int i = 0; i < j; i++) if (offsets[i] == offsets[j]) return false;   // no repeats
    }
    if (def && (!live_image(def->offset, def->crc32, true) || !rom_store_keep(def))) return false;
    settings_t st = settings_now();
    uint32_t sel_off = def ? def->offset : st.sel_off, sel_crc = def ? def->crc32 : st.sel_crc;
    settings_write(sel_off, sel_crc, (rom_role_t)st.role, offsets, n, st.bfrom, st.bto);
    st = settings_now();
    if (st.n != n || st.sel_off != sel_off || st.sel_crc != sel_crc) return false;
    for (int j = 0; j < n; j++) if (st.order[j] != offsets[j]) return false;
    return true;
}

int rom_entry_find(const rom_entry_t *e, int n, uint32_t crc, uint32_t size, const uint32_t *skip, int nskip) {
    for (int i = 0; i < n; i++) {
        if (e[i].crc32 != crc || e[i].size != size) continue;
        bool used = false;
        for (int k = 0; k < nskip && !used; k++) used = skip[k] == e[i].offset;
        if (!used) return i;
    }
    return -1;
}

int rom_store_selected(const rom_entry_t *e, int n) {
    settings_t st = settings_now();
    if (st.sel_off != ~0u)
        for (int i = 0; i < n; i++)
            if (e[i].offset == st.sel_off && e[i].crc32 == st.sel_crc && rom_entry_servable(&e[i])) return i;
    for (int i = 0; i < n; i++)
        if (rom_entry_servable(&e[i])) return i;
    return -1;
}

#ifdef WIFIROM_SIM
extern int wifirom_sim_role_cache;   // per modelled adapter (a 32-bit pair is two of them)
#define role_cache wifirom_sim_role_cache
#else
static int role_cache = -1;
#endif

rom_role_t rom_role(void) {
    if (role_cache < 0) role_cache = (int)settings_now().role;
    return (rom_role_t)role_cache;
}

bool rom_role_reread(void) {
    int before = role_cache;
    role_cache = -1;
    return (int)rom_role() != before && before >= 0;
}

const char *rom_role_name(rom_role_t r) {
    switch (r) {
    case ROM_ROLE_32_HI: return "32-bit pair, high half (D31-D16)";
    case ROM_ROLE_32_LO: return "32-bit pair, low half (D15-D0)";
    default: return "16-bit, whole images";
    }
}

bool rom_store_keep(const rom_entry_t *e) {
    xip_cache_invalidate_all();
    const volatile uint32_t *h = (const volatile uint32_t *)(ROM_FLASH_RAW + e->offset);
    if (e->offset < ROM_STORE_START || e->offset + 16 > ROM_STORE_END || h[0] != WROM_MAGIC || h[3] != e->crc32 ||
        (h[1] & 0xffffu) != WROM_VERSION)
        return false;
    if (h[1] != WROM_VERSION_ONCE) return true;   // kept already
    uint8_t page[FLASH_PAGE_SIZE];
    memset(page, 0xff, sizeof page);
    page[4] = (uint8_t)WROM_VERSION;   // word 1 = 1: only bits 1 -> 0 (0xFFFF0001 -> 0x00000001), no erase
    page[5] = page[6] = page[7] = 0;
    uint32_t irq = save_and_disable_interrupts();
    flash_range_program(e->offset, page, FLASH_PAGE_SIZE);
    restore_interrupts(irq);
    xip_cache_invalidate_all();
    return h[1] == WROM_VERSION;
}

bool rom_store_select(const rom_entry_t *e) {
    if (e->once && !rom_store_keep(e)) return false;   // Make default (and the banner's, the menu's): a kept image
    settings_t st = settings_now();
    if (st.sel_off == e->offset && st.sel_crc == e->crc32) return true;
    settings_write(e->offset, e->crc32, rom_role(), st.order, st.n, st.bfrom, st.bto);
    st = settings_now();
    return st.sel_off == e->offset && st.sel_crc == e->crc32;
}

void rom_settings_set_role(rom_role_t r) {
    settings_t st = settings_now();
    settings_write(st.sel_off, st.sel_crc, r, st.order, st.n, st.bfrom, st.bto);   // the firmware's cached role changes at the next reset
}

bool rom_role_set(rom_role_t r) {
    settings_t st = settings_now();
    settings_write(st.sel_off, st.sel_crc, r, st.order, st.n, st.bfrom, st.bto);
    role_cache = r;
    return settings_now().role == r;
}

// ---- compaction (design at the top of this file)

static void (*on_move)(uint32_t from, uint32_t to);
void rom_store_on_move(void (*fn)(uint32_t from, uint32_t to)) { on_move = fn; }

bool rom_store_compacting(void) { return settings_now().bfrom != NONE; }

// True if ROM_STORE_MAX live images (or more: older firmware didn't stop at the table) are in the store: no add.
bool rom_store_full(void) {
    int n = 0;
    walk_t w;
    for (walk_begin(&w); n < ROM_STORE_MAX && walk_node(&w); walk_next(&w)) n += w.live;
    return n >= ROM_STORE_MAX;
}

bool rom_store_fits(uint32_t size) {
    uint32_t end = rom_store_end();
    return !rom_store_compacting() && size <= ROM_STORE_END && end + 16 + size + FLASH_SECTOR_SIZE <= ROM_STORE_END &&
           !rom_store_full();
}

static void erase_range(uint32_t a, uint32_t len) {
    while (len) {   // 64 KB at a time where aligned (the boot ROM then uses block erases), else 4 KB
        uint32_t n = (a & 0xffffu) == 0 && len >= 0x10000u ? 0x10000u : FLASH_SECTOR_SIZE;
        uint32_t irq = save_and_disable_interrupts();
        flash_range_erase(a, n);
        restore_interrupts(irq);
        a += n;
        len -= n;
    }
    xip_cache_invalidate_all();
}

static void program_page(uint32_t a, const uint8_t *page) {
    uint32_t irq = save_and_disable_interrupts();
    flash_range_program(a, page, FLASH_PAGE_SIZE);
    restore_interrupts(irq);
    xip_cache_invalidate_all();
}

// Programs a header page (words magic, version, size, crc; the rest left erased) and reads it back.
static bool __attribute__((noinline)) write_header(uint32_t off, uint32_t magic, uint32_t version, uint32_t size,
                                                   uint32_t crc) {
    uint32_t page[FLASH_PAGE_SIZE / 4];
    memset(page, 0xff, sizeof page);
    page[0] = magic; page[1] = version; page[2] = size; page[3] = crc;
    program_page(off, (const uint8_t *)page);
    const volatile uint32_t *h = (const volatile uint32_t *)(ROM_FLASH_RAW + off);
    return h[0] == magic && h[1] == version && h[2] == size && h[3] == crc;
}

// Copies the payload of the image at src (size bytes) to dst, page by page through one page of RAM; the header's 16
// bytes stay erased (it goes in last). src and dst are both sector-aligned, so the pages line up. dst is erased.
static void __attribute__((noinline)) copy_payload(uint32_t src, uint32_t dst, uint32_t size) {
    uint8_t buf[FLASH_PAGE_SIZE];
    uint32_t end = 16 + size;
    for (uint32_t pos = 0; pos < end; pos += FLASH_PAGE_SIZE) {
        const volatile uint8_t *from = (const volatile uint8_t *)(ROM_FLASH_RAW + src + pos);
        bool blank = true;
        for (uint32_t i = 0; i < FLASH_PAGE_SIZE; i++) {
            uint32_t at = pos + i;
            buf[i] = at < 16 || at >= end ? 0xff : from[i];
            blank = blank && buf[i] == 0xff;
        }
        if (!blank) program_page(dst + pos, buf);
    }
}

static bool payload_ok(uint32_t off, uint32_t size, uint32_t crc) {
    const volatile uint32_t *w = (const volatile uint32_t *)(ROM_FLASH_RAW + off + 16);
    uint32_t c = 0xffffffffu;
    for (uint32_t i = 0; i < size / 4; i++) c = crc32_step_word(c, w[i]);
    return ~c == crc;
}

static bool in_list(const uint32_t *l, int n, uint32_t v) {
    for (int i = 0; i < n; i++) if (l[i] == v) return true;
    return false;
}

// A compaction settings write: the bridge {bfrom, bto} (NONE: none), and the image at mfrom now at mto (mfrom
// NONE: nothing moved). The menu order is written out whole and live (see the top of the file); a default that
// isn't live is dropped. Everything is read from flash now: a select or arrange in between is kept.
static void __attribute__((noinline)) compact_settings(uint32_t bfrom, uint32_t bto, uint32_t mfrom, uint32_t mto) {
    settings_t st = settings_now();
    uint32_t ord[ROM_STORE_MAX];
    int k = 0;
    for (int j = 0; j < st.n && k < ROM_STORE_MAX; j++) {
        uint32_t o = st.order[j];
        if (live_image(o, 0, false) && !in_list(ord, k, o)) ord[k++] = o;
    }
    walk_t w;
    for (walk_begin(&w); k < ROM_STORE_MAX && walk_node(&w); walk_next(&w))
        if (w.live && !in_list(ord, k, w.off)) ord[k++] = w.off;
    for (int j = 0; j < k; j++) if (mfrom != NONE && ord[j] == mfrom) ord[j] = mto;
    uint32_t sel = st.sel_off;
    if (sel != NONE && !live_image(sel, st.sel_crc, true)) sel = NONE;
    else if (mfrom != NONE && sel == mfrom) sel = mto;
    settings_write(sel, st.sel_crc, (rom_role_t)st.role, ord, k, bfrom, bto);
}

// True if the settings in force hold exactly this bridge (a compaction settings write read back).
static bool bridge_is(uint32_t from, uint32_t to) {
    settings_t st = settings_now();
    return st.bfrom == from && st.bto == to;
}

// Closes a bridge left by a step (finished or cut short): a filler header at its start spanning exactly to its end
// (or, for a bridge to the end, that sector erased: the chain ends there), then settings without it.
bool rom_store_settle(void) {
    settings_t st = settings_now();
    if (st.bfrom == NONE) return true;
    erase_range(st.bfrom, FLASH_SECTOR_SIZE);
    if (st.bto < ROM_STORE_END && !write_header(st.bfrom, 0, WROM_VERSION, st.bto - st.bfrom - 16, 0)) return false;
    compact_settings(NONE, NONE, NONE, NONE);
    return !rom_store_compacting();
}

// Moves the image at src to dst: a SLIDE (dst below it, in the gap before it) or a DETOUR (dst = the end).
static int move_image(uint32_t src, uint32_t dst) {
    const volatile uint32_t *h = (const volatile uint32_t *)(ROM_FLASH_RAW + src);
    uint32_t size = h[2], crc = h[3], span = span_of(size);
    uint32_t version = h[1] == WROM_VERSION_ONCE ? WROM_VERSION_ONCE : WROM_VERSION;   // a once image moves still once
    bool detour = dst > src;
    compact_settings(dst, detour ? ROM_STORE_END : src, NONE, NONE);   // 1. the copy's place out of the chain
    if (!bridge_is(dst, detour ? ROM_STORE_END : src)) return -1;      // didn't take: dst may be in the chain
    erase_range(dst, span);                                            // 2. the copy, header last
    if (detour && dst + span < ROM_STORE_END) erase_range(dst + span, FLASH_SECTOR_SIZE);   // the chain ends after it
    copy_payload(src, dst, size);
    if (!payload_ok(dst, size, crc) || !write_header(dst, WROM_MAGIC, version, size, crc)) {
        rom_store_settle();   // drops the copy
        return -1;
    }
    compact_settings(detour ? src : dst + span, src + span, src, dst);   // 3. switch over: one write
    if (!bridge_is(detour ? src : dst + span, src + span)) {            // didn't take: the old copy is still it
        rom_store_settle();
        return -1;
    }
    if (on_move) on_move(src, dst);
    return rom_store_settle() ? 1 : -1;                                // 4. close the bridge
}

enum { P_DONE, P_SLIDE, P_DETOUR, P_TRIM };

/*
 * The planner, on the live images' offsets and spans in store order and the end: what the next step is, and
 * which image (the index; -1 for a trim) and where to (*to). Shared by the steps (on the store as it is) and
 * rom_store_free (on a model it updates itself).
 */
/*
 * `more`: live images follow the n given (more than the table holds: older firmware didn't stop at
 * ROM_STORE_MAX). The planner then only slides the ones it has into gaps before them; it never detours (the end it
 * would go to is past images it doesn't know) and never trims (that would cut them off).
 */
static int plan_next(const uint32_t *off, const uint32_t *span, int n, bool more, uint32_t end, int *which,
                     uint32_t *to) {
    uint32_t prev = ROM_STORE_START;   // where the previous live image ends: a gap starts here
    for (int i = 0; i < n; i++) {
        *which = i;
        if (off[i] > prev) {
            if (span[i] <= off[i] - prev) { *to = prev; return P_SLIDE; }
            if (!more && end + span[i] <= ROM_STORE_END) { *to = end; return P_DETOUR; }
        }
        prev = off[i] + span[i];   // stuck (or no gap): the next gap after it
    }
    *which = -1;
    *to = prev;
    return !more && end > prev ? P_TRIM : P_DONE;
}

// The live images (offsets, spans) in store order, at most ROM_STORE_MAX, and the end; *more if live ones follow.
static int __attribute__((noinline)) model_load(uint32_t *off, uint32_t *span, uint32_t *end, bool *more) {
    int n = 0;
    walk_t w;
    *more = false;
    for (walk_begin(&w); walk_node(&w); walk_next(&w)) {
        if (!w.live) continue;
        if (n < ROM_STORE_MAX) { off[n] = w.off; span[n] = span_of(w.size); n++; }
        else *more = true;
    }
    *end = w.off;
    return n;
}

#define COMPACT_MAX_STEPS (4 * ROM_STORE_MAX + 4)   // a bound on the planner: never reached in practice

static int __attribute__((noinline)) plan_store(int *which, uint32_t *src, uint32_t *to) {
    uint32_t off[ROM_STORE_MAX], span[ROM_STORE_MAX], end;
    bool more;
    int n = model_load(off, span, &end, &more);
    int k = plan_next(off, span, n, more, end, which, to);
    *src = *which >= 0 ? off[*which] : 0;
    return k;
}

uint32_t rom_store_next_step_bytes(void) {
    if (rom_store_compacting()) return 0;
    int which;
    uint32_t src, to;
    int k = plan_store(&which, &src, &to);
    if (k != P_SLIDE && k != P_DETOUR) return 0;
    return span_of(((const volatile uint32_t *)(ROM_FLASH_RAW + src))[2]);
}

int rom_store_compact_step(void) {
    if (rom_store_compacting()) return rom_store_settle() ? 1 : -1;   // a step cut short: finish or undo it first
    int which;
    uint32_t src, to;
    switch (plan_store(&which, &src, &to)) {
    case P_SLIDE:
    case P_DETOUR:
        return move_image(src, to);
    case P_TRIM:
        compact_settings(NONE, NONE, NONE, NONE);   // no removed image's offset stays named: the end comes back here
        erase_range(to, FLASH_SECTOR_SIZE);
        return 1;
    }
    return 0;
}

bool rom_store_compact(void) {
    for (int i = 0; i < COMPACT_MAX_STEPS; i++) {
        int r = rom_store_compact_step();
        if (r <= 0) return r == 0;
    }
    return true;
}

uint32_t rom_store_free(void) {
    uint32_t off[ROM_STORE_MAX], span[ROM_STORE_MAX], end;
    bool more;
    int n = model_load(off, span, &end, &more);
    if (more || n >= ROM_STORE_MAX) return 0;   // the table is full: no add, whatever room there is
    uint32_t best = end;   // the lowest end on the way: an add stops compacting as soon as it fits
    for (int s = 0; s < COMPACT_MAX_STEPS; s++) {
        int i;
        uint32_t to;
        int k = plan_next(off, span, n, false, end, &i, &to);
        if (k == P_DONE) break;
        if (k == P_SLIDE) off[i] = to;
        else if (k == P_TRIM) end = to;
        else {   // DETOUR: it goes last (swaps: GCC would make a shift into memmove, which the SDK puts in RAM)
            off[i] = to;
            end += span[i];
            for (int m = i; m + 1 < n; m++) {
                uint32_t t = off[m]; off[m] = off[m + 1]; off[m + 1] = t;
                t = span[m]; span[m] = span[m + 1]; span[m + 1] = t;
            }
        }
        if (end < best) best = end;
    }
    return best + 16 + FLASH_SECTOR_SIZE > ROM_STORE_END ? 0 : ROM_STORE_END - best - 16 - FLASH_SECTOR_SIZE;
}

const char *rom_kickstart_name(uint16_t ver, uint16_t rev) {
    switch (ver) {
    case 30: return "Kickstart 1.0";
    case 31: return "Kickstart 1.1";
    case 33: return "Kickstart 1.2";
    case 34: return "Kickstart 1.3";
    case 35: return "Kickstart 1.3";
    case 36: return "Kickstart 2.0";
    case 37: return rev < 200 ? "Kickstart 2.04" : "Kickstart 2.05";
    case 39: return "Kickstart 3.0";
    case 40: return "Kickstart 3.1";
    case 45: return "Kickstart 3.9";
    case 46: return "Kickstart 3.1.4";
    case 47: return rev >= 115 ? "Kickstart 3.2.3" : rev >= 111 ? "Kickstart 3.2.2" : rev >= 102 ? "Kickstart 3.2.1" : "Kickstart 3.2";
    }
    return 0;
}
