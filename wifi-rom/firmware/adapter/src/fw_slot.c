// The adapter's A/B firmware slots and its trial: see fw_slot.h. Host-tested (sim/test/test_fw.c) against flash_host;
// the boot ROM and watchdog calls are fw_hw_* (fw_rp2350.c on the adapter).
#include "fw_slot.h"

#include <stdio.h>
#include <string.h>
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "pico/platform.h"
#include "rom_store.h"
#include "fw_sha256.h"
#include "crc32.h"

static void program_page(uint32_t addr, const uint8_t *page);
static inline uint32_t raw32(uint32_t off) { return *(const volatile uint32_t *)(ROM_FLASH_RAW + off); }

int32_t fw_image_type(uint32_t off, uint32_t n, uint32_t *at) {
    for (uint32_t p = 0; p + 4 <= n; p += 4) {
        if (raw32(off + p) != FW_BLOCK_START) continue;
        int32_t flags = -1;
        uint32_t item = 0, q = p + 4;
        while (q + 4 <= n) {   // the items: [type][size (words; 16 bits for a 2-byte-size type)][...]
            uint32_t w = raw32(off + q), t = w & 0xff, size = (w >> 8) & (t & 0x80 ? 0xffff : 0xff);
            if (t == FW_ITEM_LAST) {   // LAST, then the link word, then the end marker
                if (q + 12 <= n && raw32(off + q + 8) == FW_BLOCK_END && flags >= 0) {
                    if (at) *at = item;
                    return flags;
                }
                break;
            }
            if (size == 0) break;
            if (t == FW_ITEM_TYPE && flags < 0) { flags = (int32_t)(w >> 16); item = off + q; }
            q += size * 4;
        }
    }
    return -1;
}

void fw_slot_init(fw_slot_t *f, int partition, bool buy_pending) {
    memset(f, 0, sizeof *f);
    f->slot = partition == 0 || partition == 1 ? (uint8_t)partition : FW_SLOT_NONE;
    if (f->slot == FW_SLOT_NONE) return;
    f->stage = (uint8_t)fw_slot_stage_state(fw_slot_off(f->slot ^ 1), NULL, NULL);
    if (!buy_pending) return;
    // The boot ROM says "buy pending", but a flag already cleared (a buy done, then a reboot by flash update into this
    // slot) is no trial: nothing would revert it.
    int32_t t = fw_image_type(fw_slot_off(f->slot), FW_STAGE_LEN, NULL);
    if (t < 0 || !(t & FW_TYPE_TBYB)) return;
    f->trial = true;
    f->wd = true;
    fw_hw_watchdog_start(FW_WATCHDOG_MS);
}

static uint32_t stage_of(uint32_t slot) { return slot + FW_SLOT_LEN - FW_STAGE_LEN; }

static uint32_t attempts_used(uint32_t m) {
    uint32_t n = 0;
    for (uint32_t k = 0; k < FW_MARK_TRIES; k++) n += raw32(m + FW_MARK_ATTEMPT + 4 * k) != 0xffffffffu;
    return n;
}

int fw_slot_stage_state_n(uint32_t slot, uint32_t *size, uint8_t sha[32], uint32_t *tries) {
    uint32_t m = stage_of(slot), w[11];
    for (int i = 0; i < 11; i++) w[i] = raw32(m + 4u * (uint32_t)i);
    if (w[0] != FW_MARK_MAGIC || w[1] == 0 || w[1] > FW_IMAGE_MAX || crc32_update(0, w, 40) != w[10]) return FW_STAGE_NONE;
    int32_t t = fw_image_type(slot, FW_STAGE_LEN, NULL);
    if (t < 0 || !(t & FW_TYPE_TBYB)) return FW_STAGE_NONE;   // erased (FW_BEGIN), bought, or never there
    if (size) *size = w[1];
    if (sha) memcpy(sha, &w[2], 32);
    uint32_t n = attempts_used(m);
    if (tries) *tries = n;
    return raw32(m + FW_MARK_FAILED) == 0xffffffffu && n < FW_MARK_TRIES ? FW_STAGE_STAGED : FW_STAGE_REVERTED;
}

bool fw_slot_stage_mark(uint32_t slot, uint32_t size, const uint8_t sha[32], uint8_t *page) {
    uint32_t m = stage_of(slot), w[11];
    w[0] = FW_MARK_MAGIC;
    w[1] = size;
    memcpy(&w[2], sha, 32);
    w[10] = crc32_update(0, w, 40);
    uint32_t irq = save_and_disable_interrupts();
    flash_range_erase(m, FLASH_SECTOR_SIZE);
    restore_interrupts(irq);
    memset(page, 0xff, FLASH_PAGE_SIZE);
    memcpy(page, w, sizeof w);   // the attempt and failed words stay 0xff
    program_page(m, page);
    uint8_t got[32];
    uint32_t n = 0, tries = 1;
    uint8_t diff = 0;
    bool ok = fw_slot_stage_state_n(slot, &n, got, &tries) == FW_STAGE_STAGED && n == size && tries == 0;
    for (int i = 0; i < 32; i++) diff |= got[i] ^ sha[i];   // (no memcmp: libc's string calls are linked into RAM)
    return ok && !diff;
}

// One word of the marker page programmed to 0 (everything else in the page 0xff: left as it is).
static void mark_word(uint32_t slot, uint32_t at, uint8_t *page) {
    memset(page, 0xff, FLASH_PAGE_SIZE);
    memset(page + at, 0, 4);
    program_page(stage_of(slot), page);
}

void fw_slot_stage_attempt(uint32_t slot, uint8_t *page) {
    uint32_t n = attempts_used(stage_of(slot));
    if (n < FW_MARK_TRIES) mark_word(slot, FW_MARK_ATTEMPT + 4 * n, page);
}

bool fw_slot_at_boot(fw_slot_t *f) {
    uint32_t pagew[FLASH_PAGE_SIZE / 4];   // its own page (a frame of its own: gone before main goes deeper)
    uint8_t *page = (uint8_t *)pagew;
    uint32_t idle, tries = 0;
    if (f->trial || !fw_slot_idle(f, &idle) || f->stage != FW_STAGE_STAGED) return false;
    fw_slot_stage_state_n(idle, NULL, NULL, &tries);
    uint8_t reset = f->reset & 0x7f;
    if (reset == FW_RESET_WATCHDOG && tries) {   // a try that crashed, hung or didn't start: a real revert
        mark_word(idle, FW_MARK_FAILED, page);
        f->stage = FW_STAGE_REVERTED;
        return false;
    }
    if (reset != FW_RESET_POWER_ON) return false;
    fw_slot_stage_attempt(idle, page);   // first: whatever happens next, this try is counted
    f->stage = (uint8_t)fw_slot_stage_state(idle, NULL, NULL);
    fw_hw_reboot_flash_update(idle, 1);
    f->reset |= FW_RESET_REFUSED;   // (only reached on the adapter if the boot ROM refused: the attempt stays used)
    return true;
}

bool fw_slot_idle(const fw_slot_t *f, uint32_t *off) {
    if (f->slot == FW_SLOT_NONE) return false;
    *off = fw_slot_off(f->slot ^ 1);
    return true;
}

void fw_slot_hash(uint32_t slot, uint32_t stage, uint32_t size, uint8_t out[32]) {
    fw_sha256_t s;
    fw_sha256_init(&s);
    uint8_t w[64];   // read a word at a time (the window is uncached: fewer, longer accesses)
    for (uint32_t pos = 0; pos < size;) {
        uint32_t base = pos < FW_STAGE_LEN ? stage : slot, k = size - pos < sizeof w ? size - pos : sizeof w;
        if (pos < FW_STAGE_LEN && pos + k > FW_STAGE_LEN) k = FW_STAGE_LEN - pos;
        for (uint32_t i = 0; i < k; i += 4) {
            uint32_t v = raw32(base + pos + i);
            w[i] = (uint8_t)v; w[i + 1] = (uint8_t)(v >> 8); w[i + 2] = (uint8_t)(v >> 16); w[i + 3] = (uint8_t)(v >> 24);
        }
        fw_sha256_update(&s, w, k);
        pos += k;
    }
    fw_sha256_final(&s, out);
}

void fw_slot_feed(fw_slot_t *f) {
    if (f && f->wd && !f->reverting) fw_hw_watchdog_feed();
}

static void program_page(uint32_t addr, const uint8_t *page) {
    uint32_t irq = save_and_disable_interrupts();
    flash_range_program(addr, page, FLASH_PAGE_SIZE);
    restore_interrupts(irq);
}

// Where the block whose start marker is at off + p ends (just past its end marker), within the n bytes at off; p + 4
// (the marker word alone) if it isn't a well-formed block.
static uint32_t block_end(uint32_t off, uint32_t p, uint32_t n) {
    for (uint32_t q = p + 4; q + 4 <= n;) {
        uint32_t w = raw32(off + q), t = w & 0xff, size = (w >> 8) & (t & 0x80 ? 0xffff : 0xff);
        if (t == FW_ITEM_LAST) return q + 12 <= n && raw32(off + q + 8) == FW_BLOCK_END ? q + 12 : p + 4;
        if (size == 0) break;
        q += size * 4;
    }
    return p + 4;
}

void fw_slot_erase_first(uint32_t slot, uint8_t *page) {
    // 1. Invalidate: each IMAGE_DEF block in the first sector (its own words only: from the start marker 0xffffded3,
    //    PICOBIN_BLOCK_MARKER_START, through the end marker 0xab123579) is programmed to zeros, with 0xff everywhere
    //    else in the page, so nothing around it (the vectors, the binary info header, the reset handler after it in
    //    crt0) can change. The boot ROM finds an IMAGE_DEF only by searching the first 4 KB for the start marker word,
    //    then walking the items (each with its size) to a LAST item and checking the end marker after the link word;
    //    a block with any of those broken is ignored, and with no block the slot holds no image.
    //    A page program writes the page's bytes in address order, and the block starts with its marker: a cut in it
    //    leaves either the block (and the image) whole, having stopped before the marker's first byte, or the marker
    //    with some bits cleared (no longer the marker: no block). A cut further in leaves the marker zero as well.
    //    A block crossing into the next page: its first page (the marker) goes first.
    // 2. Erase the sector. Without step 1 a cut in the middle of the erase could leave the block whole over a
    //    half-erased vector table: an image the boot ROM would start (there is no hash to reject it), faulting at every
    //    power-on with no watchdog to revert it. After step 1 the block reads zero (or, where the erase has reached,
    //    0xff): never the marker again.
    for (uint32_t p = 0; p + 4 <= FLASH_SECTOR_SIZE; p += 4) {
        if (raw32(slot + p) != FW_BLOCK_START) continue;
        uint32_t e = block_end(slot, p, FLASH_SECTOR_SIZE);
        for (uint32_t pg = p & ~(FLASH_PAGE_SIZE - 1); pg < e; pg += FLASH_PAGE_SIZE) {
            memset(page, 0xff, FLASH_PAGE_SIZE);
            for (uint32_t i = pg < p ? p : pg; i < e && i < pg + FLASH_PAGE_SIZE; i++) page[i - pg] = 0;
            program_page(slot + pg, page);
        }
        p = e - 4;   // (the next block, if any, after this one)
    }
    uint32_t irq = save_and_disable_interrupts();
    flash_range_erase(slot, FLASH_SECTOR_SIZE);
    restore_interrupts(irq);
}

bool fw_slot_buy(fw_slot_t *f) {
    if (!f->trial) return true;
    // A page buffer of its own, on the stack: the buy runs from the main loop (fw_slot_poll) and from romswitch's follow
    // loop while the banner is armed or the menu runs (romswitch_busy_ms, fw_slot_buy_early): measured with
    // -fstack-usage, main 72 + romswitch_poll 32 + poll_core 56 + romswitch_busy_ms 8 + fw_slot_buy 296 +
    // fw_slot_erase_first 56 + the SDK's flash_range_erase/program and the boot ROM's flash calls (see the report) stays
    // well under core 0's 2304-byte stack. It never waits for the link's page (a ROM upload left open would otherwise hold it off past a power cycle).
    uint32_t pagew[FLASH_PAGE_SIZE / 4];
    uint8_t *page = (uint8_t *)pagew;
    uint32_t me = fw_slot_off(f->slot), item;
    int32_t t = fw_image_type(me, FW_STAGE_LEN, &item);
    if (t >= 0 && (t & FW_TYPE_TBYB)) {
        // The flags are the item word's top half: TBYB is bit 7 of its last byte. Programmed to 0 over what is there
        // (every other byte of the page 0xff: left as it is).
        uint32_t flag = item + 3, pg = flag & ~(FLASH_PAGE_SIZE - 1);
        memset(page, 0xff, FLASH_PAGE_SIZE);
        page[flag - pg] = (uint8_t)(*(const volatile uint8_t *)(ROM_FLASH_RAW + flag) & 0x7f);
        program_page(pg, page);
        t = fw_image_type(me, FW_STAGE_LEN, NULL);
    }
    if (t < 0 || (t & FW_TYPE_TBYB)) {
        printf("fw        trial: the buy did not program: back to the old firmware\n");
        f->reverting = true;   // the watchdog is no longer fed: the boot ROM boots the old slot
        return false;
    }
    // Bought: the old slot's image goes (its first sector: the boot ROM finds no IMAGE_DEF there), so it can't win.
    fw_slot_erase_first(fw_slot_off(f->slot ^ 1), page);
    f->trial = false;
    f->ready = false;   // (an image there was the old one)
    f->stage = FW_STAGE_NONE;
    f->wd = false;
    fw_hw_watchdog_stop();
    printf("fw        trial over: slot %c bought (%s)\n", "AB"[f->slot], f->hello ? "a HELLO answered" : "60 s serving");
    return true;
}

void fw_slot_reboot(fw_slot_t *f) {
    uint32_t off;
    if (!f->boot_req || !fw_slot_idle(f, &off)) return;
    f->boot_req = false;
    printf("fw        rebooting into slot %c on trial\n", "AB"[f->slot ^ 1]);
    fw_hw_reboot_flash_update(off, 10);
}

void fw_slot_buy_early(fw_slot_t *f) {
    if (f && f->trial && !f->reverting && f->hello) fw_slot_buy(f);
}

void fw_slot_poll(fw_slot_t *f, uint32_t now_ms, bool serving) {
    if (!f) return;
    fw_slot_feed(f);
    if (f->boot_req && now_ms - f->boot_req_ms >= FW_BOOT_WAIT_MS) fw_slot_reboot(f);
    if (!f->trial || f->reverting) return;
    if (serving && !f->served) { f->served = true; f->serving_ms = now_ms; }
    bool proven = f->hello || (f->served && now_ms - f->serving_ms >= FW_TRIAL_BUY_MS);
    if (proven) fw_slot_buy(f);
}
