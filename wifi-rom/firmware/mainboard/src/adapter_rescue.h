#pragma once
/*
 * The adapter rescue: a board with SWD wires to its ROM adapters (rev D of the combined board) writes an adapter's
 * firmware over SWD itself, as tools/swd.sh install does from a PC through a debug probe -- the partition table at
 * flash 0, a blank sector at 0x1000, the non-TBYB romserve in slot A, slot B's first sector blank -- and nothing at or
 * above ADAPTER_PROTECT (the boot menu's settings, the adapter's settings and the ROM image store are never touched).
 * Then a reset (the adapter's RUN) boots slot A. The image is the one the board carries for the link updates
 * (adapter_fw.h, romserve.bin, TBYB) with its IMAGE_TYPE TBYB flag cleared on the way: exactly romserve_install.bin,
 * which the build proves (tools/gen_adapter_rescue.py).
 *
 * When (the safety gates):
 *   - on demand only: the web's "Rescue adapter" (the ROM job `rescue {port}`), which the person asks for knowing the
 *     Amiga needs a reset after it; any adapter that is powered, blank or not;
 *   - by itself only for a BLANK adapter: its port's 5 V seen (VSENSE) and the adapter has not answered one HELLO since
 *     then for ADAPTER_RESCUE_SILENT_MS, once per power-on of that port; then over SWD, every byte of the flash's
 *     first sector, slot A's and slot B's first sectors reads 0xFF. Anything else written there: not touched (the
 *     adapter is reset, as it was silent anyway, and the look is not repeated until its power goes and comes back).
 *   - never without the port's 5 V (an unpowered adapter must not be fed through its pins), never on a board without
 *     SWD wires to that port (the PIM726 trial has none).
 *
 * The SWD itself is swd_rp2350.h (the RP2350's boot ROM flash functions, called over SWD), the wire swd_wire.h; the
 * pins and the reset are the board's (rom_combo.c on the combined board). Host-tested: test/test_swd.c.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "swd_rp2350.h"

// The adapter's flash layout (adapter/partitions.json, adapter/src/fw_slot.h, tools/swd.sh): where the rescue writes.
#define ADAPTER_PT_OFF     0x00000u   // the partition table (romserve_pt.bin, < 4 KB)
#define ADAPTER_PT2_OFF    0x01000u   // the table's second sector: blanked
#define ADAPTER_SLOT_A     0x08000u
#define ADAPTER_SLOT_B     0x80000u
#define ADAPTER_IMAGE_MAX  0x77000u   // a slot (480 KB) less its stage sector (fw_slot.h FW_IMAGE_MAX)
#define ADAPTER_PROTECT    0xFC000u   // menu config A/B, settings A/B, and (in the store's own range) the images
#define ADAPTER_TYPE_TBYB  0x80000000u   // the IMAGE_TYPE item word's TBYB flag (flags 0x8000 in its top half)

#define ADAPTER_RESCUE_SILENT_MS 20000u   // powered, not one HELLO answered: then a blank check (by itself)

// The data the build carries (generated adapter_rescue_fw.c, rev D builds): the table, and the TBYB word's offset in
// adapter_fw.
extern const uint8_t adapter_rescue_pt[];
extern const uint32_t adapter_rescue_pt_len;
extern const uint32_t adapter_rescue_tbyb_word;

// The IMAGE_TYPE item word in an image's first 4 KB (the first IMAGE_DEF block, as the boot ROM and the adapter's
// fw_image_type find it): its byte offset, and its flags (the word's top half). False when there is none.
bool adapter_image_type(const uint8_t *img, uint32_t n, uint32_t *word_off, uint16_t *flags);

// The install's ranges, checked: pt_len 1..4096, img_len 1..ADAPTER_IMAGE_MAX, every write below ADAPTER_PROTECT.
// NULL when it may go ahead, else why not.
const char *adapter_rescue_plan_check(uint32_t img_len, uint32_t pt_len);

// What the rescue found and did, in the job's words (NULL: done).
#define RESCUE_ERR_NO_SWD     "this board has no SWD to that adapter"
#define RESCUE_ERR_UNPOWERED  "adapter not powered"
#define RESCUE_ERR_NOT_BLANK  "not blank"   // (the automatic rescue only: an adapter with firmware is left alone)

// The whole install on an attached chip: halt, the ROM's flash functions, the writes, the read-back. img (TBYB, as
// carried) is written with its TBYB word (tbyb_word) cleared. progress (may be NULL) after each step, 0-100.
// NULL when done (the caller resets the chip next), else the error.
const char *adapter_rescue_install(rp_t *r, const uint8_t *img, uint32_t img_len, uint32_t tbyb_word,
                                   const uint8_t *pt, uint32_t pt_len, void (*progress)(void *ctx, int pct),
                                   void *ctx);

// The blank check on an attached chip: halts it, readies the flash, and reads the three first sectors (the table's,
// slot A's, slot B's). *blank true when every byte is 0xFF. NULL when it could tell, else the error.
const char *adapter_rescue_blank(rp_t *r, bool *blank);

// The automatic rescue's gate, per port (pure): fed every look at the port. True once: check this adapter now.
typedef struct {
    bool powered;          // the 5 V seen at the last look
    bool answered;         // a HELLO answered since the 5 V came
    bool tried;            // checked (or rescued) since the 5 V came
    uint32_t since_ms;     // when the 5 V came
} rescue_gate_t;
void rescue_gate_init(rescue_gate_t *g);
bool rescue_gate_step(rescue_gate_t *g, bool powered, bool hello_ok, uint32_t now_ms);
