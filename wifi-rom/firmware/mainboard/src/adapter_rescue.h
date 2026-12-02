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
 *   - by itself only for an adapter with no bootable install ("blank"): its port's 5 V seen (VSENSE) and the adapter
 *     has not answered one HELLO since then for ADAPTER_RESCUE_SILENT_MS, once per power-on of that port; then over
 *     SWD the flash's first sector (the table's), slot A's and slot B's first sectors are read (adapter_rescue_needed):
 *     the table's sector all 0xFF (never installed, or an install cut short: the table is written last), or a table cut
 *     short (its block's start marker at 0, no end marker), or a whole table with neither slot holding an image block:
 *     installed. A whole table and a slot with an image (a working install), or anything else at flash 0 (an
 *     unpartitioned image, something unknown): not touched (the adapter is reset, as it was silent anyway, and the look
 *     is not repeated until its power goes and comes back).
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

// --- the rescue as a step machine (the board's poll loop steps it: it never holds the loop for long) ---
// Every step is bounded: a few SWD transactions, a block of at most RESCUE_SLICE bytes written or read, one function of
// the boot ROM's table looked up, or one look (one DHCSR read) at a halt or a ROM call under way -- a call starts the
// ROM function and returns, and the next steps poll it (an erase of 128 KB runs for a second or two meanwhile, on the
// adapter). About 1 MHz of SWD (swd_pico.h): a full slice is ~12 ms, the longest step (test_swd.c measures it in
// clock cycles: RESCUE_STEP_MAX_CYCLES).
#define RESCUE_SLICE 1024u              // bytes of SWD writes or reads a step
#define RESCUE_POLL_MS 2u               // a ROM call under way: looked at again this much later
#define RESCUE_STEP_MAX_CYCLES 40000u   // the bound the host test holds every step to (~40 ms at swd_pico's ~1 MHz)

typedef enum {
    RESCUE_INSTALL,   // the web's rescue job: install, whatever is there
    RESCUE_BLANK,     // the blank check alone (adapter_rescue_blank)
    RESCUE_AUTO,      // the automatic rescue: the blank check, then the install only if blank (else RESCUE_ERR_NOT_BLANK)
} rescue_mode_t;

typedef struct {
    rp_t *rp;
    const swd_io_t *io;              // NULL: rp is attached already
    void (*tick)(void *);            // (rp_attach's)
    uint32_t (*now_ms)(void *);
    void *tctx;
    rescue_mode_t mode;
    const uint8_t *img, *pt;
    uint32_t img_len, pt_len, tbyb_word;
    void (*progress)(void *ctx, int pct);
    void *ctx;
    // where it is
    uint8_t phase, after, then;      // the phase; what follows a halt or a run; what follows a list of calls
    uint8_t ncalls, call_i;
    struct { uint16_t fn; uint32_t a[4]; const char *why; } calls[3];
    const char *run_why;             // the run under way: what failed, if it fails
    uint8_t range;                   // erase, program, verify, blank: which range
    uint32_t pos, loaded;            // the range's progress; program: how much of the chunk is in the page buffer
    bool installing;                 // INSTALL, or AUTO once the blank check passed: the writes are next
    bool blank;                      // RESCUE_BLANK's answer: no bootable install (adapter_rescue_needed)
    struct {                         // the blank check's look at each of its three sectors
        bool any;                    // a byte other than 0xFF
        bool start0;                 // the block start marker as the sector's first word
        bool start, end;             // a block start marker anywhere; an end marker after it
    } look[3];
    bool was_halted;
    bool over;
    const char *err;
    uint32_t steps;
} rescue_run_t;

// Begins a rescue (nothing on the wire yet). io: attach first (the step machine's first step); NULL: rp is attached.
// img (TBYB, as carried) is written with its TBYB word (tbyb_word) cleared; progress (may be NULL) at 5, 20, 70, 75,
// 100. The checks that need no SWD (the image's TBYB word, the layout: adapter_rescue_plan_check) are made here: the
// run is then over at once (adapter_rescue_step answers true).
void adapter_rescue_begin(rescue_run_t *s, rp_t *rp, const swd_io_t *io, void (*tick)(void *), uint32_t (*now_ms)(void *),
                          void *tctx, rescue_mode_t mode, const uint8_t *img, uint32_t img_len, uint32_t tbyb_word,
                          const uint8_t *pt, uint32_t pt_len, void (*progress)(void *ctx, int pct), void *ctx);
// One bounded step. True when over (adapter_rescue_err; the caller detaches and, if s->rp->halted was ever true
// (adapter_rescue_halted), resets the adapter). False: step again, at once, or *wait_ms later (a ROM call or a halt
// under way).
bool adapter_rescue_step(rescue_run_t *s, uint32_t *wait_ms);
static inline const char *adapter_rescue_err(const rescue_run_t *s) { return s->err; }
// Whether the adapter's core was halted at any point, or a halt was asked for (it never resumes: a reset boots what is in
// flash).
bool adapter_rescue_halted(const rescue_run_t *s);

// The port's 5 V gone, for sure: RESCUE_POWER_SAMPLES looks in a row, RESCUE_POWER_GAP_US apart, each low (review
// 2026-12-02 item 6: one low ADC sample used to end a rescue as unpowered, skipping the detach and the RUN pulse, and
// left the adapter's core halted). Any look that sees it: false.
#define RESCUE_POWER_SAMPLES 3
#define RESCUE_POWER_GAP_US  1000u
bool adapter_rescue_power_gone(bool (*powered)(void *ctx), void (*wait_us)(void *ctx, uint32_t us), void *ctx);

// The whole install on an attached chip, stepped to its end: halt, the ROM's flash functions, the writes, the
// read-back. NULL when done (the caller resets the chip next), else the error.
const char *adapter_rescue_install(rp_t *r, const uint8_t *img, uint32_t img_len, uint32_t tbyb_word,
                                   const uint8_t *pt, uint32_t pt_len, void (*progress)(void *ctx, int pct),
                                   void *ctx);

// The RP2350's block markers (PICOBIN_BLOCK_MARKER_START/END): a partition table and an IMAGE_DEF are such blocks.
#define ADAPTER_BLOCK_START 0xffffded3u
#define ADAPTER_BLOCK_END   0xab123579u
// The blank check's verdict from its look at the three sectors (pure; [0] the table's, [1] slot A's, [2] slot B's): true
// when the adapter has no bootable install and may be installed by itself. The install writes slot A first and the
// table last (adapter_rescue.c program_ranges), so a cut install leaves the table's sector blank or a table cut short.
bool adapter_rescue_needed(bool t_any, bool t_start0, bool t_whole, bool a_image, bool b_image);

// The blank check on an attached chip, stepped to its end: halts it, readies the flash, and reads the three first
// sectors (the table's, slot A's, slot B's). *blank true when it holds no bootable install (adapter_rescue_needed).
// NULL when it could tell, else the error.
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
