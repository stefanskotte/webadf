// The adapter rescue over SWD: see adapter_rescue.h.
#include "adapter_rescue.h"

#include <string.h>

#define BLOCK_START 0xFFFFDED3u
#define BLOCK_END   0xAB123579u
#define ITEM_TYPE   0x42u
#define ITEM_LAST   0xFFu

static uint32_t rd32(const uint8_t *b, uint32_t off) {
    uint32_t w;
    memcpy(&w, b + off, 4);
    return w;
}

bool adapter_image_type(const uint8_t *img, uint32_t n, uint32_t *word_off, uint16_t *flags) {
    if (n > 4096u) n = 4096u;
    for (uint32_t p = 0; p + 4u <= n; p += 4u) {
        if (rd32(img, p) != BLOCK_START) continue;
        int32_t fl = -1;
        uint32_t item = 0, q = p + 4u;
        while (q + 4u <= n) {   // the items: [type][size in words (16 bits for a 2-byte-size type)][...]
            const uint32_t w = rd32(img, q), t = w & 0xFFu, size = (w >> 8) & (t & 0x80u ? 0xFFFFu : 0xFFu);
            if (t == ITEM_LAST) {   // LAST, the link word, then the end marker
                if (q + 12u <= n && rd32(img, q + 8u) == BLOCK_END && fl >= 0) {
                    *word_off = item;
                    *flags = (uint16_t)fl;
                    return true;
                }
                break;
            }
            if (size == 0) break;
            if (t == ITEM_TYPE && fl < 0) { fl = (int32_t)(w >> 16); item = q; }
            q += size * 4u;
        }
    }
    return false;
}

const char *adapter_rescue_plan_check(uint32_t img_len, uint32_t pt_len) {
    if (pt_len == 0 || pt_len > RP_FLASH_SECTOR) return "the partition table does not fit its sector";
    if (img_len == 0 || img_len > ADAPTER_IMAGE_MAX) return "the adapter image does not fit slot A";
    // (constants, but checked here so a layout change cannot walk a write into the store)
    if (ADAPTER_PT2_OFF + RP_FLASH_SECTOR > ADAPTER_SLOT_A) return "the layout overlaps";
    if (ADAPTER_SLOT_A + ADAPTER_IMAGE_MAX > ADAPTER_SLOT_B) return "the layout overlaps";
    if (ADAPTER_SLOT_B + RP_FLASH_SECTOR > ADAPTER_PROTECT) return "the layout reaches the store";
    return NULL;
}

static uint32_t round_sector(uint32_t n) { return (n + RP_FLASH_SECTOR - 1u) & ~(RP_FLASH_SECTOR - 1u); }

static const char *why(rp_t *r, const char *dflt) { return r->why ? r->why : dflt; }

const char *adapter_rescue_install(rp_t *r, const uint8_t *img, uint32_t img_len, uint32_t tbyb_word,
                                   const uint8_t *pt, uint32_t pt_len, void (*progress)(void *ctx, int pct),
                                   void *ctx) {
    const char *bad = adapter_rescue_plan_check(img_len, pt_len);
    if (bad) return bad;
    // The word to clear must be the image's IMAGE_TYPE item, and it must say TBYB (the carried update image).
    uint32_t off;
    uint16_t flags;
    if (!adapter_image_type(img, img_len, &off, &flags) || off != tbyb_word || !(flags & 0x8000u))
        return "the carried adapter image is not the TBYB update build";
#define STEP(pct) do { if (progress) progress(ctx, pct); } while (0)
    if (!r->halted && rp_halt(r)) return why(r, "halt failed");
    if (rp_flash_prepare(r)) return why(r, "flash setup failed");
    STEP(5);
    // The table's two sectors, slot A's sectors for the image, slot B's first: the same set swd.sh install erases.
    if (rp_flash_erase(r, ADAPTER_PT_OFF, 2u * RP_FLASH_SECTOR)) return why(r, "erase failed");
    if (rp_flash_erase(r, ADAPTER_SLOT_A, round_sector(img_len))) return why(r, "erase failed");
    if (rp_flash_erase(r, ADAPTER_SLOT_B, RP_FLASH_SECTOR)) return why(r, "erase failed");
    STEP(20);
    // Slot A first, the table last: a cut before the table leaves no table (the boot ROM then boots flash 0 as
    // unpartitioned, which holds nothing: still blank, and the rescue runs again at the next power-on).
    if (rp_flash_program(r, ADAPTER_SLOT_A, img, img_len, tbyb_word, ADAPTER_TYPE_TBYB)) return why(r, "write failed");
    STEP(70);
    if (rp_flash_program(r, ADAPTER_PT_OFF, pt, pt_len, UINT32_MAX, 0)) return why(r, "write failed");
    if (rp_flash_done(r)) return why(r, "flash finish failed");
    STEP(75);
    if (rp_flash_verify(r, ADAPTER_PT_OFF, pt, pt_len, UINT32_MAX, 0) ||
        rp_flash_verify(r, ADAPTER_PT2_OFF, NULL, RP_FLASH_SECTOR, UINT32_MAX, 0) ||
        rp_flash_verify(r, ADAPTER_SLOT_A, img, img_len, tbyb_word, ADAPTER_TYPE_TBYB) ||
        rp_flash_verify(r, ADAPTER_SLOT_B, NULL, RP_FLASH_SECTOR, UINT32_MAX, 0))
        return why(r, "the read-back failed");
    STEP(100);
#undef STEP
    return NULL;
}

const char *adapter_rescue_blank(rp_t *r, bool *blank) {
    *blank = false;
    if (!r->halted && rp_halt(r)) return why(r, "halt failed");
    if (rp_flash_prepare(r) || rp_flash_done(r)) return why(r, "flash setup failed");
    static const uint32_t at[3] = {ADAPTER_PT_OFF, ADAPTER_SLOT_A, ADAPTER_SLOT_B};
    for (int i = 0; i < 3; i++) {
        uint32_t w[64];
        for (uint32_t o = 0; o < RP_FLASH_SECTOR; o += sizeof w) {
            if (rp_read(r, RP_XIP_RAW + at[i] + o, w, 64)) return why(r, "the flash read failed");
            for (int k = 0; k < 64; k++)
                if (w[k] != 0xFFFFFFFFu) return NULL;   // something there: not blank
        }
    }
    *blank = true;
    return NULL;
}

void rescue_gate_init(rescue_gate_t *g) { memset(g, 0, sizeof *g); }

bool rescue_gate_step(rescue_gate_t *g, bool powered, bool hello_ok, uint32_t now_ms) {
    if (!powered) {   // gone: everything starts again when it comes back
        rescue_gate_init(g);
        return false;
    }
    if (!g->powered) {
        g->powered = true;
        g->since_ms = now_ms;
    }
    if (hello_ok) g->answered = true;
    if (g->answered || g->tried) return false;
    if (now_ms - g->since_ms < ADAPTER_RESCUE_SILENT_MS) return false;
    g->tried = true;
    return true;
}
