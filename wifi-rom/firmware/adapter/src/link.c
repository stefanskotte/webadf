/*
 * The link to the main board: an SPI1 slave on GP40 (MOSI, SPI1 RX), GP41 (nCS), GP42 (SCK), GP43
 * (MISO, SPI1 TX), mode 3, clocked by the main board at about 1 MHz, plus READY (GP44, output).
 *
 * One exchange:
 *   1. The main board sends a request in one transaction (nCS low ... high): [cmd][args...].
 *   2. The adapter handles it and raises READY when the response is loaded.
 *   3. The main board reads it in one transaction: [len lo][len hi][cmd][status][payload...], where len
 *      counts cmd, status and payload. Then READY drops.
 * Both directions go through DMA, so a frame never depends on how often the main loop runs.
 *
 * Commands (payloads little-endian):
 *   0x01 HELLO        -> proto u8, role u8, count u8, current i8, selected i8, phase u8,
 *                        serving crc u32, reads u32, late u32, switches u32, free u32, fw string,
 *                        then (proto 4) a NUL and the want (free: the largest image an upload can add now or
 *                        after a compaction). The want (proto 5): want_kind u8, then for kind 1 (MENU_WANT_FETCH: the
 *                        boot menu is fetching a ROM: entry not on the board) crc u32, size u32: upload it with
 *                        WRITE_BEGIN's once flag while the menu runs, see BUSY; for kind 2 (MENU_WANT_PAGE: the menu's
 *                        ROM: folder wants a page of the library) offset u32, limit u8: answer with LIB_PAGE; kind 0:
 *                        nothing more. So 1 (none), 9 (kind 1: kind, crc, size) or 6 (kind 2) bytes follow the NUL, never 8: a proto-4 main board (which takes a
 *                        want only when exactly 8 bytes follow) sees none. (Proto 4 had want_crc, want_size there.)
 *                        Older main boards read the fw string up to the NUL, so the want never shows in it.
 *                        proto: 5 (4: the want was only a fetch's crc and size; 3 before the want; 2 before once
 *                        images: no WRITE_BEGIN flags, no LIST bit 2).
 *                        phase (romswitch.h ROMSWITCH_*): 0 serving, 1 banner armed (held in reset), 2 banner showing,
 *                        3 handing over to the image chosen, 4 restarting the Amiga (the trap), 5 the start-up check
 *                        runs (at a reset: well under a ms, or until the keyboard's power-up stream ends), 6 the boot
 *                        menu runs (backing up, showing, restoring), 7 romnet's transport spike runs (RESTART 0xfb).
 *                        Not 0: BUSY (below). (While the machine is held
 *                        in reset the check only watches: phase 0.)
 *   0x02 LIST         -> count u8, selected i8, current i8, then per image, in menu order: offset u32,
 *                        size u32, crc u32, ver u16, rev u16, flags u8 (bit 0 Kickstart, bit 1 servable
 *                        in this role, bit 2 a once image: deleted at the next reset or power-on, proto 3).
 *                        Every index on the link is a position in this list.
 *   0x03 SELECT i     boot image i from the Amiga's next reset
 *   0x04 ROLE r       0 = 16-bit, 1 = high half, 2 = low half; from the next reset
 *   0x05 DELETE i     clear image i's magic (its space comes back when an upload needs it: WRITE_BEGIN)
 *   0x06 LOG          -> the printf output since the last LOG (up to the ring's size; older text is lost)
 *   0x07 RESTART i    restart the running Amiga into image i now (0xff: into the boot menu, banner/menu.S, the running
 *                     image highlighted, chip RAM kept: romswitch_menu; 0xfc: into the banner, for the bench),
 *                     with no reset line: the adapter catches the CPU in the ROM (romswitch_trap). A RESTART is not a
 *                     reset: a once image restarted into runs on, and goes only at the next reset. Answered at once;
 *                     the restart takes a frame or two (the menu: until the Amiga has chosen; the countdown ends it),
 *                     and the adapter is BUSY until it is done.
 *                     0xfb [kb u16]: romnet's transport spike (netspike.h, banner/netspike.S; romswitch_netspike): kb
 *                     KB each way (1..512; left out: 64), sent by the Amiga as the addresses it reads and read back out
 *                     of the table, both checked; then the running image boots again (RAM untouched). Its result is in
 *                     the LOG: "netspike  send: ...", "netspike  receive: ...", "netspike  done: ...". Bad arguments
 *                     on a 32-bit pair, for kb out of range, or with nothing running. HELLO's phase is 7 meanwhile.
 *   0x08 ARRANGE      n u8, n x {crc u32, size u32}, has_default u8, {crc u32, size u32}: the menu order
 *                     (images not named follow in store order) and, if has_default, the default; one
 *                     settings write. A once image named is not placed by the order (it follows the named ones);
 *                     one named as the default is kept (as SELECT keeps it). Two copies of one image (same crc and size) are named by naming it
 *                     twice: each naming takes the next copy, in menu order, not named yet. Bad arguments if an
 *                     image isn't in the store, is named more often than it has copies, or the default can't be
 *                     served in this role. (The default's 8 bytes may be left out when has_default is 0.)
 *   0x09 READ         crc u32, size u32, pos u32, len u16 (len <= 512) -> payload bytes [pos, pos+len) of the
 *                     live image {crc, size} (never the header), read from flash. Bad arguments if there is no
 *                     such image or the range isn't inside it. For copy-back, a piece at a time.
 *   0x0A MENU_SET     offset u16, total u16, data (up to 512 bytes): a piece of the boot menu's config blob
 *                     (menu_config.h), total bytes in all (<= MENU_BUF_SIZE). offset 0 starts it over. The pieces
 *                     go straight into the spare flash sector (menu_config_stage: the adapter has no RAM left for a
 *                     2 KB buffer, and DPRAM none either), so they are not order-checked: send them in order. The
 *                     piece with offset + len == total commits: the blob is checked over flash (its CRC-32 catches
 *                     a missing or mangled piece) and only then made the config (menu_config_commit, power-safe);
 *                     6 if it doesn't check or a write failed, and the config in force is unchanged.
 *   0x0B MENU_GET     offset u16 -> total u16, then the stored blob's bytes [offset, offset + 512) (fewer at its
 *                     end). total 0: no config stored (the menu uses its defaults). Bad arguments if offset > total.
 *   0x0C LIB_PAGE     total u32, offset u32, n u8, n x {crc u32, size u32, len u8, name[len]} (proto 5): a page of
 *                     the ROM: library for the boot menu's folder (menu_model.h), the answer to HELLO's kind-2 want:
 *                     the library has total entries; these are entries offset..offset+n-1 (the main board's order:
 *                     the same at every request), n <= the want's limit (more: 2), names Latin-1 printable, len <= 32. Taken only
 *                     while the menu waits for exactly that offset (else 7, nothing changes); a frame that doesn't add
 *                     up (lengths, a name) is 2. An entry whose size this adapter can't serve is skipped (it still
 *                     counts for the offsets). n = 0 with offset < total: the library ends at offset.
 *   0x10 WRITE_BEGIN size u32, crc u32 [, flags u8]   -> offset u32 where it goes
 *        flags (proto 3; left out: 0, as before): bit 0 = a once image (Boot once): every other once image is
 *        deleted first (except the one running, if it is one: it goes at the next reset), and WRITE_END writes the header as a once image (header word 1 = 0xFFFF0001, rom_bus.h).
 *        A once image is deleted at the next reset or power-on (romswitch.c); SELECT, ARRANGE's default, the banner
 *        and the boot menu's Set default keep it (rom_store_keep: no erase). Other bits: bad arguments.
 *        If the end lacks room but removed images' space would make it fit, the store is compacted first
 *        (rom_store.c; the Amiga keeps running). That can take a while: after COMPACT_BUDGET_US of it the answer is
 *        status 7 (busy), with the work so far kept: send WRITE_BEGIN again to carry on.
 *        No space (3) also when ROM_STORE_MAX images are in the store already (HELLO's free is 0 then).
 *   0x11 WRITE_DATA  pos u32, data (up to 1024 bytes, pos = bytes sent so far)
 *   0x12 WRITE_END                          -> index i8 of the new image
 *        The payload streams into flash a page at a time, each sector erased as the stream reaches it;
 *        at the end the CRC is checked over flash and only then the WROM header is written (issue #11).
 *        A firmware upload left open (FW_BEGIN without its FW_END) is dropped by WRITE_BEGIN: the idle slot stays empty.
 *   The adapter's own firmware (proto 6), into the slot not running (fw_slot.h: the layout, the power-safe order, the
 *   trial). An adapter booted unpartitioned (never given `swd.sh install`) answers all four 1 (unknown command), as
 *   firmware older than proto 6 does: it needs one SWD install.
 *   0x13 FW_BEGIN    size u32, sha256[32]          -> slot u8 (the idle one: 0 A, 1 B)
 *        Erases the idle slot's first sector and its stage sector (two sector erases, ~100 ms). Bad arguments for size 0,
 *        3 (no space) above FW_IMAGE_MAX; 7 (busy) while a ROM upload (WRITE_*) is open, while this boot is still on
 *        trial (the idle slot is the firmware to go back to), or while the banner or the menu runs (as WRITE_BEGIN).
 *        Starts over an upload left open.
 *   0x14 FW_DATA     pos u32, data (up to 1024 bytes, pos = bytes sent so far): as WRITE_DATA (5 without a FW_BEGIN)
 *   0x15 FW_END                                    -> nothing
 *        The SHA-256 over what is in flash against FW_BEGIN's: 4 (CRC mismatch) if it differs, 2 if the image is no
 *        TBYB image (PICO_CRT0_IMAGE_TYPE_TBYB: only one can be tried and reverted; the first install's non-TBYB build
 *        goes in over SWD), 6 if the copy of its first sector didn't program; the upload is closed either way. OK: the
 *        idle slot holds the image (HELLO's fw bit 3) until the next FW_BEGIN or reset.
 *   0x16 FW_BOOT     -> nothing; 5 (out of order) unless the last FW_END was OK. Answered first: the adapter reboots
 *        into the idle slot on trial (a flash-update reboot) once the answer has been read (or 2 s after, if it never is).
 *        The socket goes quiet for the reboot (~tens of ms) and the image's load: an Amiga running then needs a reset.
 *        The new image answers HELLO with fw bit 2 (trial) set until it has bought itself (at that HELLO).
 *   0x17 FW_INFO     -> stage u8 (0 none, 1 staged, 2 reverted: fw_slot.h), size u32, sha256[32] of the image staged
 *        in the idle slot (zeros for none), attempts used u8 (power-ons cut short before the trial bought; FW_BOOT). Read-only, but BUSY under the banner and the menu (~1 K uncached flash
 *        reads: not beside the bus's follow loop). (proto 7)
 *   Proto 7: FW_END also stages the image (a marker in the slot's stage sector: the next power-on takes it before
 *   serving, fw_slot_at_boot), 6 if that marker didn't program (the image is there; FW_BOOT still starts it); FW_BOOT
 *   takes an image staged in an earlier boot too, and uses one of its attempts first; FW_BEGIN drops a ROM upload left open
 *   instead of answering BUSY (the menu's fetch, the one open upload that matters, is BUSY anyway: the menu is up).
 * HELLO's tail (proto 6): after the want, one byte, fw: bits 0-1 the slot running (0 A, 1 B, 3 none: unpartitioned),
 * bit 2 on trial (not bought yet), bit 3 the idle slot holds an image FW_END checked (FW_BOOT may start it); proto 7:
 * bit 4 an image staged in the idle slot (taken at the next power-on), bit 5 the image staged there failed (its trial
 * crashed or never kept itself, or every attempt was cut short by a power-off: reverted). One byte,
 * so 2 (no want), 10 (kind 1) or 7 (kind 2) bytes follow the fw string's NUL: never 8 (a proto-4 main board's want),
 * nor 9 or 6 (a proto-5 one's): older main boards see no want (the boot menu's fetch and folder need a proto-6 main
 * board; nothing else changes for them).
 * Proto 8 (romnet phase 2, the link for streaming):
 *   0x18 LINKTEST     the link's throughput self-test, a sink and a source with no Amiga involved: link_test.h has the
 *                     frames (sequence numbers and a CRC-32 on each, so a lost or damaged frame is found and sent
 *                     again). Answered in any phase (it touches neither the store nor the table).
 *   A proto-8 adapter answers in tens of microseconds between frames (romserve's main loop polls the link all through
 *   its idle half-millisecond), and takes the link's clock up to LINK_SCK_MAX_HZ: the SPI slave needs clk_peri (here
 *   clk_sys, 200 MHz) at least 12 times SCK. The main board stays at 1 MHz for adapters before proto 8.
 * Proto 9 (romnet phase 3, the transport under a running OS): 0x19 NET, romnet_proto.h has the frames. A NET POLL
 * carrying a DOWN frame for a session that is open is answered only once the Amiga has it (a few ms): the frame stays in
 * the receive buffer meanwhile, and goes to the Amiga a piece at a time. While a session is open (RN_SESSION_MAX_US at
 * the very most: a driver's frame takes a few ms) every other command answers BUSY (7), its answer only the 4-byte head,
 * so an UP frame in the send buffer isn't touched; an UP frame the main board hasn't taken when the session ends is
 * dropped then (counted), so nothing of romnet ever holds the link outside a session.
 * Status: 0 ok, 1 unknown command, 2 bad arguments, 3 no space, 4 CRC mismatch, 5 out of order,
 * 6 flash write failed, 7 busy (compacting, or the banner / boot menu: ask again later).
 *
 * BUSY. While the banner, the start-up check or the boot menu is in the table (HELLO's phase not 0), the link still
 * answers (romswitch follows the Amiga in a tight loop then, and calls link_poll once a millisecond: romserve.c), but
 * nothing may change the store or the table under it: SELECT, ROLE, DELETE, RESTART, ARRANGE, MENU_SET and
 * WRITE_BEGIN/DATA/END answer 7 and change nothing (an upload carries on from where it was when asked again). MENU_GET
 * answers 7 too (it re-checks the config record: ~1 ms inside the loop that follows the Amiga). HELLO, LIST, LOG and
 * READ answer as ever (LIST and READ from the list as it is: the store can't change meanwhile; HELLO's free is the
 * value from before). LIB_PAGE is taken only while the menu runs (it writes the menu's cache, in the table's scratch:
 * no flash, a few hundred bytes copied).
 * The one exception, the boot menu's fetch: while HELLO's want names an image (kind 1), WRITE_BEGIN of exactly it (size, crc,
 * flags 1: a once image), and WRITE_DATA/END of that upload, are taken (the store changes then: an image added, other
 * once images deleted). No compaction then (it could take seconds beside the bus): no room without one is 3. Each
 * frame's flash work holds the adapter's loop for a few ms at most (a sector erase); the menu's channel is
 * handshaked, so the 68000 just waits. The bytes are the menu's progress; a failure (any status but 0) its "Fetch
 * failed"; WRITE_END's image is what the menu boots, once, at its next event. Once the want is gone (Esc on the
 * Amiga, the fetch failed, the image in), the upload's next frame is 7 again.
 * While the start-up check only watches (the Amiga held in reset, phase 0) everything is answered as ever: romswitch
 * follows the bus then too, so link_poll is called from that loop.
 */
/*
 * ALIGNMENT. The frames (L->rx, L->tx) and the rest of link_buf_t live in the USB controller's RAM (DPRAM), which
 * is device memory: an unaligned halfword or word access there HARD-FAULTS (a request's fields sit at odd offsets).
 * So every multi-byte field is read and written byte by byte through volatile (get16/get32/put16/put32), never by
 * casting or by an expression like `a[12] | a[13] << 8` the compiler may merge into one ldrh; and link.c is built
 * with -mno-unaligned-access (CMakeLists.txt), so GCC never emits an unaligned access here even where it merges.
 * Host tests can't catch this (x86/arm64 allow unaligned access).
 */
#include "link.h"
#if __has_include("romserve_version.h")
#include "romserve_version.h"   // generated by cmake/gen_version_header.cmake (../VERSION + git)
#endif
#ifndef ROMSERVE_VERSION
#define ROMSERVE_VERSION "0.0.0+host"   // the sim tests and the WinUAE model build link.c without the generated header
#endif

#include <stdio.h>
#include <string.h>
#include "crc32.h"
#include "link_test.h"
#include "hardware/dma.h"
#include "hardware/flash.h"
#include "hardware/gpio.h"
#include "hardware/spi.h"
#include "hardware/sync.h"
#include "hardware/timer.h"
#include "hardware/xip_cache.h"
#include "pico/stdio.h"
#include "pico/stdio/driver.h"
#include "pico/platform.h"
#include "rom_bus.h"
#include "menu_config.h"
#include "menu_run.h"
#include "netspike.h"
#include "rom_store.h"
#ifndef LINK_NO_FW   // the WinUAE model (sim/rom_image_sim.h) has no firmware slots: FW_* answer "unknown command"
#include "fw_slot.h"
#endif

#define LINK_SPI spi1
#define PROTO 9   // 9: NET (romnet phase 3: romnet_proto.h); 3: WRITE_BEGIN's flags (once images), LIST's flag bit 2; 4: HELLO's want (the boot menu's fetch);
                  // 5: the want's kind (a fetch, or a page of the ROM: library: LIB_PAGE); 6: FW_*, HELLO's slot;
                  // 7: a staged image taken at the next power-on (HELLO fw bits 4-5, FW_INFO; FW_BEGIN drops a stale
                  // ROM upload); 8: LINKTEST, and the link taken up to LINK_SCK_MAX_HZ

enum { ST_OK, ST_UNKNOWN, ST_ARGS, ST_SPACE, ST_CRC, ST_ORDER, ST_FLASH, ST_BUSY };
#define ST_DEFER 0x80   // (internal) the answer waits: link_net_answer sends it

// A response is [len u16][cmd][status] + payload in L->tx: the largest payloads must fit.
#define TX_HEAD 4
_Static_assert(TX_HEAD + 3 + 17 * ROM_STORE_MAX <= LINK_TX_MAX, "a full LIST answer must fit in LINK_TX_MAX");
_Static_assert(TX_HEAD + ROM_READ_MAX <= LINK_TX_MAX, "a READ answer of ROM_READ_MAX bytes must fit in LINK_TX_MAX");
#define MENU_PIECE 512u   // MENU_SET's and MENU_GET's data per frame
_Static_assert(TX_HEAD + 2 + MENU_PIECE <= LINK_TX_MAX, "a MENU_GET answer must fit in LINK_TX_MAX");
_Static_assert(1 + 4 + MENU_PIECE <= LINK_RX_MAX, "a MENU_SET request must fit in LINK_RX_MAX");
_Static_assert(TX_HEAD + 4 + RN_MTU + 4 <= LINK_TX_MAX && 1 + 4 + 1 + RN_MTU + 4 <= LINK_RX_MAX,
               "a NET frame either way must fit the link's buffers");
_Static_assert(LT_SINK_FRAME(LT_SINK_MAX) <= LINK_RX_MAX && TX_HEAD + LT_SOURCE_ANSWER(LT_SOURCE_MAX) <= LINK_TX_MAX,
               "LINKTEST's largest frames must fit the link's buffers");

// WRITE_BEGIN compacts for at most this long, then answers "busy" (the main board waits 30 s for READY: adapter_link.h LINK_WAIT_WRITE_BEGIN). A step is
// started only if its estimate fits in what is left: COMPACT_US_PER_64K per 64 KB copied (a block erase ~150 ms and
// 256 page programs ~130 ms typical, rounded up), plus COMPACT_STEP_US for the settings writes and the filler. A
// 1 MB image is ~5.6 s by that. The first step always starts, so an image bigger than ~3 MB (not a Kickstart: those
// are 1 MB at most) can take its own time; the answer then may come late, the work is still done.
#define COMPACT_BUDGET_US 15000000u
#define COMPACT_US_PER_64K 330000u
#define COMPACT_STEP_US    300000u

static link_buf_t *L;
static romswitch_t *SW;
#ifndef LINK_NO_FW
// The slots' state: NULL until link_fw_init (and in the tests that don't give one): FW_* unknown, slot 0xff. Kept in
// link_buf_t (the USB RAM), not in a static: the adapter's RAM is full.
#define F (L->fw)
void link_fw_init(fw_slot_t *f) { L->fw = f; }
#endif
static int rx_dma = -1, tx_dma = -1;
static bool responding;

static uint32_t rx_count(void) { return LINK_RX_MAX - (dma_hw->ch[rx_dma].transfer_count & 0x0fffffffu); }

static void spi_start(void) {
    spi_init(LINK_SPI, 1000000);
    spi_set_format(LINK_SPI, 8, SPI_CPOL_1, SPI_CPHA_1, SPI_MSB_FIRST);
    spi_set_slave(LINK_SPI, true);
}

static void arm_rx(void) {
    dma_channel_abort(rx_dma);
    dma_channel_config c = dma_channel_get_default_config(rx_dma);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_8);
    channel_config_set_read_increment(&c, false);
    channel_config_set_write_increment(&c, true);
    channel_config_set_dreq(&c, spi_get_dreq(LINK_SPI, false));
    dma_channel_configure(rx_dma, &c, L->rx, &spi_get_hw(LINK_SPI)->dr, LINK_RX_MAX, true);
}

static void arm_tx(uint32_t n) {
    dma_channel_abort(tx_dma);
    dma_channel_config c = dma_channel_get_default_config(tx_dma);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_8);
    channel_config_set_read_increment(&c, true);
    channel_config_set_write_increment(&c, false);
    channel_config_set_dreq(&c, spi_get_dreq(LINK_SPI, true));
    dma_channel_configure(tx_dma, &c, &spi_get_hw(LINK_SPI)->dr, L->tx, n, true);
}

// Starts over between exchanges: SPI reset (empties both FIFOs), receiver armed, READY low.
// READY drops LAST: the main board sends its next request as soon as it sees READY low, so the SPI must be restarted
// and the receive DMA armed by then (else the request's bytes are lost and it never gets an answer), and
// `responding` cleared, so that request is handled as a request.
static void idle(void) {
    dma_channel_abort(tx_dma);
    dma_channel_abort(rx_dma);
    spi_deinit(LINK_SPI);
    spi_start();
    arm_rx();
    responding = false;
    gpio_put(WIFIROM_LINK_READY_PIN, 0);
}

// The store compacted an image from one offset to another: what is served and listed follows it.
static void moved(uint32_t from, uint32_t to) {
    if (SW->serving_offset == from) SW->serving_offset = to;
    for (int i = 0; i < ROM_STORE_MAX; i++) {
        if (i < SW->count && SW->entries[i].offset == from) SW->entries[i].offset = to;
        if (SW->info[i].offset == from) SW->info[i].offset = to;   // the banner's per-image cache
    }
}

void link_init(link_buf_t *b, romswitch_t *sw) {
    L = b;
    SW = sw;
    rom_store_on_move(moved);
    memset(L, 0, sizeof *L);
    L->page_addr = ~0u;
    gpio_init(WIFIROM_LINK_READY_PIN);
    gpio_set_dir(WIFIROM_LINK_READY_PIN, GPIO_OUT);
    gpio_put(WIFIROM_LINK_READY_PIN, 0);
    gpio_set_function(WIFIROM_LINK_MOSI_PIN, GPIO_FUNC_SPI);
    gpio_set_function(WIFIROM_LINK_NCS_PIN, GPIO_FUNC_SPI);
    gpio_set_function(WIFIROM_LINK_SCK_PIN, GPIO_FUNC_SPI);
    gpio_set_function(WIFIROM_LINK_MISO_PIN, GPIO_FUNC_SPI);
    gpio_pull_up(WIFIROM_LINK_NCS_PIN);   // idle high when no main board is connected
    // Slow edges on the two lines this end drives over the FFC (MISO, READY): at 4 MHz at most, nanosecond edges only
    // add crosstalk and ringing on a long cable, and the adapter has no series resistor on them (operator 2026-12-02:
    // longer FFCs). The main board does the same for SCK, MOSI and nCS (mainboard adapter_link.c). Slow slew, at the
    // default 4 mA drive: the slew gives most of the crosstalk benefit, the drive keeps margin at 4 MHz on a long cable
    // (review 2026-12-02 item 16).
    const uint out[] = {WIFIROM_LINK_MISO_PIN, WIFIROM_LINK_READY_PIN};
    for (int i = 0; i < 2; i++) {
        gpio_set_slew_rate(out[i], GPIO_SLEW_RATE_SLOW);
        gpio_set_drive_strength(out[i], GPIO_DRIVE_STRENGTH_4MA);
    }
    L->free = rom_store_free();
    rx_dma = dma_claim_unused_channel(true);
    tx_dma = dma_claim_unused_channel(true);
    idle();
}

// ---------------------------------------------------------------------------------------------------

// The frames live in the USB RAM, which is device memory: no unaligned access. Byte by byte through
// volatile, so the compiler can't merge these into (unaligned) word accesses.
static uint8_t *put32(uint8_t *p, uint32_t v) {
    volatile uint8_t *q = p;
    q[0] = (uint8_t)v; q[1] = (uint8_t)(v >> 8); q[2] = (uint8_t)(v >> 16); q[3] = (uint8_t)(v >> 24);
    return p + 4;
}
static uint8_t *put16(uint8_t *p, uint16_t v) { volatile uint8_t *q = p; q[0] = (uint8_t)v; q[1] = (uint8_t)(v >> 8); return p + 2; }
static uint32_t get32(const uint8_t *p) {
    const volatile uint8_t *q = p;
    return q[0] | q[1] << 8 | q[2] << 16 | (uint32_t)q[3] << 24;
}
static uint32_t get16(const uint8_t *p) { const volatile uint8_t *q = p; return (uint32_t)(q[0] | q[1] << 8); }

// CRC-32 of n bytes of a frame in the USB RAM, read byte by byte (get32: never a merged, unaligned load), four at a time.
static uint32_t frame_crc(const uint8_t *p, uint32_t n) {
    uint32_t c = 0xffffffffu, i = 0;
    for (; i + 4 <= n; i += 4) c = crc32_step_word(c, get32(p + i));
    c = ~c;
    for (; i < n; i++) { uint8_t b = *(const volatile uint8_t *)(p + i); c = crc32_update(c, &b, 1); }
    return c;
}

static void flash_program_page(uint32_t addr, const uint8_t *page) {
    uint32_t irq = save_and_disable_interrupts();
    flash_range_program(addr, page, FLASH_PAGE_SIZE);
    restore_interrupts(irq);
}

static void flash_erase_sector(uint32_t addr) {
    uint32_t irq = save_and_disable_interrupts();
    flash_range_erase(addr, FLASH_SECTOR_SIZE);
    restore_interrupts(irq);
}

// Writes the page being filled (erasing its sector first if the stream has just reached it).
static void flush_page(void) {
    if (L->page_addr == ~0u) return;
    if (L->page_addr >= L->w_erased_to) {
        uint32_t sector = L->page_addr & ~(FLASH_SECTOR_SIZE - 1);
        flash_erase_sector(sector);
        L->w_erased_to = sector + FLASH_SECTOR_SIZE;
    }
    flash_program_page(L->page_addr, L->page);
    L->page_addr = ~0u;
}

static void put_bytes(const uint8_t *d, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        uint32_t addr = L->w_off + 16 + L->w_pos + i, page = addr & ~(FLASH_PAGE_SIZE - 1);
        if (page != L->page_addr) {
            flush_page();
            L->page_addr = page;
            memset(L->page, 0xff, sizeof L->page);   // the header's 16 bytes stay erased: it goes in last
        }
        L->page[addr & (FLASH_PAGE_SIZE - 1)] = d[i];
    }
    L->w_pos += n;
}

#ifndef LINK_NO_FW
// A firmware upload's stream (FW_DATA): as put_bytes, but image byte x goes to slot + x, except the first sector's,
// which go to the stage (the slot's last sector, erased by FW_BEGIN) until FW_END (fw_slot.h).
static void fw_flush(void) {
    if (L->page_addr == ~0u) return;
    uint32_t stage = L->w_off + FW_SLOT_LEN - FW_STAGE_LEN;
    if (L->page_addr < stage && L->page_addr >= L->w_erased_to) {   // a slot sector reached for the first time
        uint32_t sector = L->page_addr & ~(FLASH_SECTOR_SIZE - 1);
        flash_erase_sector(sector);
        L->w_erased_to = sector + FLASH_SECTOR_SIZE;
    }
    flash_program_page(L->page_addr, L->page);
    L->page_addr = ~0u;
}

static void fw_put(const uint8_t *d, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        uint32_t x = L->w_pos + i, addr = (x < FW_STAGE_LEN ? L->w_off + FW_SLOT_LEN - FW_STAGE_LEN : L->w_off) + x;
        uint32_t page = addr & ~(FLASH_PAGE_SIZE - 1);
        if (page != L->page_addr) {
            fw_flush();
            L->page_addr = page;
            memset(L->page, 0xff, sizeof L->page);
        }
        L->page[addr & (FLASH_PAGE_SIZE - 1)] = d[i];
    }
    L->w_pos += n;
}
#endif

static int find_selected(void) {
    return rom_store_selected(SW->entries, SW->count);
}

// Where entry `old` (an index into the list before a rescan) is now, by offset + CRC; -1 if gone.
static int refind(const rom_entry_t *was, int old) {
    if (old < 0) return -1;
    for (int i = 0; i < SW->count; i++)
        if (SW->entries[i].offset == was->offset && SW->entries[i].crc32 == was->crc32) return i;
    return -1;
}

// Reads the store again after a change made over the link, in menu order; the table being served is not
// touched. Indices romswitch holds (pending, next) follow their images, as the list may have been reordered.
static void rescan(void) {
    rom_entry_t pend = {0}, next = {0};
    int old_pending = SW->pending >= 0 && SW->pending < SW->count ? SW->pending : -1;
    int old_next = SW->next >= 0 && SW->next < SW->count ? SW->next : -1;
    if (old_pending >= 0) pend = SW->entries[old_pending];
    if (old_next >= 0) next = SW->entries[old_next];
    SW->count = rom_store_order(SW->entries, rom_store_scan(SW->entries, ROM_STORE_MAX));
    SW->current = -1;
    for (int i = 0; i < SW->count; i++)
        if (SW->entries[i].offset == SW->serving_offset && SW->entries[i].crc32 == SW->serving_crc) SW->current = i;
    SW->pending = refind(&pend, old_pending);
    if (old_next >= 0) { int j = refind(&next, old_next); SW->next = j >= 0 ? j : 0; }
}

// The live entry with this {crc, size}, or -1 (the first, if there are copies).
static int find_image(uint32_t crc, uint32_t size) { return rom_entry_find(SW->entries, SW->count, crc, size, NULL, 0); }

// Commands refused while the banner, the start-up check or the menu is up (BUSY): those that change the store, the
// settings or the table, and MENU_GET (its record checks, ~1 ms with an XIP flush, would run inside their loop).
static bool busy_refused(uint8_t cmd) {
    switch (cmd) {
    case 0x03: case 0x04: case 0x05: case 0x07: case 0x08: case 0x0A: case 0x0B: case 0x10: case 0x11: case 0x12:
    case 0x13: case 0x14: case 0x15: case 0x16: case 0x17: return true;
    default: return false;
    }
}

// The boot menu's state while it runs (its fetch: menu_run.h), else NULL.
static menu_run_t *menu_now(void) { return SW->phase == ROMSWITCH_MENU ? menu_run_state() : NULL; }

// While the menu runs: is this WRITE_* part of the upload of the image it wants (BUSY's exception)?
static bool fetch_write(uint8_t cmd, const uint8_t *a, uint32_t na) {
    menu_run_t *r = menu_now();
    uint32_t crc, size;
    if (!r || menu_run_want(r, &crc, &size) != MENU_WANT_FETCH) return false;
    if (cmd == 0x10) return na == 9 && get32(a) == size && get32(a + 4) == crc && a[8] == 1;
    if (cmd == 0x11 || cmd == 0x12) return L->writing && L->w_once && L->w_size == size && L->w_crc == crc;
    return false;
}

static int handle_cmd(uint32_t n, uint32_t *plen, bool busy);
// The UP held for the main board's POLL, given up: the link's buffer is the next answer's.
static void net_let_go_up(void) {
    if (!L->net.up_out) L->net.updrop++;
    L->net.up_held = false;
}
static uint32_t net_answer(void);

// Handles request rx[0..n) and leaves the response payload at tx+4; returns status, *plen = payload bytes.
static int handle(uint32_t n, uint32_t *plen) {
    uint8_t cmd = L->rx[0];
    bool busy = romswitch_banner_up(SW), fetching = busy && fetch_write(cmd, L->rx + 1, n - 1);
    if (busy && busy_refused(cmd) && !fetching) return ST_BUSY;
    // A session: BUSY for its ms at most (see the top). An UP kept past a LOCK for the main board's next POLL is let go
    // here instead (bench c71534f7: with the router off nothing POLLs, the driver keeps sending, and a new UP held every
    // ~100 ms answered every command BUSY for good, `rom net on` too): the command is answered, the UP counted dropped
    // (an ACK, or the file channel's frame: either is sent again).
    if (L->net.state != RS_NONE && cmd != RN_LINK_CMD) return ST_BUSY;
    if (L->net.up_held && cmd != RN_LINK_CMD) net_let_go_up();
    int st = handle_cmd(n, plen, busy);
    if (fetching) {   // the menu's fetch: its progress, its failure, its image
        menu_run_t *r = menu_now();
        if (st != ST_OK) menu_run_fetch_failed(r);
        else if (cmd == 0x10) menu_run_fetch_bytes(r, 0);
        else if (cmd == 0x11) menu_run_fetch_bytes(r, L->w_pos);
        else menu_run_fetched(r, SW->entries, SW->count, (int8_t)*(volatile uint8_t *)(L->tx + 4));
    }
    return st;
}

static int handle_cmd(uint32_t n, uint32_t *plen, bool busy) {
    const uint8_t *a = L->rx + 1;
    uint8_t *o = L->tx + 4, *p = o;
    uint32_t na = n - 1;
    switch (L->rx[0]) {
    case 0x01: {   // HELLO
        *p++ = PROTO;
        *p++ = (uint8_t)rom_role();
        *p++ = (uint8_t)SW->count;
        *p++ = (uint8_t)SW->current;
        *p++ = (uint8_t)find_selected();
        *p++ = SW->phase;
        p = put32(p, SW->serving_crc);
        p = put32(p, rom_bus_reads());
        p = put32(p, rom_bus_late());
        p = put32(p, SW->switches);
        // free: worked out now when idle; while the banner, the check or the menu runs (this is called from its loop,
        // interrupts off) the value from before, as the store can't change meanwhile (rom_store_free walks the store's
        // headers in flash and plans a compaction: estimated ~0.1-0.5 ms with 10-30 images, too long beside the bus).
        if (!busy) L->free = rom_store_free();
        p = put32(p, L->free);
        // "romserve <version> <date>": the main board takes the version, the first word after "romserve " (the time of
        // day would not fit h.fw[48] beside a "+g<hash>-dirty" version).
        static const char fw_str[] = "romserve " ROMSERVE_VERSION " " __DATE__;
        _Static_assert(sizeof fw_str <= 48, "the HELLO firmware string must fit the main board's link_hello_t.fw[48]");
        for (const char *fw = fw_str; *fw; fw++) *(volatile uint8_t *)p++ = (uint8_t)*fw;
        *(volatile uint8_t *)p++ = 0;   // the fw string ends; the want follows: its kind, then its fields
        uint32_t wa = 0, wb = 0;
        menu_run_t *r = menu_now();
        int kind = r ? menu_run_want(r, &wa, &wb) : MENU_WANT_NONE;
        *(volatile uint8_t *)p++ = (uint8_t)kind;
        if (kind == MENU_WANT_FETCH) p = put32(put32(p, wa), wb);
        else if (kind == MENU_WANT_PAGE) { p = put32(p, wa); *(volatile uint8_t *)p++ = (uint8_t)wb; }
        uint8_t fwb = 3;   // proto 6: the slot running (3: none), on trial, an image waiting
#ifndef LINK_NO_FW
        if (F) {
            fwb = (uint8_t)((F->slot == FW_SLOT_NONE ? 3 : F->slot) | (F->trial ? 4 : 0) | (F->ready ? 8 : 0) |
                            (F->stage == FW_STAGE_STAGED ? 16 : 0) | (F->stage == FW_STAGE_REVERTED ? 32 : 0));
            F->hello = true;   // a trial's proof: it buys from the main loop (fw_slot_poll), never in here
        }
#endif
        *(volatile uint8_t *)p++ = fwb;
        break;
    }
    case 0x02: {   // LIST
        if (!busy) rescan();
        *p++ = (uint8_t)SW->count;
        *p++ = (uint8_t)find_selected();
        *p++ = (uint8_t)SW->current;
        for (int i = 0; i < SW->count; i++) {
            const rom_entry_t *e = &SW->entries[i];
            p = put32(p, e->offset);
            p = put32(p, e->size);
            p = put32(p, e->crc32);
            p = put16(p, e->ver);
            p = put16(p, e->rev);
            *p++ = (uint8_t)(e->kick | rom_entry_servable(e) << 1 | e->once << 2);
        }
        break;
    }
    case 0x03:   // SELECT i (a once image: kept, rom_store_select)
        rescan();
        if (na != 1 || a[0] >= SW->count || !rom_entry_servable(&SW->entries[a[0]])) return ST_ARGS;
        if (!rom_store_select(&SW->entries[a[0]])) return ST_FLASH;
        printf("link      select %u: boots from the next reset\n", a[0]);
        break;
    case 0x04:   // ROLE r
        if (na != 1 || a[0] > ROM_ROLE_32_LO) return ST_ARGS;
        rom_settings_set_role((rom_role_t)a[0]);
        printf("link      role %u: from the next reset\n", a[0]);
        break;
    case 0x05:   // DELETE i
        rescan();
        if (na != 1 || a[0] >= SW->count) return ST_ARGS;
        if (!rom_store_delete(&SW->entries[a[0]])) return ST_FLASH;
        printf("link      deleted image %u\n", a[0]);
        rescan();
        break;
    case 0x06: {   // LOG
        uint32_t n = L->log_head - L->log_tail;
        if (n > LINK_LOG_SIZE) { L->log_tail = L->log_head - LINK_LOG_SIZE; n = LINK_LOG_SIZE; }
        if (n > LINK_TX_MAX - 4) n = LINK_TX_MAX - 4;
        for (uint32_t i = 0; i < n; i++) *(volatile uint8_t *)p++ = L->log[(L->log_tail + i) % LINK_LOG_SIZE];
        L->log_tail += n;
        break;
    }
    case 0x07:   // RESTART i (0xff: the boot menu, 0xfc: the banner, 0xfb: the spike): restart the running Amiga, see romswitch_trap
        rescan();
        if (na >= 1 && a[0] == 0xfb) {   // the transport spike: kb KB each way
            if (na != 1 && na != 3) return ST_ARGS;
            if (!romswitch_netspike(SW, na == 3 ? get16(a + 1) : NS_KB_DEFAULT)) return ST_ARGS;
            break;
        }
        if (na != 1) return ST_ARGS;
        if (a[0] == 0xff) { if (!romswitch_menu(SW, false, SW->current)) return ST_ARGS; break; }
        if (!romswitch_trap(SW, a[0] == 0xfc ? -1 : a[0], a[0] == 0xfc)) return ST_ARGS;
        break;
    case 0x08: {   // ARRANGE n {crc size}*n has_default {crc size}
        rescan();
        if (na < 1) return ST_ARGS;
        uint32_t cnt = a[0];
        if (cnt > ROM_STORE_MAX || (na != 1 + 8 * cnt + 9 && na != 1 + 8 * cnt + 1)) return ST_ARGS;
        uint32_t offs[ROM_STORE_MAX];
        for (uint32_t j = 0; j < cnt; j++) {   // a repeat names the next copy of that image not named yet
            int i = rom_entry_find(SW->entries, SW->count, get32(a + 1 + 8 * j), get32(a + 5 + 8 * j), offs, (int)j);
            if (i < 0) return ST_ARGS;   // no such image, or named more often than it has copies
            offs[j] = SW->entries[i].offset;
        }
        const uint8_t *d = a + 1 + 8 * cnt;
        const rom_entry_t *def = NULL;
        if (d[0]) {
            if (na != 1 + 8 * cnt + 9) return ST_ARGS;
            int i = find_image(get32(d + 1), get32(d + 5));
            if (i < 0 || !rom_entry_servable(&SW->entries[i])) return ST_ARGS;
            def = &SW->entries[i];
        }
        if (!rom_store_arrange(offs, (int)cnt, def)) return ST_FLASH;
        rescan();
        printf("link      arrange: %lu named%s\n", (unsigned long)cnt, def ? ", new default" : "");
        break;
    }
    case 0x09: {   // READ crc size pos len
        if (!busy) rescan();
        if (na != 14) return ST_ARGS;
        int i = find_image(get32(a), get32(a + 4));
        uint32_t pos = get32(a + 8), len = get16(a + 12);
        if (i < 0 || !rom_store_read(&SW->entries[i], pos, len, p)) return ST_ARGS;
        p += len;
        break;
    }
    case 0x0A: {   // MENU_SET offset total data: straight into flash, no buffer (see the command list)
        if (na < 4) return ST_ARGS;
        uint32_t off = get16(a), total = get16(a + 2), len = na - 4;
        if (len > MENU_PIECE || total == 0 || total > MENU_BUF_SIZE || off + len > total) return ST_ARGS;
        if (!menu_config_stage(off, a + 4, len)) return ST_FLASH;
        if (off + len < total) break;
        if (!menu_config_commit(total)) {
            printf("link      menu: config refused (bad blob or flash)\n");
            return ST_FLASH;
        }
        romswitch_menu_changed(SW);   // the banner and the start-up check read it through a handle: a new one
        printf("link      menu: config stored (%lu bytes)\n", (unsigned long)total);
        break;
    }
    case 0x0B: {   // MENU_GET offset
        if (na != 2) return ST_ARGS;
        uint32_t off = get16(a), total;
        const uint8_t *b = menu_config_blob(&total);
        if (off > total) return ST_ARGS;
        uint32_t len = total - off > MENU_PIECE ? MENU_PIECE : total - off;
        p = put16(p, (uint16_t)total);
        for (uint32_t i = 0; i < len; i++) *(volatile uint8_t *)p++ = b[off + i];
        break;
    }
    case 0x0C: {   // LIB_PAGE total offset n {crc size len name}*n: into the menu's folder cache
        menu_run_t *r = menu_now();
        if (na < 9 || !r || !menu_run_lib_waits(r, get32(a + 4))) return na < 9 ? ST_ARGS : ST_BUSY;
        uint32_t total = get32(a), cnt = a[8], pos = 9;
        if (cnt > menu_run_lib_limit(r)) return ST_ARGS;   // more than the want asked for
        for (uint32_t k = 0; k < cnt; k++) {   // the whole frame checked first: nothing taken from a bad one
            if (pos + 9 > na) return ST_ARGS;
            uint32_t len = a[pos + 8];
            if (len > MENU_LIB_NAME_MAX || pos + 9 + len > na) return ST_ARGS;
            for (uint32_t i = 0; i < len; i++) {
                uint8_t ch = a[pos + 9 + i];
                if (ch < 0x20 || (ch >= 0x7f && ch < 0xa0)) return ST_ARGS;   // Latin-1 printable only
            }
            pos += 9 + len;
        }
        if (pos != na) return ST_ARGS;
        pos = 9;
        for (uint32_t k = 0; k < cnt; k++) {
            char name[MENU_LIB_NAME_MAX];
            uint32_t len = a[pos + 8];
            for (uint32_t i = 0; i < len; i++) name[i] = (char)a[pos + 9 + i];
            menu_run_lib_put(r, get32(a + pos), get32(a + pos + 4), name, (int)len);
            pos += 9 + len;
        }
        menu_run_lib_end(r, total, cnt);
        break;
    }
    case 0x10: {   // WRITE_BEGIN size crc [flags]
        if (na != 8 && na != 9) return ST_ARGS;
        uint32_t size = get32(a), crc = get32(a + 4), flags = na == 9 ? a[8] : 0;
        if (size == 0 || (size & 3) || (flags & ~1u)) return ST_ARGS;
        L->writing = false;
#ifndef LINK_NO_FW
        if (F && F->open) {   // a firmware upload left open: the page buffer is this upload's now (the slot stays empty)
            F->open = false;
            printf("link      fw upload dropped (a ROM upload starts)\n");
        }
#endif
        if (rom_store_compacting() && !rom_store_settle()) return ST_FLASH;   // a step cut short: closed first
        if (flags & 1) {   // a once image: the other once images go first (their space counts for this one), but
            rescan();      // not the one running: a RESTART needs a running image to catch (romswitch_trap); it goes
            int dropped = 0;   // at the next reset
            for (int i = 0; i < SW->count; i++)
                if (SW->entries[i].once && i != SW->current) {
                    if (!rom_store_delete(&SW->entries[i])) return ST_FLASH;
                    dropped++;
                }
            if (dropped) { printf("link      upload: %d older once image%s deleted\n", dropped, dropped == 1 ? "" : "s"); rescan(); }
        }
        if (rom_store_full()) return ST_SPACE;   // ROM_STORE_MAX live: a scan would never list another
        if (!rom_store_fits(size)) {   // compact first, if that would make it fit
            if (busy || rom_store_free() < size) return ST_SPACE;   // (the menu's fetch: never beside the bus)
            printf("link      upload: compacting the store to make room\n");
            uint32_t t0 = time_us_32();
            int r = 1;
            for (bool first = true; !rom_store_fits(size) && r > 0; first = false) {
                uint32_t est = COMPACT_STEP_US + (rom_store_next_step_bytes() + 0xffffu) / 0x10000u * COMPACT_US_PER_64K;
                if (!first && time_us_32() - t0 + est > COMPACT_BUDGET_US) { rescan(); return ST_BUSY; }
#ifndef LINK_NO_FW
                fw_slot_feed(F);   // (a trial's watchdog: a step is a few s at most, the budget 15 s)
#endif
                r = rom_store_compact_step();
            }
            rescan();
            if (!rom_store_fits(size)) return r < 0 ? ST_FLASH : ST_SPACE;
        }
        uint32_t off = rom_store_end();
        L->writing = true;
        L->w_once = flags & 1;
        L->w_off = off;
        L->w_size = size;
        L->w_crc = crc;
        L->w_pos = 0;
        L->w_erased_to = off;   // nothing erased yet: each sector as the stream reaches it
        L->page_addr = ~0u;
        p = put32(p, off);
        printf("link      upload: %lu bytes to @%07lx%s\n", (unsigned long)size, (unsigned long)off, L->w_once ? " (once)" : "");
        break;
    }
    case 0x11: {   // WRITE_DATA pos data
        if (!L->writing) return ST_ORDER;
        if (na < 4 || get32(a) != L->w_pos || L->w_pos + (na - 4) > L->w_size) return ST_ARGS;
        put_bytes(a + 4, na - 4);
        break;
    }
    case 0x12: {   // WRITE_END
        if (!L->writing || L->w_pos != L->w_size) return ST_ORDER;
        flush_page();
        L->writing = false;
        uint32_t next = (L->w_off + 16 + L->w_size + FLASH_SECTOR_SIZE - 1) & ~(FLASH_SECTOR_SIZE - 1);
        if (next < ROM_STORE_END && next >= L->w_erased_to) flash_erase_sector(next);   // the list ends here
        xip_cache_invalidate_all();
        const volatile uint32_t *w = (const volatile uint32_t *)(ROM_FLASH_RAW + L->w_off + 16);
        uint32_t crc = 0xffffffffu;
        for (uint32_t i = 0; i < L->w_size / 4; i++) crc = crc32_step_word(crc, w[i]);
        if (~crc != L->w_crc) {
            printf("link      upload: CRC mismatch, image not added\n");
            return ST_CRC;
        }
        memset(L->page, 0xff, sizeof L->page);   // the header last: from here on the image exists
        put32(put32(put32(put32(L->page, WROM_MAGIC), L->w_once ? WROM_VERSION_ONCE : WROM_VERSION), L->w_size), L->w_crc);
        flash_program_page(L->w_off, L->page);
        xip_cache_invalidate_all();
        rescan();
        int idx = -1;
        for (int i = 0; i < SW->count; i++)
            if (SW->entries[i].offset == L->w_off) idx = i;
        if (idx < 0) return ST_FLASH;
        *p++ = (uint8_t)idx;
        printf("link      upload: image %d added (crc32 %08lx)\n", idx, (unsigned long)L->w_crc);
        break;
    }
#ifndef LINK_NO_FW
    case 0x13: {   // FW_BEGIN size sha256
        uint32_t slot;
        if (!F || !fw_slot_idle(F, &slot)) return ST_UNKNOWN;   // unpartitioned: needs an SWD install
        if (na != 36) return ST_ARGS;
        uint32_t size = get32(a);
        if (size == 0) return ST_ARGS;
        if (size > FW_IMAGE_MAX) return ST_SPACE;
        if (F->trial) return ST_BUSY;   // the idle slot is the one to go back to
        if (L->writing) {   // a ROM upload left open (the main board rebooted, a link error mid-upload): nothing will
            L->writing = false;   // finish it (the menu's fetch, the one open upload that matters, is BUSY above: handle)
            printf("link      a ROM upload left open: dropped (a firmware upload starts)\n");
        }
        F->open = F->ready = false;
        for (int i = 0; i < 32; i++) F->sha[i] = a[4 + i];
        fw_slot_erase_first(slot, L->page);                     // from here the slot holds no image (power-safe)
        F->stage = FW_STAGE_NONE;                               // (and nothing staged: its marker goes next)
        flash_erase_sector(slot + FW_SLOT_LEN - FW_STAGE_LEN);  // the stage for its first sector
        L->w_off = slot;
        L->w_size = size;
        L->w_pos = 0;
        L->w_erased_to = slot + FW_STAGE_LEN;   // the first sector is erased: the rest as the stream reaches it
        L->page_addr = ~0u;
        F->open = true;
        *p++ = (uint8_t)(F->slot ^ 1);
        printf("link      fw upload: %lu bytes to slot %c\n", (unsigned long)size, "AB"[F->slot ^ 1]);
        break;
    }
    case 0x14: {   // FW_DATA pos data
        if (!F || F->slot == FW_SLOT_NONE) return ST_UNKNOWN;
        if (!F->open) return ST_ORDER;
        if (na < 4 || get32(a) != L->w_pos || L->w_pos + (na - 4) > L->w_size) return ST_ARGS;
        fw_put(a + 4, na - 4);
        break;
    }
    case 0x15: {   // FW_END
        if (!F || F->slot == FW_SLOT_NONE) return ST_UNKNOWN;
        if (!F->open || L->w_pos != L->w_size) return ST_ORDER;
        F->open = false;
        fw_flush();
        uint32_t slot = L->w_off, stage = slot + FW_SLOT_LEN - FW_STAGE_LEN, first = L->w_size < FW_STAGE_LEN ? L->w_size : FW_STAGE_LEN;
        uint8_t got[32];
        fw_slot_hash(slot, stage, L->w_size, got);
        uint8_t diff = 0;
        for (int i = 0; i < 32; i++) diff |= got[i] ^ F->sha[i];
        if (diff) { printf("link      fw upload: SHA-256 mismatch, slot left empty\n"); return ST_CRC; }
        int32_t t = fw_image_type(stage, first, NULL);
        if (t < 0 || !(t & FW_TYPE_TBYB)) { printf("link      fw upload: not a TBYB image, slot left empty\n"); return ST_ARGS; }
        // The first sector last, its last page first: the page with the IMAGE_DEF (and the vectors) go in at the end.
        for (uint32_t pg = (first + FLASH_PAGE_SIZE - 1) & ~(FLASH_PAGE_SIZE - 1); pg;) {
            pg -= FLASH_PAGE_SIZE;
            for (uint32_t i = 0; i < FLASH_PAGE_SIZE; i++) L->page[i] = *(const volatile uint8_t *)(ROM_FLASH_RAW + stage + pg + i);
            flash_program_page(slot + pg, L->page);
        }
        for (uint32_t i = 0; i < first; i += 4)
            if (*(const volatile uint32_t *)(ROM_FLASH_RAW + slot + i) != *(const volatile uint32_t *)(ROM_FLASH_RAW + stage + i)) {
                printf("link      fw upload: the first sector didn't program\n");
                return ST_FLASH;
            }
        F->ready = true;
        // Staged: the marker in the stage sector (its copy is done), so the next power-on takes it (fw_slot.h)
        bool staged = fw_slot_stage_mark(slot, L->w_size, F->sha, L->page);
        F->stage = staged ? FW_STAGE_STAGED : FW_STAGE_NONE;
        printf("link      fw upload: slot %c holds the new firmware (%s)\n", "AB"[F->slot ^ 1],
               staged ? "staged: the next power-on or FW_BOOT starts it" : "its marker did NOT program: FW_BOOT only");
        if (!staged) return ST_FLASH;
        break;
    }
    case 0x16:   // FW_BOOT: answered now, rebooted once the answer is read (link_poll)
        if (!F || F->slot == FW_SLOT_NONE) return ST_UNKNOWN;
        if (!F->ready && F->stage != FW_STAGE_STAGED) return ST_ORDER;   // (staged in an earlier boot: as good)
        {
            uint32_t idle;
            if (fw_slot_idle(F, &idle) && F->stage == FW_STAGE_STAGED) fw_slot_stage_attempt(idle, L->page);   // counted
            F->stage = FW_STAGE_NONE;
        }
        F->ready = true;   // HELLO's bit 3 until the reboot: "not gone yet" to the main board (an earlier staging too)
        F->boot_req = true;
        F->boot_req_ms = (uint32_t)(time_us_64() / 1000);   // the clock fw_slot_poll is given (to_ms_since_boot)
        break;
    case 0x17: {   // FW_INFO -> stage u8, size u32, sha256[32], attempts used u8: the idle slot's marker (proto 7)
        uint32_t idle, size = 0, tries = 0;
        if (!F || !fw_slot_idle(F, &idle)) return ST_UNKNOWN;
        uint8_t sha[32] = {0};
        int st = fw_slot_stage_state_n(idle, &size, sha, &tries);
        *(volatile uint8_t *)p++ = (uint8_t)st;
        p = put32(p, st ? size : 0);
        for (int i = 0; i < 32; i++) *(volatile uint8_t *)p++ = st ? sha[i] : 0;
        *(volatile uint8_t *)p++ = (uint8_t)(st ? tries : 0);
        break;
    }
#endif
    case RN_LINK_CMD: {   // NET op ... (romnet_proto.h; proto 9)
        romnet_t *r = &L->net;
        if (na < 1) return ST_ARGS;
        if (a[0] == RN_LINK_STATS) {
            if (r->up_held) net_let_go_up();   // (its answer goes over the frame: the UP let go, as for any command)
            const uint32_t v[7] = {r->knocks, r->sessions, r->ups, r->upbad, r->downs, r->downbad, r->strays};
            for (int i = 0; i < 7; i++) p = put32(p, v[i]);
            *(volatile uint8_t *)p++ = r->state;
            *(volatile uint8_t *)p++ = r->end;
            p = put32(p, r->updrop);
            // (after updrop: where the time goes; romnet.h)
            const uint32_t w[12] = {r->st_us, r->st_us_max, r->st_frames, r->st_frames_max, r->st_gap[0], r->st_gap[1],
                                    r->st_gap[2], r->st_gap[3], r->ref_none, r->ref_busy, r->ref_late, r->ref_check};
            for (int i = 0; i < 12; i++) p = put32(p, w[i]);
            // then the driver's last INFO (RN_INFO_WORDS u16) and how many came (u32)
            *(volatile uint8_t *)p++ = r->drv_n;   // (its word count, then RN_INFO_MAX words)
            *(volatile uint8_t *)p++ = 0;
            for (int i = 0; i < RN_INFO_MAX; i++) { *(volatile uint8_t *)p++ = (uint8_t)r->drv[i]; *(volatile uint8_t *)p++ = (uint8_t)(r->drv[i] >> 8); }
            p = put32(p, r->drv_infos);
            p = put32(p, r->ref_badsum);    // (then the refusals the check word used to hold together)
            p = put32(p, r->ref_aborted);
            break;
        }
        if (a[0] != RN_LINK_POLL || na < 4) return ST_ARGS;
        uint32_t dlen = get16(a + 2), base = dlen ? 4 + 1 + dlen + 4 : 4;
        if (dlen > RN_MTU || (na != base && na != base + 1)) return ST_ARGS;
        r->mb_waiting = na == base + 1 ? a[base] : 0;
        if (r->up_held && a[1] == (uint8_t)(r->up_seq + 1)) r->up_held = false;   // the main board has it
        r->down_done = false;
        if (dlen) {
            bool good = frame_crc(a + 4, 1 + dlen) == get32(a + 5 + dlen);
            // Taken from the knock on (RS_UNLOCK): the driver's 2 ms knock wait then covers the main board's POLL, and
            // its first DOWNPOLL finds the frame in (bench 2026-11-30: sessions kept short have time for few DOWNs).
            if (good && r->state >= RS_UNLOCK && !r->down_in) {
                r->down_in = true;
                r->piece = 0;
                r->down_sum = romnet_down_sum();
                romnet_down_arrived(r);
                return ST_DEFER;
            }
            r->down_done = true;   // refused, answered now
            r->down_ok = false;
            if (!good) r->ref_check++; else if (r->state < RS_UNLOCK) r->ref_none++; else r->ref_busy++;
        }
        *plen = net_answer();
        return ST_OK;
    }
    case LT_CMD: {   // LINKTEST op ... (link_test.h; proto 8)
        if (na < 1) return ST_ARGS;
        if (a[0] == LT_RESET) {
            L->lt_expected = L->lt_bytes = L->lt_crc = L->lt_gaps = L->lt_dups = L->lt_sourced = 0;
        } else if (a[0] == LT_SINK) {
            if (na < 1 + 6 + 4) return ST_ARGS;
            uint32_t seq = get32(a + 1), len = get16(a + 5);
            if (len > LT_SINK_MAX || na != 1 + 6 + len + 4) return ST_ARGS;
            uint8_t res;
            if (frame_crc(a + 1, 6 + len) != get32(a + 7 + len)) { res = LT_CRC; L->lt_crc++; }
            else if (seq == L->lt_expected) { res = LT_TAKEN; L->lt_expected++; L->lt_bytes += len; }
            else if (seq < L->lt_expected) { res = LT_DUP; L->lt_dups++; }
            else { res = LT_GAP; L->lt_gaps++; }
            *(volatile uint8_t *)p++ = res;
            p = put32(p, L->lt_expected);
            p = put32(p, L->lt_bytes);
        } else if (a[0] == LT_SOURCE) {
            if (na != 1 + 6) return ST_ARGS;
            uint32_t seq = get32(a + 1), len = get16(a + 5);
            if (len > LT_SOURCE_MAX) return ST_ARGS;
            uint8_t *f = p;
            p = put32(p, seq);
            p = put16(p, (uint16_t)len);
            for (uint32_t i = 0; i < len; i++) *(volatile uint8_t *)p++ = lt_byte(seq, i);
            p = put32(p, frame_crc(f, 6 + len));
            L->lt_sourced++;
        } else if (a[0] == LT_STATS) {
            p = put32(p, L->lt_expected);
            p = put32(p, L->lt_bytes);
            p = put32(p, L->lt_crc);
            p = put32(p, L->lt_gaps);
            p = put32(p, L->lt_dups);
            p = put32(p, L->lt_sourced);
        } else {
            return ST_ARGS;
        }
        break;
    }
    default:
        return ST_UNKNOWN;
    }
    *plen = (uint32_t)(p - o);
    return ST_OK;
}

static bool log_quiet;
void link_log_quiet(bool q) { stdio_flush(); log_quiet = q; }
static void log_out(const char *buf, int len) {
    if (!L || log_quiet) return;
    for (int i = 0; i < len; i++) L->log[L->log_head++ % LINK_LOG_SIZE] = (uint8_t)buf[i];
}
static stdio_driver_t log_driver = {.out_chars = log_out};

void link_log_init(void) { stdio_set_driver_enabled(&log_driver, true); }

// The NET POLL answer's payload (romnet_proto.h), at tx + 4: flags, useq, ulen, and the UP frame held, if any (its data
// is in place already, written there as the Amiga read it out: only its head and CRC go in now).
static uint32_t net_answer(void) {
    romnet_t *r = &L->net;
    volatile uint8_t *o = L->tx + 4;
    // OPEN from the knock on: the main board brings its DOWN during the driver's knock wait (link.c's NET POLL).
    uint8_t f = (r->state >= RS_UNLOCK ? RN_NF_OPEN : 0) | (r->up_held ? RN_NF_UP : 0) | (r->state == RS_DOWNWAIT ? RN_NF_WANTED : 0);
    if (r->down_done) f |= r->down_ok ? RN_NF_DELIVERED : RN_NF_REFUSED;
    o[0] = f;
    o[1] = r->up_seq;
    uint32_t ulen = r->up_held ? r->up_len : 0;
    o[2] = (uint8_t)ulen;
    o[3] = (uint8_t)(ulen >> 8);
    if (!r->up_held) return 4;
    r->up_out = true;
    put32(L->tx + 8 + ulen, r->up_crc);
    return 4 + ulen + 4;
}

romnet_t *link_net(void) { return &L->net; }
uint8_t *link_net_up(void) { return L->tx + 8; }
bool link_responding(void) { return responding; }
const uint8_t *link_net_down(uint32_t *len, uint8_t *seq) {
    *len = get16(L->rx + 3);
    *seq = *(volatile uint8_t *)(L->rx + 5);
    return L->rx + 6;
}

// The answer, loaded: READY. (st, plen: as handle's.)
static void respond(int st, uint32_t plen) {
    if (st != ST_OK) { L->errors++; plen = 0; }
    uint32_t len = 2 + plen;   // cmd, status, payload
    L->tx[0] = (uint8_t)len;
    L->tx[1] = (uint8_t)(len >> 8);
    L->tx[2] = L->rx[0];
    L->tx[3] = (uint8_t)st;
    arm_rx();                  // the response read clocks bytes in too: catch them to see it end
    arm_tx(2 + len);
    responding = true;
    gpio_put(WIFIROM_LINK_READY_PIN, 1);
}

void link_net_answer(void) {
    if (!L->deferred) return;
    L->deferred = false;
    respond(ST_OK, net_answer());
}

void link_poll(void) {
    if (rx_dma < 0 || L->deferred) return;   // (a NET POLL waits for its answer: link_net_answer)
    uint32_t n = rx_count();
    if (n == 0 || !gpio_get(WIFIROM_LINK_NCS_PIN)) return;   // nothing yet, or the transaction is still going
    if (responding) {   // the main board has read the response
        idle();
#ifndef LINK_NO_FW
        if (F && F->boot_req) fw_slot_reboot(F);   // FW_BOOT's answer is out: now
#endif
        return;
    }
    L->frames++;
    uint32_t plen = 0;
    int st = handle(n, &plen);
    if (st == ST_DEFER) { L->deferred = true; return; }
    respond(st, plen);
}
