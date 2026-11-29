#pragma once
#include <stdbool.h>
#include <stdint.h>

/*
 * The adapter's image store: Kickstart images stacked in flash from 1 MB up, each a 'WROM' container
 * (INTEGRATION.md) starting on a 4 KB sector, any size, until the first erased sector or the end of
 * flash. No fixed slots: a 256 KB image takes 260 KB, a 1 MB one 1 MB + 4 KB.
 *
 * The chosen image is kept in the settings just below the store (two sectors, A/B), as its flash offset
 * and CRC, so adding or removing other images never changes which one boots. The settings also hold this
 * adapter's role (rom_role_t) and the menu order (rom_store_order).
 */
#define ROM_STORE_START   0x00100000u
#define ROM_STORE_END     (16u * 1024u * 1024u)
#define ROM_STORE_ALIGN   0x1000u
#define ROM_SELECT_OFFSET 0x000FF000u   // settings sector B (and the old single-sector format)
#define ROM_SETTINGS_A    0x000FE000u   // settings sector A
/*
 * The boot menu's config (menu_config.c): two more sectors, A/B like the settings, just below them. The store above
 * 1 MB is a chain from ROM_STORE_START to its end, so nothing fixed can go inside it; the settings hold
 * 0xFE000-0xFFFFF; the firmware is written from 0 up (romserve is ~70 KB). So the two sectors under the settings:
 * the firmware keeps 0-0xFBFFF (1008 KB), and the menu config never touches an image or the settings.
 */
#define ROM_MENU_A        0x000FC000u   // flash_limit.ld: the romserve link fails if the firmware reaches it
#define ROM_MENU_B        0x000FD000u
#define ROM_STORE_MAX     32  // a 16 MB flash holds about 29 x 512 KB
/*
 * Where the store, the settings and the menu config are READ: the untranslated, uncached flash window. The firmware
 * runs from an A/B slot of the partition table (fw_slot.h), and the boot ROM's address translation maps only that slot
 * at XIP_BASE: a read of XIP_BASE + 1 MB would land in the slot (or fault past its end), not on the store. This window
 * reads physical flash offsets whatever was booted (and the same bytes as XIP_BASE on an unpartitioned board). Being
 * uncached, nothing needs flushing after a write; sequential reads (an image's copy into the table) still stream, the
 * QMI appending each access to the transfer it has open (M0_TIMING.COOLDOWN). Writes take physical offsets anyway.
 */
#define ROM_FLASH_RAW     XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE

typedef struct rom_entry {
    uint32_t offset;   // of the WROM header, from the start of flash
    uint32_t size;     // payload bytes
    uint32_t crc32;    // from the header
    uint16_t ver, rev; // Kickstart version.revision (bytes 12-15), if it looks like a Kickstart
    bool kick;         // starts like a Kickstart: $111x then JMP
    bool once;         // a once image (header word 1 = WROM_VERSION_ONCE): deleted at the next reset or power-on
} rom_entry_t;
// The flag sits in the struct's padding: romswitch_t (USB RAM, full) holds ROM_STORE_MAX of these.
_Static_assert(sizeof(rom_entry_t) == 20, "rom_entry_t must not grow");

// Fills e[] with the images in flash, in store order. Returns how many.
int rom_store_scan(rom_entry_t *e, int max);

/*
 * The menu order: one order for the link's LIST, the banner's stepping and 1-9 keys, and "ROM n of m".
 * rom_store_order sorts scanned entries into it in place: the images named in the settings first, in
 * their order, then the rest in store order (so an image added later comes last). Returns n. Every
 * scan whose indices anyone sees (romswitch, the link) is followed by it, so an index is a menu position.
 */
int rom_store_order(rom_entry_t *e, int n);
// (A once image is never placed by the settings' order, even if named there: it lists after the named ones.)
int rom_store_order_len(void);   // how many images the settings name (0 = store order)
// Saves the menu order (offsets of live images, no repeats, n <= ROM_STORE_MAX) and, if def, the default:
// one settings write. False, with nothing written, if an offset or def isn't a live image.
bool rom_store_arrange(const uint32_t *offsets, int n, const rom_entry_t *def);
// The first of e[0..n) with this {crc, size} whose offset isn't in skip[0..nskip), or -1. ARRANGE resolves each
// named image with the offsets already named as skip, so two copies of one image can both be named.
int rom_entry_find(const rom_entry_t *e, int n, uint32_t crc, uint32_t size, const uint32_t *skip, int nskip);

/*
 * Which part of the data bus this adapter drives. A 16-bit machine (A500, A600, A2000) has one adapter
 * serving whole images. A 32-bit machine (A1200, A3000, A4000) has two, each serving one 16-bit half of
 * every longword: HI = D31-D16, LO = D15-D0. The role is a setting, not wiring: if a pair is fitted the
 * other way round, `swd.sh swap` fixes it, and the adapters also swap by themselves after a boot that
 * dies at the reset vectors (romswitch.c).
 */
typedef enum { ROM_ROLE_16 = 0, ROM_ROLE_32_HI = 1, ROM_ROLE_32_LO = 2 } rom_role_t;
rom_role_t rom_role(void);                 // as last read from flash (see rom_role_reread)
bool rom_role_reread(void);                // reads it again; true if it changed (e.g. swd.sh swap)
bool rom_role_set(rom_role_t r);           // saves it and uses it now (the auto-repair)
void rom_settings_set_role(rom_role_t r);  // saves it for the next reset (the link, like swd.sh role)
const char *rom_role_name(rom_role_t r);   // "16-bit", "32-bit high half", ...
static inline bool rom_role_is_32(rom_role_t r) { return r == ROM_ROLE_32_HI || r == ROM_ROLE_32_LO; }

// Images this adapter can serve in its role: 256 or 512 KB alone; 512 KB or 1 MB as half of a pair.
static inline bool rom_entry_servable(const rom_entry_t *e) {
    if (rom_role_is_32(rom_role())) return e->size == 512u * 1024u || e->size == 1024u * 1024u;
    return e->size == 256u * 1024u || e->size == 512u * 1024u;
}

// The payload as the 68000 sees it (big-endian), memory-mapped through XIP.
const uint8_t *rom_entry_data(const rom_entry_t *e);
static inline uint16_t rom_entry_word(const rom_entry_t *e, uint32_t idx) {
    const uint8_t *p = rom_entry_data(e) + 2 * (idx % (e->size / 2));
    return (uint16_t)(p[0] << 8 | p[1]);
}

// Copies payload bytes [pos, pos+len) of a live image (never its header) to out, byte by byte (out may be in
// device memory). False, copying nothing, if e is NULL, len > ROM_READ_MAX or the range isn't inside the image.
// Reads flash through XIP; never touches the table being served.
#define ROM_READ_MAX 512u   // what the link's 600-byte answer buffer (USB RAM budget) can carry
bool rom_store_read(const rom_entry_t *e, uint32_t pos, uint32_t len, uint8_t *out);

// Which image boots. Returns the index into e[] of the selected one, or of the first servable image
// if nothing valid is selected, or -1 if none can be served.
int rom_store_selected(const rom_entry_t *e, int n);
// Remembers e as the image to boot (erases and writes one sector; safe while serving). A once image is kept first.
bool rom_store_select(const rom_entry_t *e);
// Makes a once image a kept one: its header word 1 programmed to WROM_VERSION (one program, no erase). True if e is
// kept now (also when it was already); false, writing nothing, if no live image with e's CRC is at e's offset.
bool rom_store_keep(const rom_entry_t *e);

// The flash offset just past the last image (deleted ones included): where the next one goes.
uint32_t rom_store_end(void);
// Deletes an image: its magic word is cleared to 0 (one program, no erase; the scan skips it). The space comes
// back with the next compaction. The same program turns a once image's version word to 1: a removed image as older
// firmware and swd.sh know it.
bool rom_store_delete(const rom_entry_t *e);

/*
 * Compaction: makes removed images' space usable again by moving the live images down over it, power-safe at
 * every flash operation (the design is at the top of rom_store.c). Each step is one move (an image copied, header
 * last, CRC checked, then switched over in one settings write) or one trim of the end; a 1 MB move takes a few
 * seconds. Images keep their menu order and the default stays the default; the table being served is never
 * touched.
 */
// The largest image an add can take now or after a compaction (what rom_store_fits would then accept); 0 when the
// table is full (rom_store_full).
uint32_t rom_store_free(void);
// True if an add of `size` payload bytes fits at rom_store_end() now (and no compaction is half done, and the table
// isn't full).
bool rom_store_fits(uint32_t size);
// True if ROM_STORE_MAX live images are in the store (or more, left by older firmware): an add is refused (WRITE_BEGIN
// answers "no space"), as a scan would never list it. Compaction never moves or trims past images beyond the table.
bool rom_store_full(void);
// True if a compaction step was cut short (a power loss): the next step finishes or undoes it.
bool rom_store_compacting(void);
// One step: 1 if it did something (call again), 0 if there is nothing left to do, -1 if it failed (a flash
// write that didn't verify, or a damaged image that can't be copied): the store is still whole.
int rom_store_compact_step(void);
// How many bytes the next step copies (0 for one that copies nothing: a trim, closing a bridge, nothing to do).
// What a caller with a deadline uses to decide whether to start it.
uint32_t rom_store_next_step_bytes(void);
// Closes a compaction step cut short (rom_store_compacting), as the next step would: true if the store is settled.
// No image moves (no on-move call); a few erases and programs. Called at start-up and by WRITE_BEGIN.
bool rom_store_settle(void);
// Steps until nothing is left to do. False if a step failed.
bool rom_store_compact(void);
// Called right after an image has moved (from -> to, its header offsets), before anything else runs: whoever
// remembers images by offset (romswitch's serving_offset) follows it. NULL for none.
void rom_store_on_move(void (*fn)(uint32_t from, uint32_t to));

// CRC check of the payload against the header.
bool rom_entry_crc_ok(const rom_entry_t *e);

// "Kickstart 3.1" etc. from the version, or NULL if unknown.
const char *rom_kickstart_name(uint16_t ver, uint16_t rev);
