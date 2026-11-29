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
    if (f->slot == FW_SLOT_NONE || !buy_pending) return;
    // The boot ROM says "buy pending", but a flag already cleared (a buy done, then a reboot by flash update into this
    // slot) is no trial: nothing would revert it.
    int32_t t = fw_image_type(fw_slot_off(f->slot), FW_STAGE_LEN, NULL);
    if (t < 0 || !(t & FW_TYPE_TBYB)) return;
    f->trial = true;
    f->wd = true;
    fw_hw_watchdog_start(FW_WATCHDOG_MS);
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

void fw_slot_erase_first(uint32_t slot, uint8_t *page) {
    // 1. Invalidate: every page of the first sector that holds a block start marker is programmed to all zeros. The boot
    //    ROM finds an IMAGE_DEF only by searching the first 4 KB for that marker word (0xffffded3, PICOBIN_BLOCK_MARKER_
    //    START), then the items and the end marker after it; with the marker 0 there is no block at all, so the slot
    //    holds no image whatever the rest of it says. A program only clears bits: a cut in it leaves the marker either
    //    as it was (the image whole) or with some bits cleared (no longer the marker). Zeroing the whole page, not just
    //    the word, means a torn erase after it would have to bring back every byte of the page (marker, items, end
    //    marker) to make a block appear again.
    // 2. Erase the sector. Without step 1 a cut in the middle of the erase could leave the block whole over a
    //    half-erased vector table: an image the boot ROM would start (there is no hash to reject it), faulting at every
    //    power-on with no watchdog to revert it.
    for (uint32_t p = 0; p < FLASH_SECTOR_SIZE; p += 4) {
        if (raw32(slot + p) != FW_BLOCK_START) continue;
        uint32_t pg = p & ~(FLASH_PAGE_SIZE - 1);
        memset(page, 0, FLASH_PAGE_SIZE);
        program_page(slot + pg, page);
        p = pg + FLASH_PAGE_SIZE - 4;   // (that page is done)
    }
    uint32_t irq = save_and_disable_interrupts();
    flash_range_erase(slot, FLASH_SECTOR_SIZE);
    restore_interrupts(irq);
}

bool fw_slot_buy(fw_slot_t *f) {
    if (!f->trial) return true;
    // A page buffer of its own, on the stack: the buy runs only from the main loop (fw_slot_poll), a few frames deep,
    // so it never waits for the link's page (a ROM upload left open would otherwise hold it off past a power cycle).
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
    fw_hw_reboot_flash_update(off);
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
