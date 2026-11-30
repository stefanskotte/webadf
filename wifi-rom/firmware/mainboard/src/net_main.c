/*
 * Core0: the network side of the main board, the floppy firmware's provisioning flow trimmed to what a ROM
 * board needs (wifi-floppy/firmware/src/main.c core1_main is the full one):
 *
 *   radio up -> stored Wi-Fi? join it (three failed rounds: the setup page; rounds the router let the board on but
 *   gave no address: retried up to ten minutes first, join_patience.h) : the setup page (AP + portal)
 *   -> SNTP (TLS needs a clock) -> no token? register with the pairing code (refused: the setup page again)
 *   -> poll loop: long-poll with romAck for ROM jobs; report status, with the adapters' `rom` object
 *      (rom_report.c), every 60 s and whenever the adapters' answers change.
 *
 * The adapter watch: HELLO + LIST on both ports every WATCH_MS, also while a poll is held (from the transport's
 * interrupted() hook, which tls_read asks every millisecond while it waits). A change (a default chosen on the
 * Amiga's menu, an adapter coming or going) ends the hold and is reported at once. The console on core1 uses the
 * link too: adapter_link.c's lock keeps the two apart, and the watch skips a round while the console holds it.
 *
 * A delivered job (romJob) is run at once, one at a time, with no poll while it runs (rom_jobs.c); its result goes
 * out in a status report, with the adapters' fresh lists, before the next poll, which then acks it (romAck). The
 * image an add downloads, or a fetch reads back, sits in PSRAM (s_img).
 *
 * The boot menu's fetch: when the watch finds an adapter's HELLO naming a want (a ROM: library row chosen on the
 * Amiga's menu: link proto 4, a 16-bit board), the hold ends and, before the next poll, the ROM is downloaded by crc
 * and size and uploaded as a once image (rom_fetch_run); the adapter boots it. One at a time, never while a job runs
 * (both run here, on core0, one after the other). A want once tried isn't tried again while it stands
 * (rom_fetch_due); every step and failure goes to the log.
 * The menu's ROM: folder (link proto 5) the same way: a HELLO naming a page want ends the hold and, before the next
 * poll, the page is asked of the server (GET /api/device/rom/library) and handed over as one LIB_PAGE (rom_page_run);
 * one request at a time, fetches and pages alike (both here, one after the other). While an adapter shows its boot
 * menu the watch looks every WATCH_MENU_MS instead of WATCH_MS, so pages follow the scrolling.
 * Core1 drains the log and runs the USB console.
 *
 * The board's own firmware (the floppy's update path, fw_*.c compiled in place; rom_fw.h has the wire): an `update`
 * offer on the poll is checked (signature, anti-rollback) and run by the updater, one step per loop pass, without a
 * poll while it moves: downloaded into PSRAM (s_fw_stage), written into the other A/B slot once its state report is in,
 * then, after the last report, the Wi-Fi is left and the board reboots into it on trial (core1's fw_rom_service does
 * the reboot). A trial boot proves itself first (trial_run: a status report heard, within 5 minutes), reboots to buy
 * (fw_rom_boot_early buys, main.c), or gives up and the boot ROM goes back to the old slot. The adapters keep serving
 * the Amiga throughout: nothing here touches them.
 *
 * The adapters' own firmware (adapter_update.h): each watch tells it every adapter's version; an adapter whose version
 * isn't this board's (adapter_fw.h, the image it carries) gets the new image staged in its idle slot over the link,
 * before the next poll, whatever the Amiga does (it keeps serving), and takes it by itself at its next power-on; or at
 * once on the web's fwadapter job ("Update now"). Its state goes out as the `rom` object's adapterFwState, "updating
 * NN%" during an upload. A failure for good is saved (the fourth sector from the top) and not tried again by itself.
 * At boot every adapter is asked HELLO first thing (adapters_hello_early): one on trial keeps its new firmware.
 *
 * Why core0: on this board the CYW43 never answers when cyw43_arch_init runs on core1 (ioctl timeouts, "CLM
 * load failed"; bench 2026-11-27, firmware/mainboard/src/radiotest.c), while from core0 it scans at once. The
 * floppy firmware runs it on core1; the cause is not known yet.
 */
#include "wifirom_version.h"   // generated: WIFIROM_FW_VERSION (../VERSION + git)
#include "net_main.h"

#include <stdio.h>
#include <string.h>
#include "adapter_link.h"
#include "config_store.h"
#include "net_setting.h"
#include "hardware/watchdog.h"
#include "join_patience.h"
#include "rom_xfer.h"
#include "pico/bootrom.h"
#include "hardware/psram.h"
#include "net_radio.h"
#include "override_store.h"
#include "pico/flash.h"
#include "pico/rand.h"
#include "pico/stdlib.h"
#include "portal_net.h"
#include "portal_http.h"
#include "provisioning.h"
#include "rom_client.h"
#include "rom_jobs.h"
#include "rom_report.h"
#include "secure_zero.h"
#include "sntp_time.h"
#include "token_store.h"
#include "wf_log.h"
#include "adapter_fw.h"
#include "adapter_update.h"
#include "fw_pubkey.h"
#include "fw_rom.h"
#include "fw_state.h"
#include "fw_trial.h"
#include "fw_update.h"
#include "rom_fw.h"

// transport_tls.c's entry points (no header of their own: main.c declares them the same way)
transport_t *tls_transport(void);
bool tls_release_if_unreusable(void);
void tls_set_noverify(bool on);
void tls_set_yield(bool (*fn)(void));

volatile net_state_t g_net_state = NET_STARTING;
volatile uint32_t g_net_version;   // the poll version we have seen (the next poll's since)
volatile uint32_t g_net_step;      // how far the network's start-up got (the console's "net" shows it)
volatile int g_net_job;            // the last job the server delivered (0: none yet)

#define WATCH_MS       5000    // the adapter watch's period
#define WATCH_MENU_MS  1000    // ... while an adapter of proto 5 shows its boot menu (its folder pages: HELLO is ~1 ms)
// A port whose adapter didn't answer in time (HELLO within LINK_WAIT_QUICK, LIST within LINK_WAIT_LIST) (it may just be busy: writing its settings after a
// default chosen on the Amiga's menu) is asked again at the next watch, its last answer standing meanwhile. Only
// after PORT_MISSES misses in a row is it reported as it is, and asked only every PORT_RETRY_MS.
#define PORT_MISSES    3
#define PORT_RETRY_MS  60000
#define JOB_PACE_MS    5000    // after a job that can't be run or acked (no readable seq): wait before polling again
#define STATUS_MS      60000

static rom_board_t s_board;
static bool s_port_wait[LINK_PORTS];
static uint8_t s_port_miss[LINK_PORTS];   // timeouts in a row
static uint32_t s_port_retry_at[LINK_PORTS];
static uint32_t s_watch_at;
static bool s_scanned;
static uint32_t s_rom_ack;            // the last job finished (0: none since boot)
static uint32_t s_boot_id;            // random per boot, sent as romBoot on every poll (rom_poll_path)
static rc_job_result_t s_job_res;     // its result, reported with every status from then on (settling is idempotent)
static bool s_have_res;
// The image an add downloads (the WROM container) or a fetch reads back: PSRAM, which the SDK brings up at boot.
static __uninitialized_psram("romimg") uint8_t s_img[ROM_WROM_MAX];
static char s_rom_json[2816];         // the `rom` object as last built (worst case ~2440 bytes with adapterFw and adapterFwState, test_report.c)
static char s_rom_sent[sizeof s_rom_json];   // as last sent in a status

// The board's own firmware update (net_fw_boot, then the poll loop): the image staged in PSRAM (the release cap,
// FW_MAX_IMAGE_BYTES), the update record (fw_state: flash, the third sector from the top), the updater, its wire.
static __uninitialized_psram("fwstage") uint8_t s_fw_stage[FW_MAX_IMAGE_BYTES];
static fw_state_t s_fst;
// The release that failed on this board (rom_fw.h rom_fw_bad_t): a sector of its own, the fifth from the top -- unused
// on this board (the floppy's drive_store there), inside the top sectors the install UF2 never writes, outside both
// partitions.
#include "hardware/flash.h"
#include "hardware/address_mapped.h"
#define FW_BAD_FLASH_OFFSET (PICO_FLASH_SIZE_BYTES - 5 * FLASH_SECTOR_SIZE)
static void fw_bad_program(void *page) {
    flash_range_erase(FW_BAD_FLASH_OFFSET, FLASH_SECTOR_SIZE);
    flash_range_program(FW_BAD_FLASH_OFFSET, (const uint8_t *)page, FLASH_PAGE_SIZE);
}
static bool fw_bad_save(const rom_fw_bad_t *b) {
    static uint8_t page[FLASH_PAGE_SIZE];
    memset(page, 0xFF, sizeof page);
    rom_fw_bad_encode(b, page);
    return flash_safe_execute(fw_bad_program, page, 1000) == PICO_OK;
}
static fwu_t s_fwu;
static rom_fw_t s_fw;
static bool s_fw_reboot_owed;         // the update is written: reboot into it once its last report is in
static uint32_t s_fw_reboot_off, s_fw_reboot_since;
#define FW_REBOOT_WAIT_MS 60000       // ... or after this long without one (the server learns from the new version)

// The adapters' own firmware (adapter_update.h): their states, and the failures that stand, saved in a sector of their
// own, the fourth from the top (the floppy's display store there, unused on this board; inside the top sectors the
// install UF2 never writes, outside both partitions).
static au_t s_au;
#define AU_REC_FLASH_OFFSET (PICO_FLASH_SIZE_BYTES - 4 * FLASH_SECTOR_SIZE)
static void au_rec_program(void *page) {
    flash_range_erase(AU_REC_FLASH_OFFSET, FLASH_SECTOR_SIZE);
    flash_range_program(AU_REC_FLASH_OFFSET, (const uint8_t *)page, FLASH_PAGE_SIZE);
}
// Writes the record when it changed (a failure for good, or one cleared): rarely, never in a loop.
static void au_rec_save(void) {
    if (!s_au.rec_dirty) return;
    s_au.rec_dirty = false;
    static uint8_t page[FLASH_PAGE_SIZE];
    _Static_assert(AU_REC_BYTES <= FLASH_PAGE_SIZE, "the record is one page");
    memset(page, 0xFF, sizeof page);
    au_rec_encode(&s_au.rec, page);
    if (flash_safe_execute(au_rec_program, page, 1000) != PICO_OK) wf_logf(WF_ERR, "adapter fw: record NOT saved");
}

static rom_fetch_gate_t s_fetch_gate;   // the boot menu's fetch: which want was tried last (rom_jobs.h)
static rom_fetch_gate_t s_page_gate;    // the menu's ROM: folder: which page want was tried last

static provisioning_t prov;
static portal_view_t s_view;

typedef struct {
    portal_err_t err;
    net_join_t join;
    char prefill[CONFIG_SSID_MAX + 1];
} note_t;
static note_t s_note;

static void view_fill(portal_view_t *v) {
    memset(v, 0, sizeof *v);
    v->last = -1;
    if (prov.have_config) {
        v->n = prov.cfg.n_nets;
        for (int i = 0; i < v->n && i < CONFIG_NETS_MAX; i++) {
            memcpy(v->ssid[i], prov.cfg.net[i].ssid, sizeof v->ssid[i]);
            v->result[i] = prov.result[i];
            int k = prov_order_at(&prov, i);
            v->order[i] = (unsigned char)(k < 0 ? 0 : k);
        }
        v->last = prov.joined ? prov.first : -1;
    }
    v->have_code = prov_paired(&prov);
    memcpy(v->prefill, s_note.prefill, sizeof v->prefill);
    v->err = s_note.err;
    v->join = s_note.join;
}

static bool view_forget(void *ctx, const char *ssid, portal_view_t *view) {
    (void)ctx;
    prov_forget_t why = prov_forget_network(&prov, ssid);
    s_note.err = PORTAL_ERR_NONE;
    view_fill(view);
    if (why != PROV_FORGOT) {
        view->err = PORTAL_ERR_FORGET;
        view->forget = why;
        memcpy(view->forget_ssid, ssid, sizeof view->forget_ssid);
    }
    return why == PROV_FORGOT;
}

static void release_kept_connection(void) {
    transport_t *t = tls_transport();
    if (t && t->abandon) t->abandon(t);
}

static void mac_string(char *out, size_t cap) {
    uint8_t m[6];
    net_radio_mac(m);
    snprintf(out, cap, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
}

static uint32_t now_ms(void) { return to_ms_since_boot(get_absolute_time()); }

// --- reboots the firmware asks for (net_main.h) ---

static volatile net_reboot_t s_reboot;
static volatile uint32_t s_reboot_at;
static const char *volatile s_reboot_why;

void net_request_reboot(net_reboot_t kind, const char *why) {
    if (s_reboot != NET_REBOOT_NONE) return;   // the first one stands
    s_reboot_why = why;
    s_reboot_at = now_ms();
    s_reboot = kind;
}

bool net_reboot_pending(void) { return s_reboot != NET_REBOOT_NONE; }

bool net_reboot_overdue(void) {
    return s_reboot != NET_REBOOT_NONE && now_ms() - s_reboot_at >= NET_REBOOT_GRACE_MS;
}

void net_reboot_now(void) {
    // Core1's loop feeds the watchdog (fw_rom_service): it would keep pushing the 10 ms reset below back for as long as
    // it runs. Released first, it never feeds again (one-way), so the reset comes at once.
    fw_rom_release_watchdog();
    if (s_reboot == NET_REBOOT_BOOTSEL) reset_usb_boot(0, 0);
    watchdog_reboot(0, 0, 10);
    for (;;) tight_loop_contents();
}

// Core0 only (the radio's core). Called wherever core0 waits: the loops below, the transport's read hook
// (reboot_hook/watch_hook: tls_read asks it every millisecond, outside the network lock), and after a join the give-way
// (net_radio_set_join_abort) cut short. Never returns once a reboot is asked for.
static void net_reboot_service(void) {
    if (s_reboot == NET_REBOOT_NONE) return;
    release_kept_connection();
    bool left = net_radio_sta_leave(1000);
    wf_logf(WF_INFO, "wifi: %s before %s (%s, %lu ms after the ask)", left ? "left the network" : "nothing to leave",
            s_reboot == NET_REBOOT_BOOTSEL ? "BOOTSEL" : "rebooting", s_reboot_why ? s_reboot_why : "?",
            (unsigned long)(now_ms() - s_reboot_at));
    sleep_ms(150);   // core1 drains the log meanwhile
    net_reboot_now();
}

// The transport's hook outside the poll (registration, status, a job's download): a reboot is served from in here.
static bool reboot_hook(void *ctx) {
    (void)ctx;
    net_reboot_service();
    return false;
}

// Sleeps ms in 50 ms steps, serving a reboot.
static void nap(uint32_t ms) {
    uint32_t end = now_ms() + ms;
    while ((int32_t)(end - now_ms()) > 0) {
        net_reboot_service();
        sleep_ms(50);
    }
}

// A failed join, with how long it took and when the link came up (issue #20: DHCP or the association?).
static void log_join_failed(const char *where, const char *ssid, net_join_t jr) {
    uint32_t took;
    int32_t up;
    net_radio_last_join(&took, &up);
    if (up >= 0)
        wf_logf(WF_WARN, "%sjoin %s failed (%d) after %lu ms; link up at +%ld ms (%ld ms without an address)", where,
                ssid, (int)jr, (unsigned long)took, (long)up, (long)took - (long)up);
    else
        wf_logf(WF_WARN, "%sjoin %s failed (%d) after %lu ms; the link never came up", where, ssid, (int)jr,
                (unsigned long)took);
}

// portal_run (portal_net.c), with a reboot served between its steps.
static portal_run_result_t portal_wait(setup_form_t *out, const char *err, uint32_t idle_ms) {
    portal_open(err, &s_view, view_forget, NULL, /*keep_sta=*/false);
    for (;;) {
        sleep_ms(5);   // unlocked, as portal_run's: the background context must run
        net_reboot_service();
        portal_run_result_t r = portal_service(out, idle_ms);
        if (r == PORTAL_RUN_SUBMITTED || r == PORTAL_RUN_IDLE_TIMEOUT) return r;
    }
}

// The portal: blocks until a network is submitted and joined (or, with a saved config, 5 idle minutes).
static void run_portal(const char *last_error) {
    release_kept_connection();
    g_net_state = NET_PORTAL;
    for (;;) {
        static setup_form_t submitted;
        view_fill(&s_view);
        uint32_t wait = prov.have_config ? PORTAL_IDLE_TIMEOUT_MS : 0u;
        portal_run_result_t pr = portal_wait(&submitted, last_error, wait);
        portal_stop();   // gives the STA netif back the default route: before any join
        if (pr == PORTAL_RUN_IDLE_TIMEOUT) { prov_on_portal_idle_timeout(&prov); return; }
        g_net_state = NET_JOINING;
        net_join_t jr = net_radio_sta_connect(submitted.ssid, submitted.pass, 15000);
        net_reboot_service();
        if (jr != NET_JOIN_OK) {
            s_note.err = PORTAL_ERR_JOIN;
            s_note.join = jr;
            memcpy(s_note.prefill, submitted.ssid, sizeof s_note.prefill);
            last_error = NULL;
            log_join_failed("portal: ", submitted.ssid, jr);
            secure_zero(&submitted, sizeof submitted);
            continue;
        }
        bool saved = prov_on_verified_submit(&prov, &submitted);
        wf_logf(saved ? WF_INFO : WF_WARN, "portal: %s %s", submitted.ssid, saved ? "joined and saved" : "joined, NOT saved");
        if (!saved) {
            s_note.err = PORTAL_ERR_SAVE;
            memcpy(s_note.prefill, submitted.ssid, sizeof s_note.prefill);
        } else {
            memset(&s_note, 0, sizeof s_note);
        }
        secure_zero(&submitted, sizeof submitted);
        if (saved) return;
    }
}

// HELLO of both ports into s_board, and LIST where the HELLO says the list may have changed (rom_list_needed), or
// every port when force (after a job). Skipped if the console holds the link (an upload) past lock_ms: next round.
static void board_scan(uint32_t lock_ms, bool force) {
    if (!link_lock(lock_ms)) return;
    for (int p = 0; p < LINK_PORTS; p++) {
        rom_port_t *q = &s_board.port[p];
        if (!link_powered(p)) {
            memset(q, 0, sizeof *q);
            s_port_wait[p] = false;
            s_port_miss[p] = 0;
            continue;
        }
        if (q->powered && s_port_wait[p] && (int32_t)(now_ms() - s_port_retry_at[p]) < 0) { q->fresh = false; continue; }
        static rom_port_t n;
        memset(&n, 0, sizeof n);
        n.powered = true;
        n.hello_st = link_hello_ms(p, &n.hello, LINK_WAIT_QUICK);
        if (n.hello_st) {
            n.list_st = n.hello_st;
        } else if (force || rom_list_needed(q, &n.hello)) {
            n.list_st = link_list_ms(p, &n.list, force ? LINK_WAIT_LONG : LINK_WAIT_LIST);
        } else {
            n.list = q->list;   // the same HELLO: the same list
            n.list_st = LINK_OK;
        }
        bool missed = n.hello_st == LINK_E_TIMEOUT || n.list_st == LINK_E_TIMEOUT;
        s_port_miss[p] = missed ? (uint8_t)(s_port_miss[p] < 255 ? s_port_miss[p] + 1 : 255) : 0;
        bool had = q->powered && q->hello_st == LINK_OK && q->list_st == LINK_OK;
        s_port_wait[p] = s_port_miss[p] >= PORT_MISSES;
        if (s_port_wait[p]) s_port_retry_at[p] = now_ms() + PORT_RETRY_MS;
        if (missed && had && s_port_miss[p] < PORT_MISSES) { q->fresh = false; continue; }   // a busy moment: the last answer stands
        n.fresh = n.hello_st == LINK_OK;
        *q = n;
    }
    link_unlock();
    for (int p = 0; p < LINK_PORTS; p++) {
        const rom_port_t *q = &s_board.port[p];
        if (q->powered && q->hello_st == LINK_OK && q->list_st == LINK_OK) s_board.last_bus = rom_board_bus(&s_board);
    }
    s_scanned = true;
}

// Rebuilds the `rom` object from the last look and the adapters' update states. True if it differs from the last one
// sent.
static bool rom_rebuild(void) {
    for (int p = 0; p < LINK_PORTS; p++) au_state_text(&s_au, p, s_board.fw_state[p], sizeof s_board.fw_state[p]);
    if (rom_report_json(s_rom_json, sizeof s_rom_json, &s_board, s_rom_ack, s_have_res ? &s_job_res : NULL) < 0)
        s_rom_json[0] = 0;
    return strcmp(s_rom_json, s_rom_sent) != 0;
}

// Scans the adapters (each look also tells the adapter update each one's version, phase and staged state) and rebuilds
// the `rom` object. True if it differs from the last one sent.
static bool watch_ms(uint32_t lock_ms, bool force) {
    s_watch_at = now_ms();
    board_scan(lock_ms, force);
    au_observe(&s_au, &s_board, now_ms());
    au_rec_save();   // an adapter seen current again clears what failed on it
    return rom_rebuild();
}

static bool watch(void) { return watch_ms(0, false); }

// The watch's period: quicker while a boot menu that pages its folder is up (the last look's HELLOs).
static uint32_t watch_period(void) {
    for (int p = 0; p < LINK_PORTS; p++) {
        const rom_port_t *q = &s_board.port[p];
        if (q->powered && q->hello_st == LINK_OK && q->hello.proto >= LINK_PROTO_PAGE &&
            q->hello.phase == LINK_PHASE_MENU)
            return WATCH_MENU_MS;
    }
    return WATCH_MS;
}

/*
 * The poll's interrupted() hook: the watch, when due; the hold ends when the adapters changed. But never once the
 * answer has started to arrive: the server marks a job sent as it answers. Two parts narrow that window:
 *   - once any byte of the answer has been read (rc_answer_started), the hook never ends the poll;
 *   - a change the watch finds doesn't end the poll in the same call: s_hold_end is set and the NEXT call ends it.
 *     The transport asks the hook only while nothing is buffered (tls_read hands over what has arrived first), so
 *     an answer that came in during the watch's own link calls (up to seconds) is read, not dropped.
 * What remains is an answer still on the wire when the hold ends (network latency, not the watch's time). That one
 * isn't lost: every poll carries this boot's id (s_boot_id), and the server sends a restart it marked sent again to
 * the same boot (any other job comes again anyway). The poll loop reports the change after the poll however it
 * ended (s_hold_end).
 */
static bool s_hold_end;
static bool s_page_end;   // the hold ended for a page want only (the poll loop answers it; nothing to report)
static bool s_xfer_end;   // ... or for Transfer's reconnect (rom_xfer: the Amiga's driver runs; nothing to report)
static bool fetch_due(link_ref_t *want);
static bool page_due(rom_page_want_t *want);
static bool watch_hook(void *ctx) {
    (void)ctx;
    net_reboot_service();
    if (rc_answer_started()) return false;
    if (s_hold_end || s_page_end) return true;
    if (rom_xfer_reconnect_due()) { s_xfer_end = true; return true; }   // Transfer may have started: connect now
    if (now_ms() - s_watch_at < watch_period()) return false;
    link_ref_t w;
    rom_page_want_t pw;
    s_hold_end = watch();
    s_hold_end |= fetch_due(&w);   // the boot menu waits for a ROM: end the hold, the poll loop fetches it
    s_page_end = page_due(&pw);    // ... or for a page of its folder: the same (no status owed for that)
    return false;
}

// Sleeps ms, keeping the watch going. True if the adapters changed meanwhile.
static bool watch_sleep(uint32_t ms) {
    bool changed = false;
    uint32_t end = now_ms() + ms;
    while ((int32_t)(end - now_ms()) > 0) {
        net_reboot_service();
        if (now_ms() - s_watch_at >= watch_period()) changed |= watch();
        sleep_ms(50);
    }
    return changed;
}

static rc_result_t report_status(rom_client_t *c, const char *token) {
    static char json[RC_STATUS_MAX];
    static char fw_tail[512];
    if (!s_scanned) watch();
    if (rom_fw_status_tail(fw_tail, sizeof fw_tail, &s_fw, &s_fwu) < 0) fw_tail[0] = 0;
    // upKey: the board key's first four digits, as a floppy sends them (Transfer over romnet: the trust key's check)
    const char *key = rom_xfer_up_key();
    char up_key[24] = "";
    if (key) snprintf(up_key, sizeof up_key, ",\"upKey\":\"%s\"", key);
    int n = snprintf(json, sizeof json,
                     "{\"mountedSha256\":null,\"version\":%lu,\"firmwareVersion\":\"%s\",\"rssi\":%ld%s%s%s%s}",
                     (unsigned long)g_net_version, WIFIROM_FW_VERSION, (long)net_radio_rssi(), up_key, fw_tail,
                     s_rom_json[0] ? ",\"rom\":" : "", s_rom_json);
    if (n < 0 || n >= (int)sizeof json) { wf_logf(WF_ERR, "status: too long (%d)", n); return RC_RETRY; }
    // Counted as sent even if it fails: the retry comes after the next poll, not from the watch ending each hold.
    memcpy(s_rom_sent, s_rom_json, sizeof s_rom_sent);
    rc_result_t r = rc_status(c, token, json);
    if (r != RC_OK) wf_logf(WF_WARN, "status: not sent (%d, HTTP %lu)", (int)r, (unsigned long)c->http_status);
    return r;
}

// --- jobs ---

typedef struct {
    rom_client_t *c;
    const char *token;
} job_net_t;

static bool job_download(void *ctx, const char *sha256, uint8_t *buf, uint32_t cap, uint32_t *len) {
    job_net_t *n = ctx;
    rc_result_t r = rc_get_rom(n->c, n->token, sha256, buf, cap, len);
    tls_release_if_unreusable();
    if (r != RC_OK) wf_logf(WF_WARN, "job: download %.12s failed (%d, HTTP %lu)", sha256, (int)r,
                            (unsigned long)n->c->http_status);
    return r == RC_OK;
}

static bool job_upload(void *ctx, const uint8_t *wrom, uint32_t len) {
    job_net_t *n = ctx;
    rc_result_t r = rc_put_rom(n->c, n->token, wrom, len);
    tls_release_if_unreusable();
    if (r != RC_OK) wf_logf(WF_WARN, "job: rom-upload failed (%d, HTTP %lu)", (int)r, (unsigned long)n->c->http_status);
    return r == RC_OK;
}

static void job_note(void *ctx, const char *msg) { wf_logf(WF_WARN, "job: %s", msg); }

static bool job_download_ref(void *ctx, link_ref_t ref, uint8_t *buf, uint32_t cap, uint32_t *len, char sha256[65]) {
    job_net_t *n = ctx;
    rc_result_t r = rc_get_rom_ref(n->c, n->token, ref.crc, ref.size, buf, cap, len, sha256);
    tls_release_if_unreusable();
    if (r != RC_OK) wf_logf(WF_WARN, "menu fetch: download %08lx-%lu failed (%d, HTTP %lu)", (unsigned long)ref.crc,
                            (unsigned long)ref.size, (int)r, (unsigned long)n->c->http_status);
    return r == RC_OK;
}

// The link retries a command the adapter answers BUSY to while its banner or boot menu is up (15 s, 5 min inside an upload: link_retry.h):
// say so at the start and every 30 s, so the log shows a job that is waiting for the menu to close, not hung.
static void job_waiting(int port, uint32_t waited_ms) {
    if (waited_ms % 30000 == 0)
        wf_logf(WF_INFO, "job: adapter %c is showing the banner or boot menu: waiting for it (%lu s so far)", 'A' + port,
                (unsigned long)(waited_ms / 1000));
}

// --- the adapters' own firmware (adapter_update.h) ---

static link_status_t au_hello(void *ctx, int port, link_hello_t *h) { return link_hello_ms(port, h, LINK_WAIT_QUICK); }
static link_status_t au_call(void *ctx, int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got,
                             uint32_t busy_ms) {
    return link_fw_call(port, req, n, out, max, got, busy_ms);
}
// The upload holds the link a few seconds (110 KB at ~50 KB/s): the console waits. Core1 feeds the watchdog only on
// this board's own trial, when no adapter update runs (the poll loop, and with it every job, starts after the trial).
static void au_lock(void *ctx) { link_lock(UINT32_MAX); }
static void au_unlock(void *ctx) { link_unlock(); }
static void au_sleep(void *ctx, uint32_t ms) { nap(ms); }   // the restart's wait: a reboot asked for is served
static uint32_t au_now(void *ctx) { return now_ms(); }
// The upload's progress: logged every 10%, and a status every AU_PROGRESS_STEP% ("updating NN%" on the card). The
// status is network only (the link stays held meanwhile: the console waits a little longer).
static rom_client_t *s_au_client;
static const char *s_au_token;
static bool report_status_now(void);
static void au_progress(void *ctx, int port, uint8_t pct) {
    wf_logf(WF_INFO, "adapter %c: firmware %s: %u%%", 'A' + port, adapter_fw_version, pct);
    static uint8_t last_step = 255;
    uint8_t step = pct / AU_PROGRESS_STEP;
    if (pct == 0) last_step = 0;
    if (step == last_step || pct == 0 || pct == 100) return;   // (0 and 100 go out with the run's own reports)
    last_step = step;
    report_status_now();
}
static void au_note(void *ctx, const char *msg) { wf_logf(WF_INFO, "%s", msg); }
static const au_env_t s_au_env = {au_hello, au_call, au_lock, au_unlock, au_sleep, au_now, au_progress, au_note, NULL,
                                  adapter_fw, 0, adapter_fw_sha256};
static au_env_t au_env(void) {
    au_env_t e = s_au_env;
    e.len = adapter_fw_len;   // (a const from another unit: not a constant expression for the initializer)
    return e;
}

// The fwadapter job ("Update now": the user accepts the Amiga needs a reset).
static const char *job_fw_adapter(void *ctx, int port) {
    job_net_t *n = ctx;
    s_au_client = n->c;
    s_au_token = n->token;
    au_env_t e = au_env();
    const char *err = au_job(&s_au, &e, port);
    au_rec_save();
    return err;
}

// The adapters by themselves: due ones staged now (au_begin; the adapter takes it at its next power-on), the states
// reported first ("updating 0%") and on the way, then the adapters as they are now. True when a status is owed.
static bool run_adapter_update(rom_client_t *c, const char *token);

// The image buffer, if PSRAM is there (NULL: add and fetch answer "no memory").
static uint8_t *image_buffer(void) {
    static int ok = -1;
    if (ok < 0) {
        ok = psram_is_available() && psram_check_address(&s_img[sizeof s_img - 1]);
        if (!ok) wf_logf(WF_ERR, "no PSRAM: ROM add and fetch can't run");
    }
    return ok ? s_img : NULL;
}

// Runs a delivered job and reports its result: true when the report is in (the next poll acks it), false when the
// board must pair again.
static bool run_job(rom_client_t *c, const char *token, const rc_job_t *job) {
    wf_logf(WF_INFO, "job %d: %s %.200s", job->seq, job->kind[0] ? job->kind : "(unreadable)", job->args);
    static job_net_t net;
    net.c = c;
    net.token = token;
    rom_job_env_t env = {job_download, job_upload, job_note, &net, image_buffer(), sizeof s_img, job_download_ref, NULL,
                         job_fw_adapter};
    link_set_wait_note(job_waiting);
    uint32_t t0 = now_ms();
    s_job_res = rom_job_run(job, &env);
    link_set_wait_note(NULL);
    s_have_res = true;
    s_rom_ack = (uint32_t)job->seq;
    wf_logf(s_job_res.ok ? WF_INFO : WF_WARN, "job %d: %s%s (index %d, %lu ms)", job->seq,
            s_job_res.ok ? "done" : "failed: ", s_job_res.error, s_job_res.index,
            (unsigned long)(now_ms() - t0));
    // The adapters as they are now, every port asked (a port waiting out a timeout too): the web settles the job
    // against this list.
    memset(s_port_wait, 0, sizeof s_port_wait);
    memset(s_port_miss, 0, sizeof s_port_miss);
    watch_ms(5000, true);
    // The result must be in before the ack: keep at it.
    for (uint32_t backoff = 1000;;) {
        rc_result_t r = report_status(c, token);
        tls_release_if_unreusable();
        if (r == RC_OK) return true;
        if (r == RC_HALTED) return false;
        g_net_state = NET_OFFLINE;
        watch_sleep(backoff);
        backoff = backoff < 60000 ? backoff * 2 : 60000;
    }
}

// The boot menu's fetch: is one to start now (from the watch's look)?
static bool fetch_due(link_ref_t *want) { return rom_fetch_due(&s_fetch_gate, &s_board, now_ms(), want); }

// Answers the boot menu's want (rom_fetch_run): download, check, once upload; the adapter boots it. Then the adapters
// as they are now (a once image in), reported before the next poll.
static void run_fetch(rom_client_t *c, const char *token, link_ref_t want) {
    wf_logf(WF_INFO, "menu fetch: adapter wants %08lx (%lu KB): downloading it from ROM:", (unsigned long)want.crc,
            (unsigned long)(want.size / 1024));
    static job_net_t net;
    net.c = c;
    net.token = token;
    rom_job_env_t env = {job_download, job_upload, job_note, &net, image_buffer(), sizeof s_img, job_download_ref};
    uint32_t t0 = now_ms();
    const char *err = rom_fetch_run(want, &env);
    rom_fetch_tried(&s_fetch_gate, want, now_ms());
    if (err) wf_logf(WF_WARN, "menu fetch: %08lx not sent: %s (%lu ms)", (unsigned long)want.crc, err,
                     (unsigned long)(now_ms() - t0));
    else wf_logf(WF_INFO, "menu fetch: %08lx sent as a once image, the Amiga boots it (%lu ms)", (unsigned long)want.crc,
                 (unsigned long)(now_ms() - t0));
    memset(s_port_wait, 0, sizeof s_port_wait);
    memset(s_port_miss, 0, sizeof s_port_miss);
    watch_ms(5000, true);
}

static const char *lib_page(void *ctx, uint32_t offset, uint8_t limit) {
    job_net_t *n = ctx;
    const char *body;
    rc_result_t r = rc_get_library(n->c, n->token, offset, limit, &body);
    tls_release_if_unreusable();
    if (r != RC_OK) wf_logf(WF_WARN, "menu folder: page %lu+%u failed (%d, HTTP %lu)", (unsigned long)offset, limit,
                            (int)r, (unsigned long)n->c->http_status);
    return r == RC_OK ? body : NULL;
}

// The menu's ROM: folder: is a page to ask for now (from the watch's look)?
static bool page_due(rom_page_want_t *want) { return rom_page_due(&s_page_gate, &s_board, now_ms(), want); }

// Answers a page want (rom_page_run): the page from the server, one LIB_PAGE. Then a quick look (HELLO; LIST only if
// it changed), so the next page want is seen at once and this one isn't taken for a new one. True if the adapters
// changed meanwhile (to be reported).
static bool run_page(rom_client_t *c, const char *token, rom_page_want_t want) {
    static job_net_t net;
    net.c = c;
    net.token = token;
    rom_job_env_t env = {job_download, job_upload, job_note, &net, NULL, 0, job_download_ref, lib_page};
    uint32_t t0 = now_ms();
    const char *err = rom_page_run(want, &env);
    rom_page_tried(&s_page_gate, want, err == NULL, now_ms());
    if (err) wf_logf(WF_WARN, "menu folder: page %lu (up to %u) not sent: %s (%lu ms)", (unsigned long)want.offset,
                     want.limit, err, (unsigned long)(now_ms() - t0));
    else wf_logf(WF_INFO, "menu folder: page %lu sent (%lu ms)", (unsigned long)want.offset,
                 (unsigned long)(now_ms() - t0));
    return watch();
}

// A status now, from inside a run (the progress hook): the rom object rebuilt from the states as they are.
static bool report_status_now(void) {
    if (!s_au_client) return false;
    rom_rebuild();
    rc_result_t r = report_status(s_au_client, s_au_token);
    tls_release_if_unreusable();
    return r == RC_OK;
}

static bool run_adapter_update(rom_client_t *c, const char *token) {
    int ports[LINK_PORTS];
    int n = au_begin(&s_au, now_ms(), ports);
    if (!n) return false;
    wf_logf(WF_INFO, "adapter fw: staging %s on %d adapter%s (taken at the next power-on)", adapter_fw_version, n,
            n == 1 ? "" : "s");
    s_au_client = c;
    s_au_token = token;
    report_status_now();   // "updating 0%" (if it doesn't go, the next one says how it went)
    au_env_t e = au_env();
    uint32_t t0 = now_ms();
    const char *why = au_run(&s_au, &e, ports, n, false);
    au_rec_save();
    wf_logf(why && why != AU_MENU_WAIT ? WF_WARN : WF_INFO, "adapter fw: %s (%lu ms)",
            !why ? "staged" : why == AU_MENU_WAIT ? "waiting for the boot menu to close" : why,
            (unsigned long)(now_ms() - t0));
    memset(s_port_wait, 0, sizeof s_port_wait);
    memset(s_port_miss, 0, sizeof s_port_miss);
    watch_ms(5000, true);
    return true;
}

// --- the board's own firmware update ---

// Leaves the Wi-Fi before a reboot the firmware chooses (the router otherwise keeps the old keys: net_main.h).
static void leave_network(const char *why, uint32_t wait_ms) {
    release_kept_connection();
    bool left = net_radio_sta_leave(wait_ms);
    wf_logf(WF_INFO, "wifi: %s before rebooting (%s)", left ? "left the network" : "nothing to leave", why);
}

// Core1's fw_rom_service performs the reboot asked for (fw_rom.h); this core waits for it.
static void __attribute__((noreturn)) park_for_reboot(void) {
    for (;;) sleep_ms(100);
}

typedef struct {
    rom_client_t *c;
    const char *token;
} fw_net_t;
static fw_net_t s_fw_net;

static void stage_restart(void *ctx) {
    fw_stage_t *s = ctx;
    fw_stage_begin(s, s->buf, s->cap);
}

// fwu_ops_t (fw_update.h), all on this core from fwu_step in the poll loop. fw_apply_image takes seconds: core1 feeds
// the watchdog meanwhile (fw_rom_service) and is parked only for each 4 KB sector's own flash_safe_execute.
static int fw_fetch(void *ctx, const char *version, fw_stage_t *stage) {
    fw_net_t *n = ctx;
    wf_logf(WF_INFO, "fw: downloading %s", version);
    uint32_t t0 = now_ms();
    int status = rc_get_firmware(n->c, n->token, version, fw_stage_sink, stage_restart, stage);
    tls_release_if_unreusable();
    wf_logf(status == 200 ? WF_INFO : WF_WARN, "fw: download %s: %d, %lu bytes in %lu ms", version, status,
            (unsigned long)stage->got, (unsigned long)(now_ms() - t0));
    return status;
}

static fw_apply_result_t fw_apply(void *ctx, const uint8_t *img, uint32_t len, const char *sha, uint32_t *slot_off) {
    uint32_t off, slot_len;
    if (!fw_rom_other_slot(&off, &slot_len)) return FWA_TOO_BIG;   // unpartitioned: no OTA (never offered one)
    *slot_off = off;
    wf_logf(WF_INFO, "fw: writing %lu bytes into the slot at 0x%lx", (unsigned long)len, (unsigned long)off);
    uint32_t t0 = now_ms();
    fw_apply_result_t r = fw_apply_image(&fw_rom_flash, off, slot_len, img, len, sha);
    wf_logf(r == FWA_OK ? WF_INFO : WF_ERR, "fw: written: %s (%lu ms)", fw_apply_text(r),
            (unsigned long)(now_ms() - t0));
    return r;
}

static bool fw_save(void *ctx, const fw_state_t *st) { return fw_state_save(st); }

// Held until the poll loop has sent the last report (fw_pass), then the Wi-Fi is left and the reboot asked for.
static void fw_reboot(void *ctx, uint32_t off) {
    s_fw_reboot_owed = true;
    s_fw_reboot_off = off;
    s_fw_reboot_since = now_ms();
}

static const fwu_ops_t s_fw_ops = {fw_fetch, fw_apply, fw_save, fw_reboot, &s_fw_net};

static void fw_on_body(void *ctx, char *body) {
    rom_fw_take(&s_fw, body);
    rom_xfer_body_take(body);   // Transfer's cursors (xfer.v, req.v)
}

// The update instruction a poll brought, if any (rom_fw_handle). True when a report is owed (its ack).
static bool fw_instruction(void) {
    static char note[200];
    if (!rom_fw_handle(&s_fw, &s_fwu, s_fst.installed_sequence, FW_PUBKEY_ID, FW_PUBKEY, note, sizeof note)) return false;
    wf_logf(s_fwu.phase == FWU_FAILED ? WF_WARN : WF_INFO, "%s", note);
    return true;
}

// One pass of the updater, right after the status report (owed: it didn't land, the gate stays shut: the ack and
// the state must be in before a flash write). True when it moved: a report is owed, and the loop goes round again
// at once instead of polling.
static bool fw_pass(rom_client_t *c, const char *token, bool owed) {
    if (s_fw_reboot_owed && (!owed || now_ms() - s_fw_reboot_since >= FW_REBOOT_WAIT_MS)) {
        wf_logf(WF_INFO, "fw: rebooting into the new firmware %s on trial", s_fwu.offer.version);
        leave_network("firmware update", 1000);
        fw_rom_request_ota_reboot(s_fw_reboot_off);
        park_for_reboot();
    }
    if (s_fw_reboot_owed) return false;
    s_fw_net.c = c;
    s_fw_net.token = token;
    return fwu_step(&s_fwu, &s_fw_ops, &s_fst, !owed, now_ms());
}

// A trial boot (the boot ROM's buy pending: the new image, not yet kept): prove the network works -- a status
// report heard, naming this version -- then reboot to buy (fw_rom_boot_early does it, before anything else runs), or
// give up and let the boot ROM go back to the old image. No jobs meanwhile: the server sees "applying".
static void __attribute__((noreturn)) trial_run(rom_client_t *c, const char *token) {
    s_fw.trial = true;
    wf_logf(WF_INFO, "trial: %s on trial (%s): proving the network", WIFIROM_FW_VERSION,
            s_fst.pending ? "an update" : "no update record");
    for (;;) {
        net_reboot_service();
        rc_result_t r = report_status(c, token);
        tls_release_if_unreusable();
        fw_trial_in_t tin = {true, &s_fst, WIFIROM_FW_VERSION, r == RC_OK, now_ms()};
        const char *why = NULL;
        fw_trial_action_t a = fw_trial_decide(&tin, &why);
        if (a == FW_TRIAL_BUY) {
            wf_logf(WF_INFO, "trial: status heard: rebooting to keep %s", WIFIROM_FW_VERSION);
            leave_network("trial proven, buying", fw_trial_leave_budget_ms(now_ms()));   // never past the deadline
            fw_rom_request_proven_reboot(WIFIROM_FW_VERSION);
            park_for_reboot();
        }
        if (a == FW_TRIAL_GIVE_UP) {
            wf_logf(WF_WARN, "trial: giving up (%s): rebooting to revert", why);
            snprintf(s_fst.failure, sizeof s_fst.failure, "%s", why);
            fw_state_save(&s_fst);
            leave_network("trial reverting", 1000);
            fw_rom_request_ota_reboot(0);
            park_for_reboot();
        }
        if (r != RC_OK) wf_logf(WF_WARN, "trial: status not heard (%d, HTTP %lu)", (int)r, (unsigned long)c->http_status);
        watch_sleep(5000);
    }
}

void net_fw_boot(void) {
    static au_rec_t rec;
    bool have_rec = au_rec_decode((const uint8_t *)(XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE + AU_REC_FLASH_OFFSET), &rec);
    au_init(&s_au, adapter_fw_version, have_rec ? &rec : NULL);
    for (int p = 0; p < LINK_PORTS; p++)
        if (s_au.rec.from[p][0])
            wf_logf(WF_INFO, "adapter fw: %s failed on adapter %c (from %s): %s; not tried again by itself",
                    s_au.rec.target, 'A' + p, s_au.rec.from[p], s_au.rec.why[p]);
    fw_state_load(&s_fst);   // zeroed if no record
    // A trial with an update record has an image of ours to go back to: core1's fw_rom_service enforces the 5-minute
    // deadline for it (fw_rom_set_trial_revertible). Set before core1 starts.
    fw_rom_set_trial_revertible(s_fst.pending);
    bool stage_ok = psram_is_available() && psram_check_address(&s_fw_stage[sizeof s_fw_stage - 1]);
    fwu_init(&s_fwu, s_fw_stage, sizeof s_fw_stage);
    // updateProtocol only from a build that can update itself: a partitioned board (the first-install UF2) with the
    // PSRAM stage. An old, unpartitioned install says nothing, and the server never offers it an update.
    rom_fw_init(&s_fw, stage_ok && fw_rom_booted_partition() >= 0 ? 1 : 0);
    rom_fw_bad_decode((const uint8_t *)(XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE + FW_BAD_FLASH_OFFSET), &s_fw.bad);
    if (!fw_rom_trial_boot()) {
        const fw_state_t before = s_fst;
        // The one place an update's pending record is settled: a bought image comes back here as a plain boot
        // (CONFIRMED_LATE); the old image running again means the new one never proved itself (REVERTED: reported).
        static char why[FWU_ERROR_MAX + 1];
        why[0] = 0;
        fw_boot_t b = fw_boot_reconcile(&s_fst, WIFIROM_FW_VERSION, why, (int)sizeof why);
        if (b != FW_BOOT_CLEAN && !fw_state_save(&s_fst)) wf_logf(WF_ERR, "fw: could not save the update record");
        if (b == FW_BOOT_CONFIRMED_LATE)
            wf_logf(WF_INFO, "fw: update to %s confirmed (sequence %lu)", WIFIROM_FW_VERSION,
                    (unsigned long)s_fst.installed_sequence);
        if (b == FW_BOOT_REVERTED) { fwu_fail(&s_fwu, why); wf_logf(WF_WARN, "fw: %s", why); }
        // A revert names the release that failed: never installed again (rom_fw_handle refuses its sequence).
        if (rom_fw_note_boot(&s_fw, &before, b)) {
            bool saved = fw_bad_save(&s_fw.bad);
            wf_logf(saved ? WF_INFO : WF_ERR, "fw: release %s (sequence %lu) failed here: %s", s_fw.bad.version,
                    (unsigned long)s_fw.bad.sequence, saved ? "not taken again" : "NOT saved");
        }
    }
    if (s_fw.bad.sequence)
        wf_logf(WF_INFO, "fw: release %s (sequence %lu) failed on this board: refused if offered",
                s_fw.bad.version, (unsigned long)s_fw.bad.sequence);
    wf_logf(WF_INFO, "fw: %s, partition %d%s, updateProtocol %d (stage %s), installed sequence %lu",
            WIFIROM_FW_VERSION, fw_rom_booted_partition(), fw_rom_trial_boot() ? " (TRIAL)" : "",
            s_fw.update_protocol, stage_ok ? "ok" : "MISSING", (unsigned long)s_fst.installed_sequence);
    wf_logf(WF_INFO, "fw: adapter image %s, %lu bytes, sha256 %02x%02x%02x%02x...", adapter_fw_version,
            (unsigned long)adapter_fw_len, adapter_fw_sha256[0], adapter_fw_sha256[1], adapter_fw_sha256[2],
            adapter_fw_sha256[3]);
}

void net_fw_line(char *out, int cap) {
    const char *st = s_fw.trial ? "on trial" : fwu_state_text(&s_fwu);
    const char *er = fwu_error_text(&s_fwu);
    char a[ROM_FW_STATE_MAX], b[ROM_FW_STATE_MAX];
    au_state_text(&s_au, LINK_PORT_A, a, sizeof a);
    au_state_text(&s_au, LINK_PORT_B, b, sizeof b);
    snprintf(out, (size_t)cap, "%s, partition %d, updateProtocol %d, update %s%s%s; adapter image %s (A %s, B %s)",
             WIFIROM_FW_VERSION, fw_rom_booted_partition(), s_fw.update_protocol, st ? st : "none",
             er ? ": " : "", er ? er : "", adapter_fw_version, a[0] ? a : "-", b[0] ? b : "-");
}

// The poll loop. Returns when the board must pair again (its token was refused).
static void poll_loop(rom_client_t *c, const char *token) {
    g_net_state = NET_ONLINE;
    // Transfer over romnet (rom_xfer.h): its requests read the token at each call (a re-pairing brings a new one).
    static const char *xfer_token;
    xfer_token = token;
    rom_xfer_init(c, &xfer_token);
    uint32_t since = 0;               // 0 on every cold boot (the device contract)
    uint32_t backoff = 1000, last_status = 0;
    bool owe_status = true;
    static rc_job_t job;
    transport_t *t = tls_transport();
    for (;;) {
        net_reboot_service();
        link_ref_t want;
        if (fetch_due(&want)) {   // the Amiga's menu waits for it: before the status and the poll
            run_fetch(c, token, want);
            owe_status = true;
        }
        if (run_adapter_update(c, token)) owe_status = true;   // an adapter behind: staged (taken at its next power-on)
        rom_page_want_t page;
        while (page_due(&page)) {   // the folder waits for it (one request at a time)
            net_reboot_service();
            owe_status |= run_page(c, token, page);
        }
        uint32_t now = now_ms();
        if (owe_status || now - last_status >= STATUS_MS) {
            rc_result_t sr = report_status(c, token);
            if (sr == RC_HALTED) { wf_logf(WF_WARN, "status: token refused: pairing again"); return; }
            owe_status = sr != RC_OK;
            last_status = now;
        }
        if (fw_pass(c, token, owe_status)) { owe_status = true; continue; }   // the updater moved: report it, no poll
        // Transfer over romnet: the cheap work every pass; while a file moves (or a reply, the queue, an outcome is
        // owed), one request instead of the long poll, as on the floppy. The adapters' watch keeps its pace meanwhile
        // (no poll hold runs it).
        net_setting_service();   // `rom net on|off` to flash, if asked (core0's: core1 parks for it)
        rom_xfer_tick();
        if (rom_xfer_has_work()) {
            // the watch every 30 s at most while a file moves: its link calls (~0.5 s) hold the link the romnet pump
            // needs (bench 2026-11-30: the longest tick gap 453 ms)
            uint32_t wp = watch_period();
            if (now_ms() - s_watch_at >= (wp > 30000 ? wp : 30000)) owe_status |= watch();
            if (!rom_xfer_step()) sleep_ms(20);
            continue;
        }
        t->interrupted = watch_hook;
        t->interrupt_ctx = NULL;
        s_hold_end = false;
        s_page_end = false;
        s_xfer_end = false;
        rc_result_t r = rc_poll(c, token, since, s_rom_ack, s_boot_id, rom_xfer_poll(), &job);
        t->interrupted = reboot_hook;
        owe_status |= s_hold_end;   // the watch found a change: reported next, however the poll ended
        owe_status |= fw_instruction();   // an update instruction came: its ack (and the updater's state) next
        tls_release_if_unreusable();
        if (r == RC_HALTED) { wf_logf(WF_WARN, "poll: token refused: pairing again"); return; }
        // the adapters changed: report it now (not when only a page want ended the hold: the loop's top answers it)
        if (r == RC_INTERRUPTED) { owe_status |= s_hold_end || (!s_page_end && !s_xfer_end); continue; }
        if (r == RC_RETRY) {
            wf_logf(WF_WARN, "poll: failed (HTTP %lu), retry in %lu s", (unsigned long)c->http_status,
                    (unsigned long)backoff / 1000);
            g_net_state = NET_OFFLINE;
            owe_status |= watch_sleep(backoff);
            backoff = backoff < 60000 ? backoff * 2 : 60000;
            continue;
        }
        backoff = 1000;
        g_net_state = NET_ONLINE;
        if (r != RC_OK) continue;
        since = c->version;
        g_net_version = since;
        if (job.seq == 0) continue;
        g_net_job = job.seq;
        if (job.seq < 0 || (uint32_t)job.seq == s_rom_ack) {
            // No seq to ack it by, or one already run and acked by this very poll (the server shouldn't): don't
            // poll straight back for it (the watch keeps going).
            owe_status |= watch_sleep(JOB_PACE_MS);
            continue;
        }
        if (!run_job(c, token, &job)) { wf_logf(WF_WARN, "status: token refused: pairing again"); return; }
        g_net_state = NET_ONLINE;
        last_status = now_ms();
        owe_status = false;
    }
}

// Right at boot, before the radio: HELLO every powered adapter until each has answered and is no longer on trial
// (at most 5 s). An adapter that took a staged update at this power-on is on trial now, and its first HELLO answered
// is what makes it keep the new firmware (adapter fw_slot.h): not left waiting for the Wi-Fi and the watch, or 60 s
// of serving (a power-off within them would revert it).
static void adapters_hello_early(void) {
    bool done[LINK_PORTS] = {false};
    for (uint32_t t0 = now_ms(); now_ms() - t0 < 5000;) {
        bool all = true;
        link_lock(UINT32_MAX);   // (each call takes it too; held over the round so core1's console waits between)
        for (int p = 0; p < LINK_PORTS; p++) {
            if (done[p]) continue;
            if (!link_powered(p)) { done[p] = true; continue; }
            link_hello_t h;
            link_status_t st = link_hello_ms(p, &h, 100);
            done[p] = st == LINK_OK && !(h.fw_known && h.fw_trial);
            if (st == LINK_OK && h.fw_trial)
                wf_logf(WF_INFO, "adapter %c: new firmware on trial: HELLO answered (it keeps itself)", 'A' + p);
            all &= done[p];
        }
        link_unlock();
        if (all) return;
        sleep_ms(100);
    }
}

void net_run(void) {
    adapters_hello_early();
    g_net_step = 2;
    s_boot_id = get_rand_32();
    if (net_radio_init()) {
        wf_logf(WF_ERR, "radio init failed");
        g_net_state = NET_FAILED;
        for (;;) tight_loop_contents();
    }
    g_net_step = 3;
    net_radio_sta_enable();
    g_net_step = 4;
    wf_logf(WF_INFO, "radio up");

    // The server: webadf unless the console's "wf server set" stored an override.
    static server_override_t server;
    static char host_header[OVERRIDE_HOST_MAX + 8];
    server_override_t stored;
    bool have = override_store_load(&stored);
    server_effective(have, &stored, WEBADF_HOST, &server);
    server_host_header(&server, host_header, sizeof host_header);
    tls_set_noverify(server.tls == OVR_TLS_NOVERIFY);
    wf_logf(WF_INFO, "server: %s", host_header);
    // A reboot asked for cuts short a join (within 100 ms), a DNS lookup or a connect (tls_set_yield), and any read
    // (reboot_hook): core0 then serves it (net_reboot_service).
    net_radio_set_join_abort(net_reboot_pending);
    tls_set_yield(net_reboot_pending);
    tls_transport()->interrupted = reboot_hook;
    tls_transport()->interrupt_ctx = NULL;
    static join_patience_t patience;

    prov_init(&prov);
    const char *last_error = NULL;
    static rom_client_t client;
    static char mac[18];
    static char token[TOKEN_STORE_MAX_LEN + 1];

    for (;;) {
        net_reboot_service();
        if (prov.state == PROV_PORTAL) {
            wf_logf(WF_INFO, "setup page: join the board's own Wi-Fi network (wifirom-...)");
            run_portal(last_error);
            last_error = NULL;
            if (prov.state == PROV_PORTAL) continue;
        }
        int ni = prov_next_net(&prov);
        const wifi_net_t *net = &prov.cfg.net[ni < 0 ? 0 : ni];
        g_net_state = NET_JOINING;
        net_join_t jr = net_radio_sta_connect(net->ssid, net->pass, 15000);
        net_reboot_service();
        prov_on_join_result(&prov, jr);
        if (jr != NET_JOIN_OK) {
            log_join_failed("", net->ssid, jr);
            if (prov.round_pos == 0) {   // that attempt ended a round in which every saved network failed
                bool no_address = false;
                for (int i = 0; i < prov.cfg.n_nets && i < CONFIG_NETS_MAX; i++)
                    no_address |= prov.result[i] == NET_JOIN_NO_ADDRESS;
                jp_verdict_t v = jp_round_failed(&patience, no_address, now_ms());
                if (v.keep) {
                    // Associated but no address: the network is there and the password right. Not the setup page
                    // yet (join_patience.h): the provisioning count starts over, as after an idle setup page.
                    if (prov.state == PROV_PORTAL) prov_on_portal_idle_timeout(&prov);
                    wf_logf(WF_WARN, "join: no address from the router: trying again in %lu s (up to %lu s more)",
                            (unsigned long)v.wait_ms / 1000,
                            (unsigned long)(JP_WINDOW_MS - (now_ms() - patience.since)) / 1000);
                    nap(v.wait_ms);
                    continue;
                }
                if (no_address && prov.state == PROV_PORTAL)
                    wf_logf(WF_WARN, "join: still no address after %lu s: the setup page",
                            (unsigned long)JP_WINDOW_MS / 1000);
            }
            if (prov.state == PROV_PORTAL &&
                fw_trial_keeps_joining(fw_rom_trial_boot(), fw_rom_trial_revertible(), now_ms())) {
                // An update on trial that lost its network for a while (a router refusing the MAC after the reboot):
                // the setup page would wait out the revert deadline. Keep joining until the deadline instead.
                prov_on_portal_idle_timeout(&prov);
                wf_logf(WF_WARN, "join: on trial: not the setup page, joining again");
                continue;
            }
            if (prov.state == PROV_PORTAL) { memset(&s_note, 0, sizeof s_note); s_note.err = PORTAL_ERR_ROUND; }
            continue;
        }
        jp_joined(&patience);
        wf_logf(WF_INFO, "joined %s", net->ssid);
        bool clock = false;
        for (uint32_t t0 = now_ms(); !clock && now_ms() - t0 < 30000;) {
            clock = sntp_sync_blocking(100);
            net_reboot_service();
        }
        wf_logf(clock ? WF_INFO : WF_WARN, "sntp: %s", clock ? "clock set" : "NO clock: TLS will fail until it syncs");

        mac_string(mac, sizeof mac);
        rc_init(&client, tls_transport(), server.host, server.port, host_header);
        client.on_body = fw_on_body;   // the update offer out of every poll body (rom_fw_take)
        if (!token_store_load(token, sizeof token)) {
            g_net_state = NET_PAIRING;
            uint32_t backoff = 2000;
            rc_result_t r;
            static char reg_tail[32];
            if (rom_fw_register_tail(reg_tail, sizeof reg_tail, &s_fw) < 0) reg_tail[0] = 0;
            while ((r = rc_register(&client, prov.cfg.code, WIFIROM_FW_VERSION, mac, reg_tail)) == RC_RETRY) {
                wf_logf(WF_WARN, "register: failed (HTTP %lu), retry in %lu s", (unsigned long)client.http_status,
                        (unsigned long)backoff / 1000);
                nap(backoff);
                backoff = backoff < 60000 ? backoff * 2 : 60000;
            }
            if (r == RC_BAD_CODE) {
                wf_logf(WF_WARN, "register: the pairing code was refused: the setup page asks for a new one");
                prov_on_pairing_code_rejected(&prov);
                last_error = "The pairing code was not accepted. Get a new one from webadf.";
                continue;
            }
            if (!token_store_load(token, sizeof token)) continue;
            wf_logf(WF_INFO, "register: paired");
        }
        if (fw_rom_trial_boot()) trial_run(&client, token);   // never returns: reboots to buy, or to revert
        poll_loop(&client, token);
        // Token refused: forget it and pair again with a new code from the setup page. A new device row: an update
        // instruction the old one sent no longer applies, and the new row's cursor starts over.
        rom_fw_repaired(&s_fw, &s_fwu);
        token_store_erase();
        secure_zero(token, sizeof token);
        prov_on_pairing_code_rejected(&prov);
        last_error = "This board was removed from webadf. Enter a new pairing code.";
    }
}

// The console's view of the last adapter scan (per port: powered, HELLO and LIST status, misses in a row).
// The console's (core1) view of the watch's ports. s_board and s_port_miss are written by core0's board_scan under
// the link lock: read under it too, so a line never mixes two scans.
void net_ports_line(char *out, int cap) {
    if (cap <= 0) return;
    out[0] = 0;
    if (!link_lock(1000)) { snprintf(out, (size_t)cap, "(the link is busy: ask again)"); return; }
    int o = 0;
    for (int p = 0; p < LINK_PORTS && o < cap; p++) {
        const rom_port_t *q = &s_board.port[p];
        o += snprintf(out + o, cap - o, "%s%c: %s hello %d list %d miss %u", p ? "; " : "", 'A' + p,
                      q->powered ? "powered" : "off", (int)q->hello_st, (int)q->list_st, s_port_miss[p]);
    }
    link_unlock();
}

const char *net_state_name(net_state_t s) {
    static const char *const names[] = {"starting", "setup page", "joining", "pairing", "online", "offline",
                                        "radio failed"};
    return s <= NET_FAILED ? names[s] : "?";
}
