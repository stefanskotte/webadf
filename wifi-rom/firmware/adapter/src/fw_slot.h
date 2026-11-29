#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * The adapter's own firmware in two slots (A/B), the RP2350 boot ROM's partition table and try-before-you-buy (TBYB):
 * the main board writes a new romserve into the slot not running, over the link (link.c FW_BEGIN/DATA/END), then asks
 * for a reboot into it on trial (FW_BOOT). The trial image buys itself once it has proven it runs; one that doesn't
 * is reverted by the boot ROM (a TBYB image is never booted again but by a flash-update reboot into it).
 *
 * FLASH below 1 MB (adapter/partitions.json; the store, settings and menu config are unpartitioned, as before):
 *   0x00000-0x01FFF  the partition table (the boot ROM's two table slots)
 *   0x08000-0x7FFFF  slot A (480 KB)          0xF8000-0xFBFFF  free
 *   0x80000-0xF7FFF  slot B (480 KB)          0xFC000-0xFFFFF  menu config A/B, settings A/B (rom_store.h)
 * An image is at most FW_IMAGE_MAX: the slot's last sector stages the image's first sector while it is written.
 *
 * WRITING the idle slot, power-safe at every flash operation (an upload cut short leaves the old firmware booting):
 *   FW_BEGIN erases the slot's first sector (from here the slot holds no image the boot ROM could find: it looks for
 *   an IMAGE_DEF in the first 4 KB) and the stage sector. The image streams in a page at a time, each further sector
 *   erased as the stream reaches it, but its first 4 KB go to the stage sector, not to the slot. FW_END hashes what is
 *   in flash (the stage, then the slot from 4 KB) against FW_BEGIN's SHA-256, checks the image is a TBYB one, and only
 *   then copies the stage into the slot's first sector (last page first) and compares it: the slot becomes an image
 *   with its last write. A TBYB image there boots only through FW_BOOT's flash-update reboot, so even a copy cut short
 *   can't be started by an ordinary power-on.
 *
 * STAGED, then taken at a power-on (proto 7). FW_END, once the slot holds the image, erases the stage sector (its job
 * is done) and programs a marker page there: 'STG1', the size, the SHA-256, a CRC-32 over those, then FW_MARK_TRIES
 * "attempt" words and a "failed" word, all left 0xffffffff. The idle slot is "staged" while that marker is whole, not
 * failed, has an attempt left, AND the slot's first 4 KB holds a TBYB IMAGE_DEF; "reverted" when the same holds but it
 * is failed or every attempt is used. Anything else (no marker, a torn one, an erased or bought image) is nothing.
 *
 * At every boot of the old image, the very start of main (fw_slot_at_boot, before the clock change, the image load or
 * the bus), by how it was reset (fw_rp2350_init: FW_RESET_*):
 *   - a power-on (POR or brown-out, no RUN, no watchdog reason, a normal boot), the idle slot staged: one attempt word
 *     programmed to 0, then a 1 ms flash-update reboot into the slot on trial, as FW_BOOT does: the 68000 is still in
 *     the Amiga's power-on reset and never sees the socket go quiet. An attempt already used means the last try was cut
 *     by a power-off (the trial waits for the first HELLO, and the adapter's main loop: the start-up check, the banner
 *     or the menu can hold it): tried again, at most FW_MARK_TRIES times in all;
 *   - the watchdog (a trial that crashed, hung or couldn't buy: the boot ROM back on this slot; or a reboot into an
 *     image that didn't start) with an attempt used: the "failed" word programmed: a real revert, never tried again;
 *   - anything else (a RUN reset, a debugger's): nothing.
 * Each word goes 1 -> 0 by one page program: a cut leaves it as it was or with some bits cleared, which reads as
 * programmed. So a cut before the reboot uses up the attempt at worst; the attempts can't loop. FW_BOOT uses an attempt
 * the same way. FW_BEGIN's erase of the slot's first sector ends "staged" (no IMAGE_DEF), its stage erase the marker.
 *
 * THE TRIAL (a boot with the boot ROM's "buy pending"): the 8 s watchdog runs, fed by the main loop and by romswitch's
 * follow loop (fw_slot_feed); the image buys itself once it has answered a link HELLO, or after 60 s of serving ROM
 * reads, whichever comes first (fw_slot_poll, from the main loop only: never beside the bus's follow loop). A hang or a
 * crash before that: the watchdog resets it and the boot ROM boots the old slot.
 *
 * THE BUY is done here, not by rom_explicit_buy: the ROM's buy needs a 4 KB work buffer (it rewrites the sector holding
 * the TBYB flag) and the adapter has none (main SRAM is the ROM table being served, the scratch banks and the USB RAM
 * are full). It does what the ROM's does for an unsigned image without a version (the floppy measured it, M8): clears
 * the IMAGE_DEF's TBYB flag (one page programmed over the slot's first sector: programming only clears bits, so no
 * erase and no buffer but a page), then erases the other slot's first sector, so the old image can't be picked again.
 * In that order: a power cut between them leaves two ordinary images, either of which boots. Every erase of a slot's
 * first sector (the buy's, FW_BEGIN's) zeroes the IMAGE_DEF block first (fw_slot_erase_first): a cut inside the erase
 * then leaves no image there, never a startable half-erased one.
 */
#define FW_SLOT_A       0x00008000u
#define FW_SLOT_B       0x00080000u
#define FW_SLOT_LEN     0x00078000u   // 480 KB each
#define FW_STAGE_LEN    0x1000u       // the slot's last sector stages the image's first sector
#define FW_IMAGE_MAX    (FW_SLOT_LEN - FW_STAGE_LEN)   // flash_limit.ld holds romserve to this
#define FW_SLOT_NONE    0xffu         // booted unpartitioned (or from anything but A/B): no update over the link
#define FW_TRIAL_BUY_MS 60000u        // a trial with no HELLO buys after this long serving ROM reads
#define FW_WATCHDOG_MS  8000u
#define FW_BOOT_WAIT_MS 2000u         // FW_BOOT reboots once its answer is read, or after this if it never is

// IMAGE_DEF (boot/picobin.h): the block markers, the IMAGE_TYPE item and its TBYB flag.
#define FW_BLOCK_START  0xffffded3u
#define FW_BLOCK_END    0xab123579u
#define FW_ITEM_TYPE    0x42u
#define FW_ITEM_LAST    0xffu
#define FW_TYPE_TBYB    0x8000u

typedef struct fw_slot {
    uint8_t slot;          // running: 0 A, 1 B, FW_SLOT_NONE
    bool trial;            // booted on trial and not bought yet
    bool reverting;        // the buy failed: the watchdog is no longer fed, the boot ROM goes back to the old slot
    bool hello;            // a HELLO was answered (the trial's proof)
    bool open;             // an upload of the idle slot is open (FW_BEGIN ... FW_END)
    bool ready;            // the idle slot holds an image FW_END checked: FW_BOOT may start it
    bool boot_req;         // FW_BOOT answered: reboot as soon as the answer is read
    bool wd;               // the watchdog is armed (the trial)
    bool served;           // ROM serving seen in the trial, since serving_ms
    uint8_t stage;         // the idle slot: FW_STAGE_NONE, _STAGED, _REVERTED (fw_slot_stage_state, kept current)
    uint8_t reset;         // how this boot came: FW_RESET_* (fw_rp2350_init); bit 7: the switch's reboot was refused
    uint32_t serving_ms;   // when ROM serving was first seen in the trial
    uint32_t boot_req_ms;  // when FW_BOOT was answered
    uint8_t sha[32];       // the open upload's SHA-256 (FW_BEGIN)
} fw_slot_t;
_Static_assert(sizeof(fw_slot_t) <= 52, "fw_slot_t lives in the USB RAM beside the switch state and the link: keep it small");

enum { FW_STAGE_NONE = 0, FW_STAGE_STAGED = 1, FW_STAGE_REVERTED = 2 };
#define FW_MARK_MAGIC  0x31475453u   // 'STG1'
#define FW_MARK_TRIES   3u           // attempts at a switch (each power-on that takes it, FW_BOOT): words at 44, 48, 52
#define FW_MARK_ATTEMPT 44u          // the first attempt word's offset in the marker page
#define FW_MARK_FAILED  (FW_MARK_ATTEMPT + 4u * FW_MARK_TRIES)   // the failed word
enum { FW_RESET_OTHER = 0, FW_RESET_POWER_ON = 1, FW_RESET_WATCHDOG = 2 };
#define FW_RESET_REFUSED 0x80u

// Where slot 0 (A) or 1 (B) starts.
static inline uint32_t fw_slot_off(int slot) { return slot == 0 ? FW_SLOT_A : FW_SLOT_B; }

// Starts the state: partition as the boot ROM booted (boot_info.partition: 0, 1, or anything else), buy_pending its
// TBYB flag. A trial whose image no longer carries the flag (bought already) is not one. The watchdog: started here
// for a trial (fw_hw_watchdog_start).
void fw_slot_init(fw_slot_t *f, int partition, bool buy_pending);

// The staged state of the slot at slot (see above); size, sha and the attempts used (each may be NULL) from its marker
// when not NONE.
int fw_slot_stage_state_n(uint32_t slot, uint32_t *size, uint8_t sha[32], uint32_t *tries);
static inline int fw_slot_stage_state(uint32_t slot, uint32_t *size, uint8_t sha[32]) {
    return fw_slot_stage_state_n(slot, size, sha, NULL);
}
// FW_END's last step: the stage sector erased, the marker for this image programmed and read back: true if staged.
bool fw_slot_stage_mark(uint32_t slot, uint32_t size, const uint8_t sha[32], uint8_t *page);
// An attempt at the switch (FW_BOOT, or a power-on): the marker's next attempt word programmed to 0.
void fw_slot_stage_attempt(uint32_t slot, uint8_t *page);
// At the very start of main, by f->reset (see above): a power-on with the idle slot staged reboots into it on trial (does
// not return on the adapter: true where it would have); a watchdog boot after an attempt marks it failed. Not on a
// trial, not from anything but A/B. Its page buffer is its own (a frame of its own, at the very start of main).
bool fw_slot_at_boot(fw_slot_t *f);
// The buy, from where the main loop can't run (romswitch's follow loop, while the machine is held in reset by the banner
// or the boot menu runs: romserve.c): only once a HELLO has proved the trial.
void fw_slot_buy_early(fw_slot_t *f);

// The idle slot's offset: false if the adapter was not booted from A or B.
bool fw_slot_idle(const fw_slot_t *f, uint32_t *off);

// The IMAGE_TYPE flags of the first IMAGE_DEF block in the n bytes of flash at off (read through ROM_FLASH_RAW), and in
// *at the flash offset of the item's word; -1 if there is no well-formed block with one.
int32_t fw_image_type(uint32_t off, uint32_t n, uint32_t *at);

// SHA-256 of an image in flash written as FW_* writes it: its first min(size, 4 KB) at stage, the rest at slot + 4 KB.
void fw_slot_hash(uint32_t slot, uint32_t stage, uint32_t size, uint8_t out[32]);

// From the main loop (not romswitch's follow loop): feeds the watchdog, buys a trial that has proven itself, and
// reboots after FW_BOOT if the answer was never read. serving: the bus serves an image.
void fw_slot_poll(fw_slot_t *f, uint32_t now_ms, bool serving);
// From romswitch's follow loop (romswitch_busy_ms): feeds the watchdog only.
void fw_slot_feed(fw_slot_t *f);
// The buy itself (fw_slot_poll calls it): true if this boot's image is bought now. Its page buffer is its own.
bool fw_slot_buy(fw_slot_t *f);
// Erases a slot's first sector power-safe: its IMAGE_DEF block's own words are zeroed first, so a cut in either step
// never leaves a startable half-image (see fw_slot.c). page: a 256-byte buffer to use.
void fw_slot_erase_first(uint32_t slot, uint8_t *page);
// FW_BOOT's answer was read: reboot into the idle slot on trial (does not return on the adapter).
void fw_slot_reboot(fw_slot_t *f);

// The adapter's start-up (fw_rp2350.c): reads the boot ROM's boot info and calls fw_slot_init. A boot ROM query, no
// flash access: microseconds, after the bus serves.
void fw_rp2350_init(fw_slot_t *f);
void fw_rp2350_report(const fw_slot_t *f);   // its log lines, once stdio is up


// The hardware underneath (fw_rp2350.c on the adapter; the host tests bring their own).
void fw_hw_watchdog_start(uint32_t ms);
void fw_hw_watchdog_feed(void);
void fw_hw_watchdog_stop(void);
// rom_reboot FLASH_UPDATE into slot_off; returns only if the boot ROM refused it (its code)
int fw_hw_reboot_flash_update(uint32_t slot_off, uint32_t delay_ms);
