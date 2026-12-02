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
 * The ROM side (rom_host.c: the adapter watch, which also runs while a poll is held, jobs, the boot menu's fetch and
 * folder pages, the adapters' own firmware, the `rom` status object, Transfer over romnet) is driven from here at
 * fixed points of the poll loop (rom_host.h has its shape); this file is the board's own radio, setup page, pairing,
 * poll, status and firmware update.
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
#include "rom_console.h"
#include "hardware/watchdog.h"
#include "join_patience.h"
#include "rom_xfer.h"
#include "pico/bootrom.h"
#include "hardware/psram.h"
#include "net_radio.h"
#include "override_store.h"
#include "pico/flash.h"
#include "pico/stdlib.h"
#include "portal_net.h"
#include "portal_http.h"
#include "provisioning.h"
#include "rom_client.h"
#include "rom_host.h"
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

#define STATUS_MS      60000

// The image an add downloads (the WROM container) or a fetch reads back (rom_host.h env->image): PSRAM, which main()
// brings up at boot.
static __uninitialized_psram("romimg") uint8_t s_img[ROM_WROM_MAX];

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

// The adapters' own firmware's record (adapter_update.h, rom_host.h env->rec_*): the failures that stand, saved in a
// sector of their own, the fourth from the top (the floppy's display store there, unused on this board; inside the top
// sectors the install UF2 never writes, outside both partitions).
#define AU_REC_FLASH_OFFSET (PICO_FLASH_SIZE_BYTES - 4 * FLASH_SECTOR_SIZE)
static void au_rec_program(void *page) {
    flash_range_erase(AU_REC_FLASH_OFFSET, FLASH_SECTOR_SIZE);
    flash_range_program(AU_REC_FLASH_OFFSET, (const uint8_t *)page, FLASH_PAGE_SIZE);
}
static const uint8_t *au_rec_read(void *ctx) {
    return (const uint8_t *)(XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE + AU_REC_FLASH_OFFSET);
}
static bool au_rec_write(void *ctx, const uint8_t page[AU_REC_BYTES]) {
    _Static_assert(AU_REC_BYTES == FLASH_PAGE_SIZE, "the record is one page");
    return flash_safe_execute(au_rec_program, (void *)page, 1000) == PICO_OK;   // (rom_host's own static page)
}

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

// The poll's interrupted() hook: a reboot asked for is served; then the ROM host's (rom_host_hold_hook: the adapter
// watch when due, true to end the hold), but never once any byte of the answer has been read (rc_answer_started): the
// server marks a job sent as it answers.
static bool watch_hook(void *ctx) {
    (void)ctx;
    net_reboot_service();
    if (rc_answer_started()) return false;
    return rom_host_hold_hook();
}

static rc_result_t report_status(rom_client_t *c, const char *token) {
    static char json[RC_STATUS_MAX];
    static char fw_tail[512];
    const char *rom = rom_host_status_json();   // (the first one looks at the adapters first)
    if (rom_fw_status_tail(fw_tail, sizeof fw_tail, &s_fw, &s_fwu) < 0) fw_tail[0] = 0;
    // upKey: the board key's first four digits, as a floppy sends them (Transfer over romnet: the trust key's check)
    const char *key = rom_host_up_key();
    char up_key[24] = "";
    if (key) snprintf(up_key, sizeof up_key, ",\"upKey\":\"%s\"", key);
    int n = snprintf(json, sizeof json,
                     "{\"mountedSha256\":null,\"version\":%lu,\"firmwareVersion\":\"%s\",\"rssi\":%ld%s%s%s%s}",
                     (unsigned long)g_net_version, WIFIROM_FW_VERSION, (long)net_radio_rssi(), up_key, fw_tail,
                     rom[0] ? ",\"rom\":" : "", rom);
    if (n < 0 || n >= (int)sizeof json) { wf_logf(WF_ERR, "status: too long (%d)", n); return RC_RETRY; }
    // Counted as sent even if it fails: the retry comes after the next poll, not from the watch ending each hold.
    rom_host_status_sent();
    rc_result_t r = rc_status(c, token, json);
    if (r == RC_OK) rom_host_status_heard();
    if (r != RC_OK) wf_logf(WF_WARN, "status: not sent (%d, HTTP %lu)", (int)r, (unsigned long)c->http_status);
    return r;
}

// --- the ROM host's env (rom_host.h) ---

static rom_client_t s_client;
static char s_token[TOKEN_STORE_MAX_LEN + 1];
static const char *s_token_p = s_token;
static rom_host_rc_t s_rc = {&s_client, &s_token_p};

// The image buffer, if PSRAM is there (NULL: add and fetch answer "no memory").
static uint8_t *image_buffer(void *ctx, uint32_t *cap) {
    static int ok = -1;
    if (ok < 0) {
        ok = psram_is_available() && psram_check_address(&s_img[sizeof s_img - 1]);
        if (!ok) wf_logf(WF_ERR, "no PSRAM: ROM add and fetch can't run");
    }
    *cap = sizeof s_img;
    return ok ? s_img : NULL;
}

static void host_service(void *ctx) { net_reboot_service(); }
static uint32_t host_now(void *ctx) { return now_ms(); }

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
    rom_host_take_body(body);   // Transfer's cursors (xfer.v, req.v)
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
    // A ROM run under way (a job, the boot menu's fetch, an adapter's firmware, a rescue): the updater and its reboot
    // wait for its end, as on the combined board (main.c: !combo_run_busy()) -- a reboot would cut it mid-run (an upload
    // to an adapter, a menu fetch the Amiga is waiting on). Runs are bounded; the update goes on at the run's end.
    // (review 2026-12-02 item 8)
    if (rom_host_job_busy()) return false;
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
        rom_host_sleep(5000);
    }
}

void net_fw_boot(void) {
    // The ROM host first (the adapter update's record read back, its failures that stand logged).
    rom_host_env_t env;   // (copied by rom_host_init)
    memset(&env, 0, sizeof env);
    rom_host_rc_env(&env, &s_rc);
    env.service = host_service;
    env.now_ms = host_now;
    env.image = image_buffer;
    env.rec_read = au_rec_read;
    env.rec_write = au_rec_write;
    env.net_diag = rom_console_net_diag;   // romnet's pump is the console's (rom_console.c)
    rom_host_init(&env);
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
    rom_host_adapter_fw_state(LINK_PORT_A, a, sizeof a);
    rom_host_adapter_fw_state(LINK_PORT_B, b, sizeof b);
    snprintf(out, (size_t)cap, "%s, partition %d, updateProtocol %d, update %s%s%s; adapter image %s (A %s, B %s)",
             WIFIROM_FW_VERSION, fw_rom_booted_partition(), s_fw.update_protocol, st ? st : "none",
             er ? ": " : "", er ? er : "", adapter_fw_version, a[0] ? a : "-", b[0] ? b : "-");
}

// The poll loop. Returns when the board must pair again (its token was refused).
static void poll_loop(rom_client_t *c, const char *token) {
    g_net_state = NET_ONLINE;
    rom_host_cancel();   // (back from a re-pairing: a run of the old token's given up)
    // Transfer over romnet (rom_xfer.h): its requests read the token at each call (a re-pairing brings a new one).
    static const char *xfer_token;
    xfer_token = token;
    rom_xfer_init(c, &xfer_token);
    uint32_t since = 0;               // 0 on every cold boot (the device contract)
    uint32_t backoff = 1000, last_status = 0, result_backoff = 1000;
    bool owe_status = true, result_owed = false;
    static rc_job_t job;
    transport_t *t = tls_transport();
    for (;;) {
        net_reboot_service();
        // the boot menu's fetch, the adapters' own firmware staged, the folder's pages: before the status and the poll
        // (and a run's steps: a job's, a fetch's, a staging's)
        if (rom_host_between_polls()) owe_status = true;
        if (rom_host_take_result()) { result_owed = true; result_backoff = 1000; }   // a job ended: its result first
        uint32_t now = now_ms();
        if (owe_status || result_owed || now - last_status >= STATUS_MS) {
            rc_result_t sr = report_status(c, token);
            if (sr == RC_HALTED) { wf_logf(WF_WARN, "status: token refused: pairing again"); return; }
            owe_status = sr != RC_OK;
            last_status = now;
            if (sr == RC_OK && result_owed) { result_owed = false; g_net_state = NET_ONLINE; }
        }
        if (result_owed) {
            // The result must be in before the ack (the next poll): keep at it, no poll meanwhile (the watch and a run
            // go on in the sleep).
            g_net_state = NET_OFFLINE;
            if (rom_host_sleep(result_backoff)) owe_status = true;
            result_backoff = result_backoff < 60000 ? result_backoff * 2 : 60000;
            continue;
        }
        if (fw_pass(c, token, owe_status)) { owe_status = true; continue; }   // the updater moved: report it, no poll
        // A run's network step (a download's slice), or Transfer over romnet: while a file moves (or a reply, the queue,
        // an outcome is owed), one request instead of the long poll, as on the floppy (rom_host_instead_of_poll).
        net_setting_service();   // `rom net on|off` to flash, if asked (core0's: core1 parks for it)
        if (rom_host_instead_of_poll(&owe_status)) continue;
        t->interrupted = watch_hook;
        t->interrupt_ctx = NULL;
        uint32_t rom_ack, rom_boot;
        const rom_poll_xfer_t *xfer;
        rom_host_poll_params(&rom_ack, &rom_boot, &xfer);
        rom_host_hold_begin();
        c->net_param = true;   // the web app's romnet switch (net_setting.h): its ack on every poll
        c->net_ack = rom_host_net_ack();
        rc_result_t r = rc_poll(c, token, since, rom_ack, rom_boot, xfer, &job);
        t->interrupted = reboot_hook;
        // the watch found a change: reported next, however the poll ended; and a hold ended for it (not only for a page
        // want or Transfer's reconnect: the loop's top answers those) is reported now
        owe_status |= rom_host_hold_end(r == RC_INTERRUPTED);
        owe_status |= fw_instruction();   // an update instruction came: its ack (and the updater's state) next
        tls_release_if_unreusable();
        if (r == RC_HALTED) { wf_logf(WF_WARN, "poll: token refused: pairing again"); return; }
        if (r == RC_INTERRUPTED) continue;
        if (r == RC_RETRY) {
            wf_logf(WF_WARN, "poll: failed (HTTP %lu), retry in %lu s", (unsigned long)c->http_status,
                    (unsigned long)backoff / 1000);
            g_net_state = NET_OFFLINE;
            owe_status |= rom_host_sleep(backoff);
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
        if (job.seq < 0 || (uint32_t)job.seq == rom_host_ack()) {
            // No seq to ack it by, or one already run and acked by this very poll (the server shouldn't): don't
            // poll straight back for it (the watch keeps going).
            owe_status |= rom_host_sleep(ROM_HOST_JOB_PACE_MS);
            continue;
        }
        // Started: stepped from the loop's points above, the polls going on (without romAck) until its result is in.
        rom_host_run_job(&job);
    }
}

void net_run(void) {
    // Right at boot, before the radio: HELLO every powered adapter until each has answered and is no longer on trial
    // (at most 5 s). An adapter that took a staged update at this power-on is on trial now, and its first HELLO answered
    // is what makes it keep the new firmware (adapter fw_slot.h): not left waiting for the Wi-Fi and the watch, or 60 s
    // of serving (a power-off within them would revert it).
    rom_host_boot_hello();
    g_net_step = 2;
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
    rom_client_t *const client = &s_client;   // (file-level: the ROM host's requests use them too)
    char *const token = s_token;
    static char mac[18];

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
        rc_init(client, tls_transport(), server.host, server.port, host_header);
        client->on_body = fw_on_body;   // the update offer out of every poll body (rom_fw_take)
        if (!token_store_load(token, sizeof s_token)) {
            g_net_state = NET_PAIRING;
            uint32_t backoff = 2000;
            rc_result_t r;
            static char reg_tail[32];
            if (rom_fw_register_tail(reg_tail, sizeof reg_tail, &s_fw) < 0) reg_tail[0] = 0;
            while ((r = rc_register(client, prov.cfg.code, WIFIROM_FW_VERSION, mac, reg_tail)) == RC_RETRY) {
                wf_logf(WF_WARN, "register: failed (HTTP %lu), retry in %lu s", (unsigned long)client->http_status,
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
            if (!token_store_load(token, sizeof s_token)) continue;
            wf_logf(WF_INFO, "register: paired");
        }
        if (fw_rom_trial_boot()) trial_run(client, token);   // never returns: reboots to buy, or to revert
        poll_loop(client, token);
        // Token refused: forget it and pair again with a new code from the setup page. A new device row: an update
        // instruction the old one sent no longer applies, and the new row's cursor starts over.
        rom_fw_repaired(&s_fw, &s_fwu);
        token_store_erase();
        secure_zero(token, sizeof s_token);
        prov_on_pairing_code_rejected(&prov);
        last_error = "This board was removed from webadf. Enter a new pairing code.";
    }
}

// The console's (core1) view of the last adapter scan (per port: powered, HELLO and LIST status, misses in a row).
void net_ports_line(char *out, int cap) { rom_host_ports_line(out, cap); }

const char *net_state_name(net_state_t s) {
    static const char *const names[] = {"starting", "setup page", "joining", "pairing", "online", "offline",
                                        "radio failed"};
    return s <= NET_FAILED ? names[s] : "?";
}
