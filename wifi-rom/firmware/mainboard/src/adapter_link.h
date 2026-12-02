#pragma once
/*
 * The main board's end of the adapter link (the adapter's end: firmware/adapter/src/link.c, which documents
 * the frames and commands). One adapter per FFC port: on the main board port A on SPI0, port B on SPI1, the board the
 * SPI master (mode 3, 1 MHz), with the adapter's READY line and the port's 5 V sense. The pins come from the board's
 * table (link_board_t, link_set_board): another board (the WiFiFloppy with the ROM host) has its own.
 *
 * Every link pin stays an input (Hi-Z) until the port's 5 V is seen, as the main board requires: an
 * unpowered adapter must not be fed through its pins. (A board without the 5 V sense can't wait for it: its pins are
 * driven while it is asked, link_port_pins_t.vsense.)
 *
 * The calls below block until the adapter answers (an erase or a CRC over flash can take a second or two); none of
 * them disturbs the Amiga, which the adapter keeps serving from SRAM throughout. A loop that must never stop for one
 * (the network core's step machines: the watch, jobs, the adapters' own firmware, romnet's pump) uses the non-blocking
 * form instead, link_x_* below: the request goes out, and the answer is picked up by a later call once READY is up.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LINK_PORTS 2
#define LINK_PROTO 2        // HELLO byte 0 of an adapter that has ARRANGE and READ: the least the main board uses
#define LINK_PROTO_ONCE 3   // ... and once images (WRITE_BEGIN's flags, LIST's flag bit 2): Boot once needs it
#define LINK_PROTO_WANT 4   // ... and HELLO's want: the image the boot menu is fetching (the menu's library rows)
#define LINK_PROTO_PAGE 5   // ... the want's kind (a fetch, or a page of the ROM: library for the menu's folder: LIB_PAGE)
#define LINK_PROTO_FW   6   // ... and FW_BEGIN/DATA/END/BOOT (the adapter's own firmware, A/B slots), HELLO's fw byte
#define LINK_PROTO_STAGE 7  // ... FW_END stages (taken at the adapter's next power-on), FW_INFO, HELLO fw bits 4-5
#define LINK_PROTO_NET  9   // ... NET (romnet phase 3: a session's frames, adapter romnet_proto.h)
#define LINK_PROTO_STREAM 8 // ... LINKTEST (the link's self-test, adapter link_test.h), and SCK up to LINK_SCK_FAST_MAX
#define LINK_PHASE_MENU 6   // HELLO's phase while the boot menu runs (romswitch.h ROMSWITCH_*)
enum { LINK_PORT_A = 0, LINK_PORT_B = 1 };

#include "link_status.h"

const char *link_status_str(link_status_t s);

typedef struct {
    uint8_t proto, role, count, phase;
    int8_t current, selected;
    uint32_t serving_crc, reads, late, switches;
    uint32_t free;   // the largest image an upload can add (removed images' space counts: it compacts first)
    char fw[48];
    // proto 4: the image the boot menu is fetching over Wi-Fi (a ROM: library row chosen on the Amiga), 0, 0 when
    // none (and always before proto 4). Upload it with link_upload_fetch while it stands; the adapter boots it.
    uint32_t want_crc, want_size;
    // proto 5: the menu's ROM: folder wants a page of the library (want kind 2): entries from want_offset, at most
    // want_limit of them; answer with link_lib_page. want_page false when not (and always before proto 5).
    bool want_page;
    uint32_t want_offset;
    uint8_t want_limit;
    // proto 6: HELLO's fw byte (after the want): the slot running (0 A, 1 B, 3 none: unpartitioned, needs one SWD
    // install), on trial (not bought yet), an image FW_END checked waits in the idle slot. fw_known false when the
    // answer carries none (before proto 6, or a tail of a length this end doesn't know).
    bool fw_known;
    uint8_t fw_slot;
    bool fw_trial, fw_ready;
    bool fw_staged, fw_reverted;   // proto 7: an image staged in the idle slot; the one staged there was taken and reverted
} link_hello_t;

typedef struct {
    uint32_t offset, size, crc32;
    uint16_t ver, rev;
    bool kick, servable;
    bool once;   // a once image (Boot once): the adapter deletes it at the next reset or power-on (proto 3)
} link_image_t;

#define LINK_MAX_IMAGES 32
typedef struct {
    int count;
    int8_t selected, current;
    link_image_t img[LINK_MAX_IMAGES];
} link_list_t;

// An image on the link by identity (indices shift; the adapter matches crc + size).
typedef struct {
    uint32_t crc, size;
} link_ref_t;

#define LINK_READ_MAX 512   // READ's largest piece

// The board's link pins (one table per board; GPIO numbers, -1 where the board has none). ports: how many FFC ports are
// fitted (0..LINK_PORTS; port indices from ports on are "not fitted": never powered, every call LINK_E_UNPOWERED).
typedef struct {
    uint8_t spi;                        // the SPI block: 0 or 1 (its hardware pins: MISO = RX, nCS, SCK, MOSI = TX)
    int8_t run, swdio, swclk;           // the adapter's RUN and SWD: not driven by this firmware (left as reset leaves them)
    int8_t ready, miso, ncs, sck, mosi;
    // The port's 5 V, halved, on an ADC GPIO; -1: no sense. A port without one counts as powered while its adapter
    // answers (link_powered), and its pins are driven whenever it is asked (they can't wait for a 5 V nobody sees).
    int8_t vsense;
} link_port_pins_t;
#define LINK_HIZ_MAX 6
typedef struct {
    uint8_t ports;
    link_port_pins_t port[LINK_PORTS];
    int8_t reset_out;                   // high pulls the Amiga's /RST low (link_amiga_reset); -1 none
    int8_t reset_in;                    // the Amiga's /RST, read (link_amiga_in_reset); -1 none
    // GPIOs tied to a link pin through a resistor on the module (the PIM726 pairs GP26-28 with GP40-42): held Hi-Z with
    // no pulls (an RP2350 GPIO resets with its pull-down on, which would load the pin). -1 ends the list.
    int8_t hiz[LINK_HIZ_MAX];
} link_board_t;
// The wifirom main board's (main-board schematic, hardware/README.md).
extern const link_board_t LINK_BOARD_MAINBOARD;
// The board's table, once, before link_init (the table must outlive the firmware: a static const).
void link_set_board(const link_board_t *b);
const link_board_t *link_get_board(void);

// Sets up the pins and the lock: before core1 starts.
void link_init(void);
// Both cores use the link: every call below takes the lock for its exchange (link_upload for the whole upload).
// A caller that wants several exchanges in a row, or doesn't want to wait for the other core, takes it first:
// link_lock(ms) waits up to ms (UINT32_MAX: forever), false if the other core kept it. Recursive.
bool link_lock(uint32_t ms);
void link_unlock(void);
// A sequence a step machine spreads over many calls (an upload frame by frame, its caller's loop running between them:
// rom_jobs.c, adapter_update.c): link_seq_begin (waits up to ms, as link_lock) ... link_seq_end. Unlike link_lock, the
// lock itself is taken only for each exchange: romnet's NET frames (the pump) still go between the sequence's -- the
// adapter takes them between WRITE_DATA frames, they touch neither the store nor an upload under way (adapter link.c:
// only WRITE_BEGIN and FW_BEGIN close one) -- while every other command from the other core, and link_lock there,
// waits for the sequence's end. Nests on its own core.
bool link_seq_begin(uint32_t ms);
void link_seq_end(void);
// True if the port's 5 V is present (the adapter is powered: fitted, and the Amiga on). A port without a 5 V sense
// (link_port_pins_t.vsense -1): true while its adapter answers (LINK_QUIET_MAX timeouts in a row make it false), and
// when it has gone quiet, asked HELLO now (a quick one, LINK_PROBE_MS) to find out.
bool link_powered(int port);
// A fitted port with no 5 V sense (vsense -1): link_powered can only tell by an answer, so false says "nothing answered
// yet", not "off" (the combined board's trial pins; rom_host_boot_hello keeps asking such a port).
bool link_power_unsensed(int port);
#define LINK_QUIET_MAX 3
#define LINK_PROBE_MS  100

// One raw exchange: req[0..n) out, the answer's payload (after cmd and status) into out[0..max), *got bytes.
link_status_t link_call(int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got);
// The same, each wait for READY bounded by ready_ms.
link_status_t link_call_ms(int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got, uint32_t ready_ms);

// --- The non-blocking exchange: one request, its answer picked up later ---
//
// link_x_call sends req on port and returns: LINK_E_PENDING while the answer isn't in yet, then (a later call with the
// same x, req, out ...) the exchange's status as link_call_ms gives it, with the answer in out. The caller calls again
// from each pass of its loop; nothing in between is held: no lock, no wait (READY is watched LINK_X_SPIN_US right after
// the request, where most answers come in tens of microseconds; after that, looked at once a call). ready_ms is the
// answer's deadline from the request (LINK_E_TIMEOUT after it), checked at each call: a hung adapter costs its caller
// nothing but the deadline's passing, an adapter compacting its store (WRITE_BEGIN: LINK_WAIT_WRITE_BEGIN) the same.
// The request is sent from req at the first call that can send it (the port may still be finishing the last exchange,
// READY not yet dropped, or another exchange be in flight on it: LINK_E_PENDING, the request not sent yet: req must stay
// as it is until a status other than LINK_E_PENDING comes back); out is written only at the call that returns the
// status. An exchange not sent within ready_ms (at least LINK_X_SEND_MS) of the first try: LINK_E_TIMEOUT.
// The adapter's rules are kept as the blocking calls keep them (adapter link.c): one exchange at a time per port, the
// next request only once READY has dropped after the last answer was read, an answer nobody read (READY high before a
// request) read and dropped first. The blocking calls wait for an exchange in flight on their port (another core's), or
// answer LINK_E_BUSY_LOCAL (the same core's: it can't end while they wait). No BUSY retry here: a step machine sorts a
// BUSY itself (link_retry.h link_busy_next, a HELLO to tell the menu from a romnet session).
// Worst step on a 1 MHz link: a 1 KB WRITE_DATA written (~8 ms of SPI) plus the spin; at 4 MHz ~2 ms plus the spin.
#define LINK_X_SPIN_US 2000u
#define LINK_X_SEND_MS 3000u
// An answer whose command byte is not the request's (resp[2] != cmd) is a stale one when that byte is one the adapter
// can still owe: RN_LINK_CMD (a NET POLL the adapter deferred, link.c ST_DEFER, answers up to ~1 s later, perhaps from
// before a main-board reboot) or the command last given up on on that port (timed out or cancelled after it went out).
// The adapter drops a request that comes while it still owes or holds an answer (link.c: a deferred POLL's respond
// re-arms its receiver; a request clocked in while it is responding is taken as the answer's read), so the request was
// never handled: the stale answer is read and dropped and the request sent again, up to LINK_X_RESENDS times (then
// LINK_E_PROTOCOL), never reported as done. Any other byte is a garbled answer (frames carry no check) to a request that
// may have run: LINK_E_PROTOCOL at once, as the blocking calls answer it, never sent again.
#define LINK_X_RESENDS 3u
// After an exchange given up on (timed out or cancelled once sent), the port is unsure until an answer is read on it:
// before any request but a HELLO, a HELLO goes first (again every LINK_X_RESYNC_MS while unanswered, within the request's
// own time) and its answer, whichever request's it is, proves the adapter owes nothing: a late answer to the abandoned
// request is never taken as the next one's, even under the same command byte (a DELETE after a DELETE that timed out).
#define LINK_X_RESYNC_MS 300u
typedef struct {
    uint8_t state;      // 0 idle, 1 not sent yet (tried since t0), 2 sent: its answer due by due
    int8_t port;
    uint8_t cmd;        // the request's command byte (req[0]), checked against the answer's
    uint8_t resends;    // sent again after a stale answer (LINK_X_RESENDS at most)
    uint8_t resync;     // the frame in flight is the resync HELLO (LINK_X_RESYNC_MS), not the request
    uint32_t t0, due;   // time_us_32
} link_x_t;
link_status_t link_x_call(link_x_t *x, int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got,
                          uint32_t ready_ms);
// HELLO and LIST in that form (the parse as link_hello_ms / link_list_ms; a HELLO's proto sets the port's clock).
link_status_t link_x_hello(link_x_t *x, int port, link_hello_t *h, uint32_t ready_ms);
link_status_t link_x_list(link_x_t *x, int port, link_list_t *l, uint32_t ready_ms);
// Given up (a run cancelled, the watch set aside for a job): x idle again. An exchange in flight is left to the
// adapter: its answer, when it comes, is read and dropped before the port's next request (or its deadline passes).
void link_x_cancel(link_x_t *x);
static inline bool link_x_busy(const link_x_t *x) { return x->state != 0; }
// The port's power without waiting: 1 on, 0 off; -1 for a port with no 5 V sense that has gone quiet (link_powered
// would ask a HELLO now: ask it with link_x_hello, LINK_PROBE_MS, and take a timeout as off).
int link_power_state(int port);

// The port's SCK (link_clock.h): 1 MHz until a HELLO says proto 8, then LINK_SCK_FAST (4 MHz), back to 1 MHz for good
// if the fast clock keeps failing. link_set_sck sets one outright (`rom linkspeed`, up to LINK_SCK_FAST_MAX: adapter
// link.h LINK_SCK_MAX_HZ), 0 back to that policy. Returns the rate the SPI really runs at (a divisor of clk_peri).
#define LINK_SCK_FAST_MAX 16000000u
uint32_t link_set_sck(int port, uint32_t hz);

// The port's clock as the policy has it now (Board settings' ROM link details): the SCK in Hz (0: not fitted), and
// whether the fast clock fell back to the slow one for good (link_clock.h). A read of two words: no lock.
void link_clock_info(int port, uint32_t *sck_hz, bool *fell_back);

link_status_t link_hello(int port, link_hello_t *h);
link_status_t link_list(int port, link_list_t *l);
// The same with each wait for READY bounded by ready_ms (link_hello/link_list: LINK_WAIT_LONG). The watch asks
// with LINK_WAIT_QUICK, so a dead or wedged adapter can't hold a poll past its read timeout.
#define LINK_WAIT_LONG  20000
#define LINK_WAIT_QUICK 500
#define LINK_WAIT_LIST  3000   // LIST walks the store: hundreds of ms on real flash (bench 2026-11-27)
// WRITE_BEGIN may compact first: the adapter stops after a 15 s budget (link.c COMPACT_BUDGET_US) but always finishes
// the step it is in, and one 512 KB step at datasheet maximums (block erases ~2 s, page programs ~3 ms) runs past 20 s.
#define LINK_WAIT_WRITE_BEGIN 30000
link_status_t link_hello_ms(int port, link_hello_t *h, uint32_t ready_ms);
link_status_t link_list_ms(int port, link_list_t *l, uint32_t ready_ms);
link_status_t link_select(int port, int i);
link_status_t link_role(int port, int role);
link_status_t link_delete(int port, int i);
// The adapter's printf output since the last call, NUL-terminated.
link_status_t link_log(int port, char *buf, size_t max, size_t *got);
// The menu order (images not named follow in store order) and, def not NULL, the default: one settings write.
link_status_t link_arrange(int port, const link_ref_t *order, int n, const link_ref_t *def);
// Bytes [pos, pos+len) of the image img (len <= LINK_READ_MAX), from the adapter's flash.
link_status_t link_read(int port, link_ref_t img, uint32_t pos, uint8_t *buf, uint16_t len);
// Restart the running Amiga into image i now (i < 0: into the banner). See romswitch_trap.
link_status_t link_restart(int port, int i);
// romnet's transport spike (RESTART 0xfb, kb u16): kb KB each way (1..LINK_NETSPIKE_KB_MAX) between the running Amiga and
// the adapter, both checked; the result is in the adapter's LOG ("netspike  ..." lines, the last "netspike  done").
// LINK_E_ARGS on a 32-bit pair or an adapter whose firmware has no spike.
#define LINK_NETSPIKE_KB_MAX 512
link_status_t link_netspike(int port, int kb);
// Adds a whole image (the 68k's view, big-endian) to the adapter's store; *index = where it landed.
// progress (may be NULL) is called after each block with the bytes sent so far.
link_status_t link_upload(int port, const uint8_t *img, uint32_t size, int *index,
                          void (*progress)(uint32_t done, uint32_t total));
// The same with WRITE_BEGIN's flags (proto 3): LINK_UPLOAD_ONCE adds a once image (the adapter first deletes its other
// once images, but the running one). flags 0 sends the old 8-byte WRITE_BEGIN, which every adapter takes: link_upload.
#define LINK_UPLOAD_ONCE 0x01
link_status_t link_upload_flags(int port, const uint8_t *img, uint32_t size, uint8_t flags, int *index,
                                void (*progress)(uint32_t done, uint32_t total));
// The boot menu's fetch (HELLO's want): the image as a once image (WRITE_BEGIN flags LINK_UPLOAD_ONCE), each frame sent
// ONCE, with no BUSY wait: the adapter takes these frames while the menu shows only for the image it wants, and
// answers BUSY once the want is gone (Esc on the Amiga, a reset, its timeout), so the first answer other than ok ends
// the upload there (a frame resent after a timeout would be "bad arguments" and fail the fetch anyway). No RESTART
// after it: on WRITE_END the adapter boots the image itself.
link_status_t link_upload_fetch(int port, const uint8_t *img, uint32_t size, int *index,
                                void (*progress)(uint32_t done, uint32_t total));

// One frame of the adapter's own firmware update (FW_BEGIN 0x13, FW_DATA 0x14, FW_END 0x15, FW_BOOT 0x16, FW_INFO 0x17:
// link_frames.h builds them), with the READY waits of link_upload_waits (link_retry.h) and a BUSY wait for the banner or
// menu of at most busy_ms (0: none, LINK_E_BUSY_MENU at once). The caller holds the lock across an upload's frames
// (link_lock): the console's own upload would otherwise drop it on the adapter.
link_status_t link_fw_call(int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got,
                           uint32_t busy_ms);

// The boot menu's settings (menu_config.h's blob, little-endian, <= LINK_MENU_BLOB_MAX bytes) to the adapter, in
// pieces of LINK_MENU_PIECE; the adapter commits on the last piece when the blob checks (LINK_E_FLASH if it doesn't).
// LINK_E_UNKNOWN: an adapter whose firmware has no boot menu. link_menu_get reads the stored blob back into
// buf[0..cap): *len its length, 0 if none is stored (the menu uses its defaults); LINK_E_PROTOCOL if it doesn't fit.
#define LINK_MENU_BLOB_MAX 2304   // menu_config.h's MENU_BUF_SIZE: the most the adapter takes
link_status_t link_menu_set(int port, const uint8_t *blob, uint16_t len);
link_status_t link_menu_get(int port, uint8_t *buf, uint16_t cap, uint16_t *len);

// LIB_PAGE (proto 5): a page of the ROM: library for the boot menu's folder, the answer to HELLO's page want: the
// library has total entries, e[0..n) are entries offset..offset+n-1 (n <= the want's limit and LINK_LIB_PAGE_MAX;
// names Latin-1 printable, len <= LINK_LIB_NAME_MAX). Sent ONCE, no BUSY wait: the adapter takes it only while its
// menu waits for exactly that offset (BUSY: the want is gone or another). LINK_E_ARGS also for n or a len too big.
#define LINK_LIB_PAGE_MAX 20
#define LINK_ADAPTER_RX_MAX 1040   // the adapter's request buffer (adapter link.h LINK_RX_MAX): no frame may be longer
#define LINK_LIB_NAME_MAX 32
typedef struct {
    uint32_t crc, size;
    uint8_t len;
    char name[LINK_LIB_NAME_MAX];   // Latin-1, not NUL-terminated
} link_lib_entry_t;
link_status_t link_lib_page(int port, uint32_t total, uint32_t offset, const link_lib_entry_t *e, int n);

// Every command that can answer BUSY is asked again (link_retry.h) while the adapter's banner, start-up check or boot
// menu holds it, for up to LINK_BUSY_WAIT_MS (LINK_BUSY_UPLOAD_MS between the pieces of an upload), then
// LINK_E_BUSY_MENU. This hook (may be NULL) is told once a second how long it has waited,
// for the log.
typedef void (*link_wait_note_t)(int port, uint32_t waited_ms);
void link_set_wait_note(link_wait_note_t f);

// Hold the Amiga's /RST for ms (the main board: Q1 on GP20). On a 68000 this resets the chips only: use link_restart.
// A board without the line (reset_out -1): nothing happens; without reset_in, never "in reset".
void link_amiga_reset(uint32_t ms);
bool link_amiga_in_reset(void);
