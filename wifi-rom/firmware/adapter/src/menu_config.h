#pragma once
#include <stdbool.h>
#include <stdint.h>

/*
 * The boot menu's settings, customised from webadf: a title, a countdown, the start-up trigger (what, held while the
 * Amiga starts, opens the menu: romswitch.c's start-up check) and, per image, a name, a note and whether it is
 * hidden. Images are named by {crc32, size}, as ARRANGE and READ name them, so a setting follows its image through
 * compaction and survives a delete and re-upload.
 *
 * The blob (the flash record's body and the link's MENU_SET/MENU_GET payload), little-endian:
 *   'WMN2' u32 magic, u16 total length (the whole blob, CRC included), u8 countdown, u8 trigger,
 *   u8 title_len + title, u8 n, n x { u32 crc32, u32 size, u8 flags (bit 0 hidden, bit 1 library, bits 4-7 the start-up
 *   key), u8 name_len + name, u8 note_len + note }, u32 CRC-32 (crc32.h) of all the bytes before it.
 * The start-up key (MENU_FLAG_KEY): 0 none, 1-10 F1-F10. Held at a power-on or reset, it boots that item's image once
 * (romswitch.c's start-up check; the default stays). Meant to be unique per board (webadf refuses a duplicate); if a
 * blob has two items with one key, the first whose image is on the board counts (a library item never does). 11-15
 * are no key. Older adapters ignore these bits.
 * A library item (MENU_FLAG_LIBRARY) named a ROM of webadf's ROM: library that is not on the board (older webadf,
 * for the inline library rows of the boot menu's first fetch version). The menu ignores them now (menu_model.h: the
 * library comes through the ROM: folder, paged over the link), whatever they name; parse keeps the flag. Flags are not
 * checked: older adapters parse a library item as any other, and it names no entry, so they skip it.
 * 'WMN1' (older main boards and webadf) is the same without the trigger byte, and parses as trigger 1. 'WMN3' is
 * 'WMN2' with one more byte after the trigger: the long reset's hold, in tenths of a second (MENU_HOLD_MIN..MAX; 'WMN1'
 * and 'WMN2' parse as MENU_HOLD_DEF). build writes 'WMN3' only for a hold other than the default, else 'WMN2' (which
 * adapters from before the hold read; they refuse 'WMN3', so a hold set is a config they don't take).
 * 'WMN4' is 'WMN3' with the boot menu's look after the hold byte (the hold byte is then always there): u8 layout
 * (MENU_LAYOUT_*: 0 the list, 1 the icons), u8 show (bit 0 the notes column, bit 1 the key hints line; the other bits
 * 0), 4 x u16 colours, little-endian, the Amiga's 12-bit $RGB (each <= 0x0FFF): COLOR00 background, 01 text, 02 light
 * (bevel highlights, highlighted text), 03 accent (the highlight bar, the title bar). build writes the lowest version
 * that holds the config: 'WMN2' when the hold and the look are the defaults, 'WMN3' when only the hold isn't, 'WMN4'
 * when the look isn't. Adapters from before the look refuse 'WMN4', so a board on older firmware keeps its old config.
 * Limits: title <= 32 bytes, name <= 32, note <= 24, n <= 32; countdown 0 = off, else 3..60 seconds; trigger: a bit set
 * 0-31 (MENU_TRIGGER_*), any of its inputs held at start-up opens the menu: bit 0 the right mouse button, bit 1 Help,
 * bit 2 the left mouse button, bit 3 Del, bit 4 a long reset (Ctrl+Amiga+Amiga held at least the hold: timed by the
 * adapter, not peek.S); 0 = off (0-3 keep their meaning from before the bit set; an adapter from before bit 4 refuses a blob with it). Text is
 * Latin-1, printable only: every byte 0x20-0x7E or 0xA0-0xFF (no controls, no NUL: the parsed strings are C
 * strings). An unknown or invalid blob is no config.
 *
 * parse/build/find are pure (no flash, no SDK): the main board builds this file too, with
 * -DMENU_CONFIG_NO_FLASH, to encode and check the same blob. load/save use the adapter's flash (ROM_MENU_A/B in
 * rom_store.h).
 */
#define MENU_MAGIC        0x324e4d57u   // 'WMN2'
#define MENU_MAGIC_V1     0x314e4d57u   // 'WMN1': no trigger byte
#define MENU_MAGIC_V3     0x334e4d57u   // 'WMN3': the hold byte after the trigger
#define MENU_MAGIC_V4     0x344e4d57u   // 'WMN4': the hold byte, then the look (layout, show, 4 colours)
#define MENU_TITLE_MAX    32
#define MENU_NAME_MAX     32
#define MENU_NOTE_MAX     24
#define MENU_ITEMS_MAX    32
#define MENU_COUNTDOWN_DEF 10
#define MENU_COUNTDOWN_MIN 3
#define MENU_COUNTDOWN_MAX 60
#define MENU_TITLE_DEF    "wifirom"
#define MENU_FLAG_HIDDEN  0x01u
#define MENU_FLAG_LIBRARY 0x02u   // a ROM: library item, fetched over Wi-Fi when chosen
#define MENU_FLAG_KEY     0xf0u   // bits 4-7: the start-up key, 0 none, 1-10 F1-F10 (menu_item_key)
#define MENU_FLAG_KEY_SHIFT 4
#define MENU_KEY_MAX      10      // F1-F10
#define MENU_TRIGGER_OFF    0           // no start-up check (for the menu: ROM keys still have it run)
#define MENU_TRIGGER_RMB    1           // the right mouse button held at a power-on or reset opens the menu
#define MENU_TRIGGER_HELP   2           // Help held
#define MENU_TRIGGER_EITHER 3           // either (bit 0: the right button, bit 1: Help)
#define MENU_TRIGGER_LMB    4           // the left mouse button held (CIA-A PRA bit 6, port 0's fire)
#define MENU_TRIGGER_DEL    8           // Del held
#define MENU_TRIGGER_LONG   16          // a long reset: Ctrl+Amiga+Amiga held 2 s or more (the adapter times it, romswitch.c)
#define MENU_TRIGGER_ALL    31          // the largest valid trigger: every bit
#define MENU_TRIGGER_KEYS   (MENU_TRIGGER_HELP | MENU_TRIGGER_DEL)   // the bits that need the keyboard
#define MENU_TRIGGER_DEF    MENU_TRIGGER_RMB
#define MENU_HOLD_DEF       15          // the long reset: held at least 1.5 s (tenths of a second; a tap is ~0.5 s)
#define MENU_HOLD_MIN       10          // 1 s
#define MENU_HOLD_MAX       100         // 10 s

// An item's start-up key from its flags: 1-10 (F1-F10), or 0 (none; 11-15 are none too).
static inline int menu_item_key(uint8_t flags) {
    int k = flags >> MENU_FLAG_KEY_SHIFT;
    return k <= MENU_KEY_MAX ? k : 0;
}
/*
 * The look (WMN4), as menu_config_t holds it. A look of all zeros is the default one (a config cleared with memset, as
 * every caller from before the look makes it, is the default look and builds as before): layout 0 is the list, `hide`
 * holds the show bits the other way round (a bit set: that part is left blank), and a colour of 0 is its role's
 * default; a colour given is MENU_COLOUR_SET | $RGB. Use menu_look_colour / menu_look_shows to read one, and
 * menu_look_set_colour to set one (it stores a colour equal to the default as 0, so two looks that show the same are
 * the same bytes). parse fills it that way too.
 */
#define MENU_LAYOUT_LIST  0
#define MENU_LAYOUT_ICONS 1
#define MENU_LAYOUT_MAX   1
#define MENU_SHOW_NOTES   0x01u         // the list's notes column
#define MENU_SHOW_HINTS   0x02u         // the key hints line
#define MENU_SHOW_ALL     0x03u         // the default: both
#define MENU_COLOURS      4
#define MENU_COLOUR_MAX   0x0fffu
#define MENU_COLOUR_SET   0x8000u       // in menu_look_t: a colour given (else the role's default)
#define MENU_COLOUR_DEF0  0x0aaau       // the defaults (Kickstart 2.0): background grey, text black, light white, accent blue
#define MENU_COLOUR_DEF1  0x0000u
#define MENU_COLOUR_DEF2  0x0fffu
#define MENU_COLOUR_DEF3  0x068bu
typedef struct { uint8_t layout, hide; uint16_t colour[MENU_COLOURS]; } menu_look_t;

// Colour i (0-3) of a look, $RGB: the one given, or the role's default.
static inline uint16_t menu_look_colour(const menu_look_t *l, int i) {
    static const uint16_t def[MENU_COLOURS] = {MENU_COLOUR_DEF0, MENU_COLOUR_DEF1, MENU_COLOUR_DEF2, MENU_COLOUR_DEF3};
    return l->colour[i] & MENU_COLOUR_SET ? (uint16_t)(l->colour[i] & MENU_COLOUR_MAX) : def[i];
}
// The show bits (MENU_SHOW_*) of a look, as the blob has them.
static inline uint8_t menu_look_shows(const menu_look_t *l) { return (uint8_t)(~l->hide & MENU_SHOW_ALL); }
// Sets colour i to rgb (<= MENU_COLOUR_MAX); the role's default is stored as 0.
static inline void menu_look_set_colour(menu_look_t *l, int i, uint16_t rgb) {
    l->colour[i] = 0;
    if (menu_look_colour(l, i) != rgb) l->colour[i] = (uint16_t)(MENU_COLOUR_SET | (rgb & MENU_COLOUR_MAX));
}
// Sets the show bits.
static inline void menu_look_set_shows(menu_look_t *l, uint8_t show) { l->hide = (uint8_t)(~show & MENU_SHOW_ALL); }

// The bytes after the length that come before the title: countdown; trigger (WMN2+); hold (WMN3+); the look (WMN4).
#define MENU_LOOK_BYTES   (1 + 1 + 2 * MENU_COLOURS)
#define MENU_HEAD_BYTES(ver) ((ver) >= 4 ? 3 + MENU_LOOK_BYTES : (ver))
// The largest valid blob ('WMN4'): 4 + 2 + 3 + 10 + (1 + 32) + 1 + 32 x (4 + 4 + 1 + 1 + 32 + 1 + 24) + 4 = 2201 bytes.
#define MENU_BLOB_MAX     (4 + 2 + MENU_HEAD_BYTES(4) + 1 + MENU_TITLE_MAX + 1 + \
                           MENU_ITEMS_MAX * (4 + 4 + 1 + 1 + MENU_NAME_MAX + 1 + MENU_NOTE_MAX) + 4)
#define MENU_BUF_SIZE     2304          // the most a receiver takes (MENU_SET's total), a little over MENU_BLOB_MAX
_Static_assert(MENU_BLOB_MAX <= MENU_BUF_SIZE, "the largest blob must fit in MENU_BUF_SIZE");

typedef struct { uint32_t crc, size; uint8_t flags; char name[33], note[25]; } menu_item_t;
typedef struct { uint8_t countdown, trigger, hold; menu_look_t look; char title[33]; int n; menu_item_t item[32]; } menu_config_t;

// True if blob[0..len) is a valid blob (exactly len bytes); fills *out if out isn't NULL (NULL: only check, which
// needs no 2 KB menu_config_t on a small stack). Bytes are read one at a time (blob may be in device memory).
bool menu_config_parse(const uint8_t *blob, uint32_t len, menu_config_t *out);
// Encodes c into out[0..cap): the blob's length, or 0 if c breaks a limit or the blob doesn't fit in cap.
uint32_t menu_config_build(const menu_config_t *c, uint8_t *out, uint32_t cap);
// The defaults: countdown 10, trigger 1 (the right button), hold 15 (1.5 s), the default look (all zeros: the list,
// notes and hints shown, the Kickstart 2.0 colours), title "wifirom", no items.
void menu_config_defaults(menu_config_t *out);
// The first item naming {crc, size}, or NULL.
const menu_item_t *menu_config_find(const menu_config_t *c, uint32_t crc, uint32_t size);

// Whether the first item naming {crc, size} in blob[0..len) is hidden, read in place with no menu_config_t (the
// adapter has no RAM for one): false if there is none, or the blob's body isn't well formed (its CRC isn't
// re-checked: menu_config_save already did).
bool menu_config_blob_hidden(const uint8_t *blob, uint32_t len, uint32_t crc, uint32_t size);
// The start-up trigger of a stored blob, read in place (romswitch.c, at every reset): MENU_TRIGGER_DEF if blob is
// NULL or doesn't start like a blob (the body isn't walked or re-checked: menu_config_save did that).
uint8_t menu_config_blob_trigger(const uint8_t *blob, uint32_t len);
// The long reset's hold of a stored blob (tenths of a second), read in place as the trigger: MENU_HOLD_DEF if it has
// none ('WMN1', 'WMN2') or doesn't start like a blob.
uint8_t menu_config_blob_hold(const uint8_t *blob, uint32_t len);
// The look of a stored blob, read in place as the hold (menu_look_t's encoding: the default look is all zeros): the
// default look if it has none ('WMN1'-'WMN3'), doesn't start like a blob, or a look byte is out of range.
void menu_config_blob_look(const uint8_t *blob, uint32_t len, menu_look_t *out);
// True if the look is the default one (what 'WMN2' and 'WMN3' mean).
bool menu_look_is_default(const menu_look_t *l);
// The first item of a stored blob whose start-up key is key (1-10), not a library item, and (if on isn't NULL) whose
// image on(ctx, crc, size) says is on the board, read in place: true and its {crc, size}, or false (none, or the body
// isn't well formed: walked whole, its CRC not re-checked, as menu_config_blob_hidden).
bool menu_config_blob_key(const uint8_t *blob, uint32_t len, int key, bool (*on)(void *ctx, uint32_t crc, uint32_t size),
                          void *ctx, uint32_t *crc, uint32_t *size);

#ifndef MENU_CONFIG_NO_FLASH
// The stored config: true and *out filled, or false (none stored, or both records invalid) and *out = defaults.
bool menu_config_load(menu_config_t *out);
// The stored blob, read in place (XIP), and its length; NULL (and *len = 0) if none. Checks both records (an XIP cache
// flush and two CRC-32 passes, ~1 ms): not for a hot path, see menu_config_ref.
const uint8_t *menu_config_blob(uint32_t *len);
/*
 * The stored blob as a 16-bit handle, validated once (menu_config_blob's checks), for paths that must be quick (the
 * banner's keys, with interrupts off): ref finds it now; ref_blob turns the handle back into the blob in place, with
 * no flash access, no cache flush and no CRC (NULL and *len = 0 for MENU_REF_NONE). A handle stays good until the next
 * MENU_SET commit (a save writes the other sector; the one in force is untouched until its commit), so the holder
 * takes a new one after a commit and at every reset (a change over SWD). Bit 15 set, bit 14 the record (0 A, 1 B),
 * bits 0-11 the length (MENU_BUF_SIZE < 4096).
 */
#define MENU_REF_NONE 0
uint16_t menu_config_ref(void);
const uint8_t *menu_config_ref_blob(uint16_t ref, uint32_t *len);
// Stores a blob, power-safe (A/B with a sequence; design in menu_config.c). False if the blob isn't valid (nothing
// written) or the write didn't read back (the previous config stays in force). menu_config_stage + commit.
bool menu_config_save(const uint8_t *blob, uint32_t len);
/*
 * A save in pieces, with no RAM buffer (the adapter has none to spare: link.c's MENU_SET): the pieces go straight
 * into the record's body in the spare sector, and commit checks the whole blob there and only then writes the
 * header. pos 0 erases the spare sector first; pieces may come in any order and be repeated (same bytes), but a
 * byte written twice with different values, or one never written, fails the blob's CRC at commit. stage: false if
 * [pos, pos + len) is past MENU_BUF_SIZE or didn't read back. commit: false if the staged len bytes aren't a valid
 * blob or the header didn't read back; the config in force is unchanged either way.
 */
bool menu_config_stage(uint32_t pos, const uint8_t *data, uint32_t len);
bool menu_config_commit(uint32_t len);
#endif
