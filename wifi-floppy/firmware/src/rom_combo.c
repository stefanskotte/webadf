// The combined board's side of the ROM host: see rom_combo.h. WF_ROM_HOST builds only (CMakeLists.txt).
#include "rom_combo.h"

#include <stdio.h>
#include <string.h>
#include "hardware/address_mapped.h"   // XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE
#include "hardware/flash.h"
#include "hardware/gpio.h"
#include "hardware/psram.h"         // psram_get_size (rev D's PSRAM check)
#include "hardware/sync.h"         // __dmb
#include "pico/flash.h"
#include "pico/platform.h"   // panic
#include "pico/time.h"
#include "adapter_link.h"
#include "net_echo.h"
#include "net_setting.h"
#include "rom_client.h"
#include "rom_host.h"
#include "rom_jobs.h"    // ROM_WROM_MAX
#include "rom_psram.h"
#include "rom_xfer.h"
#include "link_clock.h"   // LINK_SCK_FAST
#include "rom_report.h"   // rom_kick_short
#include "romnet_router.h"
#include "transport.h"
#include "wf_log.h"
#if WF_BOARD_REVD
#include "adapter_fw.h"
#include "adapter_rescue.h"
#include "swd_pico.h"
#include "swd_rp2350.h"
#endif

// transport_tls.c's (no header of its own: main.c declares them the same way)
transport_t *tls_transport(void);
void tls_set_idle(void (*fn)(void));

// ---------------------------------------------------------------- the boards' link pins (spec section 2)
// ONE place for both tables. The build chooses the board (CMake WF_BOARD: pim726, the default, or revd); combo_board_check
// (main.c, at boot) refuses to drive either table on the other board.
//
// Rev B trial (Ruling 7): the PIM726 on the WiFiFloppy PCB, one adapter on port A on the module's spare edge pins:
// READY GP17, nCS GP20, SCK GP26 (SPI1 SCK), MOSI GP27 (SPI1 TX), MISO GP28 (SPI1 RX). The rev B netlist leaves GP14-17,
// GP20 and GP26-28 unconnected (wifi-floppy/hardware/wifi_floppy.kicad_sch: U1 pads 19-22, 26, 31, 32, 34 on
// unconnected-(...) nets; GP21 is the buzzer, not used here), and nothing in the floppy firmware drives them (board.c:
// GP0-13, 18, 19, 22; the radio 23-25, 29). The PIM726 ties GP26/27/28 to GP40/41/42 through 1k on the module: those
// stay Hi-Z, no pulls. No RUN or SWD (the combined board updates the adapter over the link: adapter_update.h;
// adapter_link.c never drives them), no 5 V sense (the port counts as powered while the adapter answers HELLO), no
// Amiga /RST (restarts use the adapter's software trap). Port B is not fitted.
static const link_board_t BOARD_PIM726_ROMTRIAL __attribute__((unused)) = {
    .ports = 1,
    .port = {
        {.spi = 1, .run = -1, .swdio = -1, .swclk = -1, .ready = 17, .miso = 28, .ncs = 20, .sck = 26, .mosi = 27,
         .vsense = -1},
        {.spi = 0, .run = -1, .swdio = -1, .swclk = -1, .ready = -1, .miso = -1, .ncs = -1, .sck = -1, .mosi = -1,
         .vsense = -1},
    },
    .reset_out = -1,
    .reset_in = -1,
    .hiz = {40, 41, 42, -1, -1, -1},
};

// Rev D: rev C (the RP2350B on our PCB, every floppy GPIO where the PIM726 has it: board.c's BOARD_PIM726 unchanged)
// plus the wifirom main board's two FFC ports (J10 ROM A, J11 ROM B) and the Amiga reset line (J12, Q10). THIS TABLE IS
// THE FIRMWARE'S ONE COPY of the rev D pin map and MUST MATCH hardware/rev-d/verify_pins.py's ROMLINK (which checks the
// routed board against it) and hardware/rev-d/README.md's "ROM link pin map" (branch feat/rev-d; the layout re-assigned
// the slow lines in 5e578332). The layout may still swap slow lines (RUN, READY, SWD, nCS, VSENSE, the reset pair): change
// them here, in ROMLINK and in the README together (REVD_STRAP_GPIO below follows port B's RUN by itself).
//   port A: SPI0  MISO GP32 (RX)  SCK GP34  MOSI GP35 (TX)  nCS GP36  READY GP33  RUN GP28  SWDIO GP30  SWCLK GP31
//   port B: SPI1  MISO GP40 (RX)  SCK GP42  MOSI GP43 (TX)  nCS GP44  READY GP41  RUN GP37  SWDIO GP38  SWCLK GP39
//   VSENSE_A GP45 (ADC5), VSENSE_B GP46 (ADC6): the port's +5V halved (10k/10k)
//   RST_DRV GP27: high turns Q10 on, which pulls the Amiga's /RST low (R60 10k holds the gate low in reset)
//   RST_SENSE GP26: the Amiga's /RST through R61 10k
// Every link line but RUN goes through 33R at the MCU; RUN has 10k to +3.3V (R47, R57). No 1k module links: rev C left
// the PIM726's GP26-28/GP40-42 pairs out, so nothing is held Hi-Z here.
static const link_board_t BOARD_REVD = {
    .ports = 2,
    .port = {
        {.spi = 0, .run = 28, .swdio = 30, .swclk = 31, .ready = 33, .miso = 32, .ncs = 36, .sck = 34, .mosi = 35,
         .vsense = 45},
        {.spi = 1, .run = 37, .swdio = 38, .swclk = 39, .ready = 41, .miso = 40, .ncs = 44, .sck = 42, .mosi = 43,
         .vsense = 46},
    },
    .reset_out = 27,
    .reset_in = 26,
    .hiz = {-1, -1, -1, -1, -1, -1},
};
// The SPI blocks' pin rules (RX = 4k, SCK = 4k+2, TX = 4k+3; SPI0 on GPIO 32-39, SPI1 on 40-47), as verify_pins.py checks
_Static_assert(32 % 4 == 0 && 34 % 4 == 2 && 35 % 4 == 3 && 40 % 4 == 0 && 42 % 4 == 2 && 43 % 4 == 3, "rev D SPI pins");

#if WF_BOARD_REVD
#define COMBO_LINK_BOARD BOARD_REVD
#define COMBO_BOARD_NAME "rev D"
#else
#define COMBO_LINK_BOARD BOARD_PIM726_ROMTRIAL
#define COMBO_BOARD_NAME "rev B trial (PIM726)"
#endif

// Rev D's strap: port B's RUN (GP37) has 10k to +3.3V on the board (R57: the adapter's reset, pulled up whether or not
// an adapter is fitted or powered). With the RP2350's own pull-down on (~50k) a rev D reads it high; the PIM726 and rev C
// don't reach GP30-39 at all (the module's edge has GP0-29 and GP40-47; rev C README: GPIO30-46 unreached), so it reads
// low there. Port A's RUN (GP28 since the rev D layout's 5e578332) is NOT used: on the PIM726 GP28 is a header pin with
// a 1k twin to GP42 and is the trial's own SPI1 MISO, which a fitted adapter may hold high -- a trial could read as a
// rev D. Reading is all this does: no pin is driven, and it is left an input without pulls (the 10k does the rest).
// (The PSRAM size is no second witness for the trial image: its build reads the board header's 8 MB, not the part, so
// it says 8 MB on a rev D too. A rev D image does read the part: PICO_AUTO_DETECT_PSRAM_SIZE, checked first.)
#define REVD_STRAP_GPIO 37
_Static_assert(REVD_STRAP_GPIO >= 30 && REVD_STRAP_GPIO <= 39, "the strap must be a GPIO the PIM726 doesn't reach");
static bool revd_strap(void) {
    _Static_assert(REVD_STRAP_GPIO == 37, "the strap is port B's RUN: keep BOARD_REVD.port[1].run and it together");
    const uint pin = REVD_STRAP_GPIO;
    gpio_init(pin);
    gpio_set_dir(pin, GPIO_IN);
    gpio_pull_down(pin);
    busy_wait_us(20);   // 10k against ~50k on a few pF: settled in well under a microsecond
    bool high = gpio_get(pin);
    gpio_disable_pulls(pin);
    return high;
}

static bool s_board_ok;   // combo_board_check said this build's table is the board's
static bool s_board_revd; // ... and rev D's strap read (the hardware, whichever image runs)

bool combo_board_check(char *why, size_t n) {
    if (n) why[0] = 0;
#if WF_BOARD_REVD
    // The 16 MB PSRAM first: this image's PSRAM sections are laid out for it (pico_override_psram_size in
    // CMakeLists.txt), and the SDK's size detection (PICO_AUTO_DETECT_PSRAM_SIZE) puts a bus fault over whatever the
    // part does not have, so a board whose PSRAM reads back smaller must not run this image at all.
    extern uint32_t __psram_start__, __psram_end__;
    const size_t need = (size_t)((uintptr_t)&__psram_end__ - (uintptr_t)&__psram_start__);
    const size_t have = psram_get_size();
    if (have < need) {
        snprintf(why, n, "PSRAM reads %u KB, this rev D image needs %u KB (an 8 MB part, or none detected): not a rev D",
                 (unsigned)(have / 1024u), (unsigned)(need / 1024u));
        s_board_ok = false;
        return false;
    }
    s_board_ok = s_board_revd = revd_strap();
    if (!s_board_ok) snprintf(why, n, "no rev D strap (RUN_B GP37 reads low): rev C? the ROM link stays off");
#else
    s_board_revd = revd_strap();
    s_board_ok = !s_board_revd;
    if (!s_board_ok)
        snprintf(why, n, "this is a rev D board (RUN_B GP37 pulled up): the trial pins would drive its Amiga reset "
                         "(GP27): the ROM link stays off; install the rev D combined firmware");
#endif
    return s_board_ok;
}

const char *combo_board_name(void) { return COMBO_BOARD_NAME; }
// The hardware for the server's firmware line: a rev D is offered the rev D image even while the trial image runs on it
// (its ROM link off: combo_board_check), so an OTA brings the right one.
const char *combo_board_hw(void) { return s_board_revd ? "revd" : "pim726"; }

// ---------------------------------------------------------------- the flash map
// The floppy's settings sectors, each one 4 KB sector counted down from the top of the 16 MB part: -1 token, -2 config,
// -3 fw_state, -4 display, -5 drive_store, -6 override, -7 the boot trail, -8 the board key (qb_store.h); quick boot's
// region is 8224K..10784K, above partition B (partitions.json: A 32K+4096K, B 4128K+4096K). The ROM side takes the two
// sectors below the eight, far above quick boot's, and outside both partitions:
//   -9  romnet's on/off setting (net_setting.c, NET_SETTING_SECTOR_FROM_TOP=9 from CMakeLists.txt) -- on the main board
//       the seventh, which is the floppy's boot trail here;
//   -10 the adapters' firmware update record (rom_host.h env->rec_*) -- on the main board the fourth, the floppy's
//       display store here.
// -11 is the floppy's again: the remembered Wi-Fi channels (chan_store.c).
// The install UF2 writes neither (make_install_uf2.py: nothing past partition B's end).
#define RC_NET_SECTOR 9
#define RC_AU_SECTOR  10
#define RC_AU_FLASH_OFFSET (PICO_FLASH_SIZE_BYTES - RC_AU_SECTOR * FLASH_SECTOR_SIZE)
_Static_assert(NET_SETTING_SECTOR_FROM_TOP == RC_NET_SECTOR, "romnet's setting is the ninth sector from the top");
_Static_assert(RC_AU_FLASH_OFFSET >= 10784u * 1024u, "the ROM records sit above quick boot's region");
_Static_assert(AU_REC_BYTES == FLASH_PAGE_SIZE, "the record is one page");

// ---------------------------------------------------------------- state

static combo_board_t s_b;
static device_client_t *s_dc;
static rom_client_t s_client;
static const char *const *s_token;
static rom_host_rc_t s_rc;
// The poll body (a romJob beside the floppy's fields), the status report's body and request (the `rom` object), the job
// a poll brought: PSRAM (device_client.h DC_*_COMBO_BYTES; not zeroed: device_client clears or fills each first, and
// s_job is cleared by rc_take_job before each read).
static __uninitialized_psram("rcpoll") char s_poll_body[DC_POLL_BODY_COMBO_BYTES];
static __uninitialized_psram("rcsbody") char s_status_body[DC_STATUS_BODY_COMBO_BYTES];
static __uninitialized_psram("rcsreq") char s_status_req[DC_STATUS_REQ_COMBO_BYTES];
static __uninitialized_psram("rcjob") rc_job_t s_job;
static bool s_job_taken;   // a 200 body was read since the last combo_job_due (s_job holds its romJob, or seq 0)

// romnet's link pump: the main board's console runs it (rom_console.c rom_console_idle, net_enable); here core1 runs
// it from the poll loop's top, from every millisecond a TLS read or write waits (tls_set_idle), and from the ROM host's
// waits -- never inside one of the ROM host's steps (s_pump_ok false around them). Between the steps of a run (an upload
// frame by frame, rom_jobs.h) it runs: the adapter takes NET frames between an upload's. Its exchanges never wait
// (link_x_*: an exchange of the ROM host's in flight on its port makes its POLL wait for the next pass, and the reverse).
static __uninitialized_psram("rcecho") net_echo_t s_echo;   // (combo_init clears it)
static bool s_pump_ok, s_in_pump;
static uint32_t s_pump_rest_until, s_enable_at;
#define PUMP_POLL_MS   200     // a NET POLL's wait for READY (rom_console.c NETECHO_POLL_MS)
#define PUMP_REST_MS   1000    // after a failed NET POLL (no adapter answering): no pumping for this long
#define ENABLE_RETRY_MS 10000  // the saved setting's router: tried again this often until the adapter takes it

// The adapters' update record (rom_host.h env->rec_*): a write is kept here (SRAM: flash_safe_execute programs from
// it) and goes to flash from core0's loop, under core0's own store rule (combo_flash_service). core1 fills the page and
// then moves s_au_gen; core0 writes until s_au_done catches up. A page core0's lockout caught mid-copy is written torn,
// but its gen moves only after the copy, so the whole page is written again on a later pass. Power lost before that
// rewrite leaves the torn page in flash: au_rec_decode refuses it (the record's magic and CRC-32, host-tested on every
// split in test_adapter_update.c), so it reads as no record -- the update is tried again, never a wrong one taken.
static uint8_t s_au_page[AU_REC_BYTES];
static bool s_au_have;                       // (core1's)
static volatile uint32_t s_au_gen, s_au_done;

static uint32_t now_ms(void) { return to_ms_since_boot(get_absolute_time()); }

// ---------------------------------------------------------------- the pump

static bool drop_up(void *ctx, const uint8_t *d, size_t n) { (void)ctx; (void)d; (void)n; return true; }

// The pump's exchanges without waiting (adapter_link.h link_x_*): a NET POLL built once (net_echo_request) and sent, its
// answer taken (net_echo_answer) at the pass that finds it in; PUMP_POLL_MS its deadline, never a wait. A POLL with a
// DOWN is answered once the Amiga has taken it (a few ms): the passes between go on meanwhile.
static link_x_t s_px;
static bool s_preq;   // a POLL built, its answer not in yet
static size_t s_preq_n;
static __uninitialized_psram("rcpreq") uint8_t s_preq_buf[NET_ECHO_REQ_MAX];
static __uninitialized_psram("rcpans") uint8_t s_pans[NET_ECHO_ANS_MAX];
static link_status_t pump_poll(void) {
    if (!s_preq) { s_preq_n = net_echo_request(&s_echo, s_preq_buf); s_preq = true; }
    size_t got = 0;
    link_status_t s = link_x_call(&s_px, s_echo.port, s_preq_buf, s_preq_n, s_pans, sizeof s_pans, &got, PUMP_POLL_MS);
    if (s == LINK_E_PENDING) return s;
    s_preq = false;
    net_echo_answer(&s_echo, s, s_pans, got);
    return s;
}
static void pump_drop(void) { link_x_cancel(&s_px); s_preq = false; }

// The router on for the adapter on port (rom_console.c net_enable, quiet), a step a pass: its HELLO (an UP held for a
// NET POLL makes it BUSY: drained by one POLL, up to 3 times), then on if its proto has NET. s_en_port -1: none under way.
static int8_t s_en_port = -1;
static uint8_t s_en_tries;
static bool s_en_drain;
static void enable_step(void) {
    const int port = s_en_port;
    if (s_en_drain) {
        if (pump_poll() == LINK_E_PENDING) return;
        s_en_drain = false;
    }
    link_hello_t h;
    link_status_t s = link_x_hello(&s_px, port, &h, LINK_WAIT_QUICK);
    if (s == LINK_E_PENDING) return;
    if ((s == LINK_E_BUSY || s == LINK_E_BUSY_MENU) && s_en_tries < 3) {   // an UP held for a NET POLL: drained
        s_en_tries++;
        net_echo_reset(&s_echo, port);
        s_echo.up_fn = drop_up;
        s_en_drain = true;
        return;
    }
    s_en_port = -1;
    if (s || h.proto < LINK_PROTO_NET) return;
    net_echo_reset(&s_echo, port);
    s_echo.up_fn = romnet_router_up;
    s_echo.down_fn = romnet_router_down;
    romnet_router_set(true);
    s_echo.on = true;
    wf_logf(WF_INFO, "romnet: on, adapter %c: the Amiga is 10.42.0.2, its gateway and DNS 10.42.0.1", 'A' + port);
}

static void disp_publish(void);
static bool pump_port_held(void);   // (rev D: a rescue over SWD holds romnet's port)

void combo_pump(bool may_enable) {
    disp_publish();   // (the OLED's ROM page: the last look, at most every COMBO_DISP_MS; no link calls)
    if (!s_pump_ok || s_in_pump || pump_port_held()) return;
    const uint32_t t = now_ms();
    if ((int32_t)(t - s_pump_rest_until) < 0) return;
    s_in_pump = true;
    int net_port;
    if (s_echo.on && s_echo.down_fn == romnet_router_down && (!net_setting_on(&net_port) || net_port != s_echo.port)) {
        // The web app's switch off (net_setting.h): the router stops, as the main board's `rom net off` stops it; or
        // another port: stopped here, and on again on that port at the next enable.
        s_enable_at = t;
        pump_drop();
        s_echo.on = false;
        romnet_router_set(false);
        wf_logf(WF_INFO, "romnet: off (the web app's setting)");
    } else if (!s_echo.on) {
        int port;
        if (s_en_port >= 0) {
            if (!net_setting_on(&port) || port != s_en_port) { pump_drop(); s_en_port = -1; s_en_drain = false; }
            else enable_step();
        } else if (may_enable && (int32_t)(t - s_enable_at) >= 0 && net_setting_on(&port) && link_power_state(port) != 0) {
            s_enable_at = t + ENABLE_RETRY_MS;
            s_en_port = (int8_t)port;
            s_en_tries = 0;
            s_en_drain = false;
            enable_step();
        }
    } else {
        link_status_t st = pump_poll();
        if (st != LINK_OK && st != LINK_E_PENDING) s_pump_rest_until = now_ms() + PUMP_REST_MS;
        // A session open: romnet.device runs on the Amiga (Transfer's engine takes the driver as live: rom_xfer.c).
        if (s_echo.down_fn && s_echo.open) romnet_router_driver_seen();
    }
    s_in_pump = false;
}

static void tls_idle(void) { combo_pump(false); }

// ---------------------------------------------------------------- the ROM host's env

static void env_service(void *ctx) { (void)ctx; if (s_b.tick) s_b.tick(); combo_pump(false); }
static uint32_t env_now(void *ctx) { (void)ctx; return now_ms(); }
#if WF_BOARD_REVD
// Rev D (16 MB PSRAM): the ROM image buffer is its own, never the update stage, so an add, a Boot once or a menu fetch
// never meets "no memory" during a board OTA or a quick boot store (spec section 3). Sized for a 1 MB ROM (webadf#17:
// 32-bit pairs' 1 MB images) and its WROM header, though rom_jobs takes no more than ROM_WROM_MAX until #17 lands
// (env_image gives it ROM_WROM_MAX). Only core1 uses it, for the one run at a time (rom_host.h: lent from a job's or a
// fetch's start to its end): nothing else can hold it, and the update stage is never touched (env_image_done gives
// nothing back to the floppy).
#define COMBO_ROM_IMAGE_BYTES (WROM_HEADER + 1024u * 1024u)
_Static_assert(COMBO_ROM_IMAGE_BYTES >= ROM_WROM_MAX, "the own buffer holds at least what rom_jobs needs");
static __uninitialized_psram("romimg") uint8_t s_rom_image[COMBO_ROM_IMAGE_BYTES];   // (filled before each read)
#endif
static uint8_t *env_image(void *ctx, uint32_t *cap) {
    (void)ctx;
#if WF_BOARD_REVD
    *cap = ROM_WROM_MAX;   // (the buffer is larger: an answer is never taken past what a ROM can be today)
    return s_rom_image;
#endif
    uint32_t c = 0;
    uint8_t *buf = s_b.image ? s_b.image(&c) : NULL;
    if (!buf || c < ROM_WROM_MAX) return NULL;
    *cap = ROM_WROM_MAX;   // (the stage is larger: an answer is never taken past what a ROM can be)
    return buf;
}
static bool env_image_busy(void *ctx) {
    (void)ctx;
#if WF_BOARD_REVD
    return false;   // (its own buffer: never held by anything else)
#else
    return s_b.image_busy && s_b.image_busy();
#endif
}
static void env_image_done(void *ctx) {
    (void)ctx;
#if !WF_BOARD_REVD   // (rev D: its own buffer, nothing borrowed)
    if (s_b.image_done) s_b.image_done();
#endif
}
static const uint8_t *env_rec_read(void *ctx) {
    (void)ctx;
    return s_au_have ? s_au_page : (const uint8_t *)(XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE + RC_AU_FLASH_OFFSET);
}
static bool env_rec_write(void *ctx, const uint8_t page[AU_REC_BYTES]) {
    (void)ctx;
    memcpy(s_au_page, page, AU_REC_BYTES);
    s_au_have = true;
    __dmb();
    s_au_gen++;   // flash: from core0, once the drive is idle (combo_flash_service)
    return true;
}
// romnet's figures for the status's diag object (rom_host.h env->net_diag): this pump's, and the router's NAT.
static void env_net_diag(void *ctx, rom_diag_net_t *out) {
    (void)ctx;
    memset(out, 0, sizeof *out);
    out->known = true;
    out->on = s_echo.on && s_echo.down_fn == romnet_router_down;
    out->open = s_echo.open;
    out->port = s_echo.port;
    out->polls = s_echo.polls; out->ups = s_echo.ups; out->downs = s_echo.downs; out->dropped = s_echo.dropped;
    out->refused = s_echo.refused; out->errors = s_echo.errors;
    romnet_router_counts(&out->nat_out, &out->nat_in, &out->nat_drops, &out->live);
}

#if WF_BOARD_REVD
// ---------------------------------------------------------------- the adapter rescue over SWD (rev D)
// adapter_rescue.h has the rules; this is the board's half: the port's SWD and RUN pins, its 5 V (looked at before
// every step: never feed an unpowered adapter), the SWD bit-banged on core1 (swd_pico.h; every PIO state machine stays
// the floppy's and the radio's), and the reset afterwards. It is a run in the ROM host's one slot (rom_host.h
// env->rescue_*), stepped from the poll loop like a job: each step a bounded slice of SWD (adapter_rescue.h), so the
// floppy's network side runs between them. While it holds a port, the watch leaves the port alone (rom_host.c) and so
// does romnet's pump (combo_pump: the other port's romnet runs on). The Amiga loses its ROM while the adapter is
// halted and reset: the web asks the person first (the rescue job), and the automatic rescue acts only on a blank
// adapter, which serves the Amiga nothing.
static struct {
    bool on;
    int port;
    bool automatic;
    uint32_t t0;
    swd_pico_t pins;   // (core1's only)
    swd_io_t io;
    rp_t rp;
    rescue_run_t run;
} s_rs;

static void rescue_tick(void *ctx) { (void)ctx; if (s_b.tick) s_b.tick(); }
static uint32_t rescue_now(void *ctx) { (void)ctx; return now_ms(); }
static void rescue_progress(void *ctx, int pct) {
    wf_logf(WF_INFO, "adapter %c rescue: %d%%", 'A' + *(const int *)ctx, pct);
    rom_host_rescue_progress(pct);   // the card's "rescuing NN%"
}

// The adapter's RUN low for 10 ms, then let go (its 10k pulls it up): a full chip reset, which boots its flash.
static void adapter_reset(int port) {
    const int run = link_get_board()->port[port].run;
    if (run < 0) return;
    gpio_init((uint)run);
    gpio_put((uint)run, 0);
    gpio_set_dir((uint)run, GPIO_OUT);
    sleep_ms(10);
    gpio_set_dir((uint)run, GPIO_IN);
    gpio_disable_pulls((uint)run);
}

// The port's 5 V for the rescue's gate: three looks a millisecond apart, each low, before it counts as gone (one ADC
// sample low ended a rescue as unpowered and left the core halted: review 2026-12-02 item 6).
static bool rescue_powered(void *ctx) { return link_powered(*(const int *)ctx); }
static void rescue_wait_us(void *ctx, uint32_t us) { (void)ctx; sleep_us(us); }
static bool rescue_power_gone(int port) { return adapter_rescue_power_gone(rescue_powered, rescue_wait_us, &port); }

// The rescue's end, whichever way, unless the 5 V is gone for sure (then nothing is driven into it at all): debug off
// and the debug domain's power requests let go (rp_detach, whatever the attach reached), the SWD pins let go (Hi-Z, no
// pulls: swd_pico_end; not between steps -- SWCLK let go and taken again would clock a stray bit into the SWD
// protocol), and a core that was halted, or asked to halt, is reset by a RUN pulse (it never resumes; the reset boots
// what is in flash). (review 2026-12-02 items 6, 7)
static void rescue_finish(const char *err, bool power_gone) {
    const bool halted = adapter_rescue_halted(&s_rs.run);
    const bool powered = !power_gone && !rescue_power_gone(s_rs.port);
    if (powered) rp_detach(&s_rs.rp);
    swd_pico_end(&s_rs.pins);
    if (halted && powered) adapter_reset(s_rs.port);
    s_rs.on = false;
    wf_logf(err ? WF_WARN : WF_INFO, "adapter %c rescue%s: %s (%lu ms, %lu steps, %lu SWD WAITs)", 'A' + s_rs.port,
            s_rs.automatic ? " (blank check)" : "",
            err ? err : "romserve installed over SWD, the adapter reset", (unsigned long)(now_ms() - s_rs.t0),
            (unsigned long)s_rs.run.steps, (unsigned long)s_rs.rp.swd.waits);
}

static bool env_rescue_begin(void *ctx, int port, bool automatic, const char **err) {
    (void)ctx;
    const link_board_t *b = link_get_board();
    *err = RESCUE_ERR_NO_SWD;
    if (s_rs.on || port < 0 || port >= b->ports) return false;
    const link_port_pins_t *q = &b->port[port];
    if (q->swdio < 0 || q->swclk < 0 || q->run < 0 || q->vsense < 0) return false;
    *err = RESCUE_ERR_UNPOWERED;
    if (!link_powered(port)) return false;   // (the 5 V sense: never feed an unpowered adapter)
    *err = NULL;
    s_rs.on = true;
    s_rs.port = port;
    s_rs.automatic = automatic;
    s_rs.t0 = now_ms();
    swd_pico_begin(&s_rs.pins, &s_rs.io, (unsigned)q->swdio, (unsigned)q->swclk);
    adapter_rescue_begin(&s_rs.run, &s_rs.rp, &s_rs.io, rescue_tick, rescue_now, NULL,
                         automatic ? RESCUE_AUTO : RESCUE_INSTALL, adapter_fw, adapter_fw_len, adapter_rescue_tbyb_word,
                         adapter_rescue_pt, adapter_rescue_pt_len, rescue_progress, &s_rs.port);
    wf_logf(WF_INFO, "adapter %c rescue%s: started over SWD", 'A' + port, automatic ? " (blank check)" : "");
    return true;
}

static bool env_rescue_step(void *ctx, const char **err, uint32_t *wait_ms) {
    (void)ctx;
    *wait_ms = 0;
    if (!s_rs.on) { *err = "the rescue lost its place"; return true; }
    if (!link_powered(s_rs.port) && rescue_power_gone(s_rs.port)) {   // the 5 V gone meanwhile: stop, drive nothing more
        *err = RESCUE_ERR_UNPOWERED;
        rescue_finish(*err, true);
        return true;
    }
    if (!adapter_rescue_step(&s_rs.run, wait_ms)) return false;
    *err = adapter_rescue_err(&s_rs.run);
    rescue_finish(*err, false);
    return true;
}

static void env_rescue_cancel(void *ctx) {
    (void)ctx;
    if (s_rs.on) rescue_finish("cancelled", false);
}

// The automatic rescue's gate (adapter_rescue.h): a port whose 5 V is there and whose adapter has not answered one
// HELLO since, for ADAPTER_RESCUE_SILENT_MS, once per power-on. Asked by the ROM host while no run is under way.
static rescue_gate_t s_rescue_gate[LINK_PORTS];
static bool env_rescue_due(void *ctx, int *port) {
    (void)ctx;
    for (int p = 0; p < (int)link_get_board()->ports; p++) {
        const rom_port_t *look = rom_host_port_look(p);
        if (!look || link_get_board()->port[p].vsense < 0 || link_get_board()->port[p].swdio < 0) continue;
        if (!rescue_gate_step(&s_rescue_gate[p], look->powered, look->hello_st == LINK_OK, now_ms())) continue;
        wf_logf(WF_WARN, "adapter %c: powered and silent for %u s", 'A' + p, (unsigned)(ADAPTER_RESCUE_SILENT_MS / 1000u));
        *port = p;
        return true;
    }
    return false;
}

// romnet's pump stays off the port a rescue holds (its adapter is halted: a NET POLL would only wait out its timeout).
static bool pump_port_held(void) {
    if (!s_rs.on) return false;
    int port = s_echo.port;
    if (!s_echo.on && !net_setting_on(&port)) return false;
    return port == s_rs.port;
}
#else
static bool pump_port_held(void) { return false; }
#endif

void combo_init(const combo_board_t *b) {
    s_b = *b;
    memset(&s_echo, 0, sizeof s_echo);
    // A board this build's table is not for (combo_board_check): no ports, so no link pin is ever driven.
    static const link_board_t NONE = {.ports = 0, .reset_out = -1, .reset_in = -1, .hiz = {-1, -1, -1, -1, -1, -1}};
    link_set_board(s_board_ok ? &COMBO_LINK_BOARD : &NONE);
    link_init();
    rom_host_env_t env;   // (copied by rom_host_init)
    memset(&env, 0, sizeof env);
    env.first_look_in_steps = true;   // core1 is the floppy's network side: the first look never waits (item 18)
    s_rc.c = &s_client;
    s_rc.token = NULL;   // (combo_attach: no request is made before it)
    rom_host_rc_env(&env, &s_rc);
    env.service = env_service;
    env.now_ms = env_now;
    env.image = env_image;
    env.image_done = env_image_done;
    env.image_busy = env_image_busy;
    env.rec_read = env_rec_read;
    env.rec_write = env_rec_write;
    env.net_diag = env_net_diag;
#if WF_BOARD_REVD
    // (rev D: SWD to both adapters; the trial has no SWD wires)
    env.rescue_begin = env_rescue_begin;
    env.rescue_step = env_rescue_step;
    env.rescue_cancel = env_rescue_cancel;
    env.rescue_due = env_rescue_due;
    for (int p = 0; p < LINK_PORTS; p++) rescue_gate_init(&s_rescue_gate[p]);
    // The carried image's TBYB word, found again here: the build's generated offset must be the image's (it is the
    // one word the rescue changes).
    {
        uint32_t off = 0;
        uint16_t fl = 0;
        if (!adapter_image_type(adapter_fw, adapter_fw_len, &off, &fl) || off != adapter_rescue_tbyb_word)
            panic("adapter rescue: adapter_fw's IMAGE_TYPE word is not at 0x%lx", (unsigned long)adapter_rescue_tbyb_word);
    }
#endif
    rom_host_init(&env);
    // Right at boot, before the radio: an adapter that took a staged update at this power-on keeps it on its first
    // HELLO answered (rom_host.h). At most 5 s, on core1: core0 has long been serving the floppy by now.
    const uint32_t t0 = now_ms();
    rom_host_boot_hello();
    wf_logf(WF_INFO, "rom: link %s (%u port%s), HELLO at boot %lu ms", s_board_ok ? COMBO_BOARD_NAME : "off: wrong board",
            (unsigned)link_get_board()->ports, link_get_board()->ports == 1 ? "" : "s", (unsigned long)(now_ms() - t0));
}

// ---------------------------------------------------------------- the poll and the status report

static bool s_ack_held;   // combo_hold_ack: a job's result not yet reported
void combo_hold_ack(bool held) { s_ack_held = held; }
static void hook_poll_params(void *ctx, uint32_t *rom_ack, uint32_t *rom_boot) {
    (void)ctx;
    const rom_poll_xfer_t *x;
    rom_host_poll_params(rom_ack, rom_boot, &x);   // (Transfer's: combo_poll_xfer, into the floppy's own parameters)
    if (s_ack_held) *rom_ack = ROM_ACK_NONE;       // (no romAck, no romBoot: device_client sends neither)
}
static void hook_take_body(void *ctx, char *body) {
    (void)ctx;
    rom_host_take_job(body, &s_job);   // the romJob out and blanked: its args are never read as the floppy's keys
    rom_host_take_body(body);          // Transfer over romnet's cursors (xfer.v, req.v; read, not blanked)
    s_job_taken = true;
}
static const char *hook_status_json(void *ctx) { (void)ctx; return rom_host_status_json(); }
static void hook_status_sent(void *ctx) { (void)ctx; rom_host_status_sent(); }
static void hook_status_heard(void *ctx) { (void)ctx; rom_host_status_heard(); }
static uint32_t hook_net_ack(void *ctx) { (void)ctx; return rom_host_net_ack(); }
static const char *hook_board(void *ctx) { (void)ctx; return combo_board_hw(); }
static const dc_rom_hooks_t s_hooks = {
    hook_poll_params, hook_take_body, hook_status_json, hook_status_sent, NULL,
    s_poll_body, (int)sizeof s_poll_body, s_status_body, (int)sizeof s_status_body, s_status_req, (int)sizeof s_status_req,
    hook_net_ack, hook_board, hook_status_heard,
};
// + 56: the floppy part's writeFail tail (2026-12-20, device_client.h), which rides before the rom object.
_Static_assert(ROM_HOST_STATUS_JSON_MAX + 1808 + 56 + 22 + 17 <= DC_STATUS_BODY_COMBO_BYTES, "the rom object with its diag fits");

void combo_attach(device_client_t *c, const char *host, int port, const char *host_header, const char *const *token,
               const char *key_hex, uint8_t *tcp_ring) {
    // A re-pairing (another token, maybe another account): a run of the old one's given up -- the link let go, the
    // image buffer back, its job not acked (rom_host_cancel). Nothing at the first entry.
    rom_host_cancel();
    s_dc = c;
    s_token = token;
    s_rc.token = s_token;
    rc_init(&s_client, tls_transport(), host, (uint16_t)port, host_header);
    dc_set_rom(c, &s_hooks);
    s_job.seq = 0;
    s_job_taken = false;
    static bool xfer_tried;
    if (!xfer_tried) {
        xfer_tried = true;
        if (rom_xfer_init_combo(&s_client, s_token, key_hex, tcp_ring))
            wf_logf(WF_INFO, "rom: Transfer over romnet ready (it serves while romnet's link is up, PaulaNET otherwise)");
    }
    tls_set_idle(tls_idle);
    s_pump_ok = true;
}

bool combo_between_polls(void) {
    // A run's steps (a job's, a fetch's, an adapter's firmware), the folder's pages: no pump inside a step (each is
    // whole: one exchange); between them, and between the passes, it runs (the adapter takes NET frames between an
    // upload's: rom_jobs.h "the run").
    s_pump_ok = false;
    bool owe = rom_host_between_polls();
    s_pump_ok = true;
    return owe;
}

bool combo_take_result(void) { return rom_host_take_result(); }

// A run that holds nothing yet (a job waiting for the stage the updater holds) does not hold the updater up in turn:
// else each would wait for the other until the job's cap (review 2026-12-02 item 19).
bool combo_run_busy(void) { return rom_host_job_busy() && !rom_host_job_waiting_memory(); }

// (The pump may run anywhere between two of a run's steps: a step is whole when it returns, and the pump is only ever
// called from the loop, from env_service between steps, and from tls_read's idle -- never inside a link exchange.)
bool combo_run_idle(void) {
    // a wait of the loop's own (a server outage's backoff): the run's steps on the link and its timers go on
    return rom_host_sleep(0);
}

bool combo_instead_of_poll(bool *owe) {
    // (the pump runs on: a file moving to or from the Amiga is romnet's frames; the HTTPS half waits in tls_read; a
    // run's download slice the same)
    return rom_host_instead_of_poll(owe);
}

static bool s_rom_ended;   // this hold was ended by the ROM host's hook (not by one of the floppy's wakes)

void combo_hold_begin(void) {
    s_rom_ended = false;
    rom_host_hold_begin();
}

bool combo_hold_hook(void) {
    // Never once any byte of the answer has been read: the server may have marked a job in it sent.
    if (dc_answer_started()) return false;
    s_pump_ok = false;   // (the watch's link calls)
    bool end = rom_host_hold_hook();
    s_pump_ok = true;
    if (end) s_rom_ended = true;
    return end;
}

// A poll the floppy cut short (a tap, a write landed) is no news for the ROM side: only one its own hook ended counts as
// interrupted to rom_host_hold_end (which owes a status for that), and the watch's own change, however it ended.
bool combo_hold_end(bool interrupted) { return rom_host_hold_end(interrupted && s_rom_ended); }

int combo_job_due(void) {
    if (!s_job_taken) return 0;
    s_job_taken = false;
    if (s_job.seq == 0) return 0;
    if (s_job.seq < 0 || (uint32_t)s_job.seq == rom_host_ack()) return -1;
    return 1;
}

void combo_job_skip(void) {
    wf_logf(WF_WARN, "rom: job %ld skipped (no usable seq, or acked already): no romAck for %u s", (long)s_job.seq,
            (unsigned)(ROM_HOST_JOB_PACE_MS / 1000u));
    rom_host_job_skip();
    s_job.seq = 0;
}

void combo_run_job(void) {
    rom_host_run_job(&s_job);   // started: stepped from the loop's ROM host calls until its result is in
    s_job.seq = 0;
}


// ---------------------------------------------------------------- Transfer: one Amiga, two engines

// romnet's link is up: its router on and the Amiga's driver heard lately.
static bool romnet_serves(void) { return rom_xfer_driver_live(); }

bool combo_paulanet_standby(const amiga_send_t *paulanet) {
    const bool rn = romnet_serves();
    // romnet's engine takes the socket only once PaulaNET's has let it go, and the other way round (amiga_tcp.c holds
    // one connection: a standing-by engine drops its own when idle, as_set_standby).
    rom_xfer_set_local_standby(!rn || paulanet->phase != AS_IDLE);
    static int logged = -1;
    if ((int)rn != logged) {
        logged = (int)rn;
        wf_logf(WF_INFO, "transfer: %s serves the Amiga", rn ? "romnet" : "PaulaNET");
    }
    return rn || !rom_xfer_idle();
}

void combo_poll_xfer(device_client_t *c) {
    if (!romnet_serves()) return;
    uint32_t ack, boot;
    const rom_poll_xfer_t *x;
    rom_host_poll_params(&ack, &boot, &x);
    if (!x) return;
    dc_set_send(c, x->xfer_ack, x->rx);
    if (x->req_on) dc_set_req(c, x->req_ack, (int)x->proto, x->browse, x->write);
}

// ---------------------------------------------------------------- the OLED's ROM page (display.h)
// Two slots and a sequence, the display layout handoff's pattern (main.c): core1 fills the slot the sequence does not
// name, then moves it behind a barrier; core0 copies the named one and re-reads the sequence.
static disp_rom_t s_disp[2];
static volatile uint32_t s_disp_seq;   // 0: none yet
static uint32_t s_disp_at;

static uint8_t disp_port_state(const rom_board_t *b, int p, int fitted) {
    if (p >= fitted) return DISP_ROM_NOT_FITTED;
    const rom_port_t *q = &b->port[p];
    if (!q->powered) {
        const bool other = fitted > 1 && b->port[1 - p].powered;
        return other && rom_board_bus(b) == 32 ? DISP_ROM_ABSENT : DISP_ROM_OFF;
    }
    return q->hello_st == LINK_OK && q->list_st == LINK_OK ? DISP_ROM_OK : DISP_ROM_ERROR;
}

static void disp_build(disp_rom_t *d) {
    memset(d, 0, sizeof *d);
    const rom_board_t *b = rom_host_board();
    const int fitted = link_get_board()->ports;
    d->ports = (uint8_t)(fitted < 1 ? 1 : fitted > 2 ? 2 : fitted);
    d->link = DISP_LINK_DOWN;
    bool def_done = false;
    for (int p = 0; p < LINK_PORTS && p < 2; p++) {
        d->state[p] = disp_port_state(b, p, fitted);
        if (d->state[p] != DISP_ROM_OK) continue;
        const link_list_t *l = &b->port[p].list;
        if (l->current >= 0 && l->current < l->count)
            rom_kick_short(&l->img[l->current], d->serving[p], sizeof d->serving[p]);
        if (!def_done && l->selected >= 0 && l->selected < l->count) {
            rom_kick_short(&l->img[l->selected], d->def, sizeof d->def);
            def_done = true;
        }
        if (d->link == DISP_LINK_DOWN) {
            uint32_t hz;
            bool fb;
            link_clock_info(p, &hz, &fb);
            d->link = fb ? DISP_LINK_FALLBACK : hz >= LINK_SCK_FAST ? DISP_LINK_FAST : DISP_LINK_SLOW;
        }
    }
    int port;
    d->net = !net_setting_on(&port) ? DISP_RN_OFF : romnet_router_on() ? DISP_RN_UP : DISP_RN_ON;
}

static void disp_publish(void) {
    const uint32_t t = now_ms();
    if (s_disp_seq && (int32_t)(t - s_disp_at) < COMBO_DISP_MS) return;
    s_disp_at = t;
    const uint32_t s = s_disp_seq;
    disp_build(&s_disp[(s + 1u) & 1u]);
    __dmb();
    s_disp_seq = s + 1u;
}

bool combo_disp_rom(disp_rom_t *out) {
    const uint32_t s = s_disp_seq;
    if (!s) return false;
    __dmb();
    *out = s_disp[s & 1u];
    __dmb();
    return s_disp_seq == s;
}

// ---------------------------------------------------------------- flash

static void au_program(void *page) {
    flash_range_erase(RC_AU_FLASH_OFFSET, FLASH_SECTOR_SIZE);
    flash_range_program(RC_AU_FLASH_OFFSET, (const uint8_t *)page, FLASH_PAGE_SIZE);
}

bool combo_flash_service(bool *ok) {
    *ok = true;
    const uint32_t gen = s_au_gen;
    if (gen != s_au_done) {
        __dmb();   // (the page as core1 filled it before moving gen)
        *ok = flash_safe_execute(au_program, s_au_page, 1000) == PICO_OK;
        wf_logf(*ok ? WF_INFO : WF_ERR, "adapter fw: record %s", *ok ? "saved" : "NOT saved");
        if (*ok) s_au_done = gen;
        return true;   // one write per pass: romnet's setting waits for the next
    }
    // romnet's switch to flash, when the web app changed it (net_setting.h: the poll's romNet; no rom console here)
    return net_setting_service();
}
