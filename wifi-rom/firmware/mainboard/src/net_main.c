/*
 * Core0: the network side of the main board, the floppy firmware's provisioning flow trimmed to what a ROM
 * board needs (wifi-floppy/firmware/src/main.c core1_main is the full one):
 *
 *   radio up -> stored Wi-Fi? join it (three failed rounds: the setup page) : the setup page (AP + portal)
 *   -> SNTP (TLS needs a clock) -> no token? register with the pairing code (refused: the setup page again)
 *   -> poll loop: long-poll for the desired ROM, report status every 60 s and on each change.
 *
 * Acting on a desired ROM (fetch, check, send to the adapters, RESTART) is the next stage; for now a new
 * desired is logged and acknowledged in status. Core1 drains the log and runs the USB console.
 *
 * Why core0: on this board the CYW43 never answers when cyw43_arch_init runs on core1 (ioctl timeouts, "CLM
 * load failed"; bench 2026-11-27, firmware/mainboard/src/radiotest.c), while from core0 it scans at once. The
 * floppy firmware runs it on core1; the cause is not known yet.
 */
#include "net_main.h"

#include <stdio.h>
#include <string.h>
#include "config_store.h"
#include "net_radio.h"
#include "override_store.h"
#include "pico/flash.h"
#include "pico/stdlib.h"
#include "portal_net.h"
#include "provisioning.h"
#include "rom_client.h"
#include "secure_zero.h"
#include "sntp_time.h"
#include "token_store.h"
#include "wf_log.h"

// transport_tls.c's entry points (no header of their own: main.c declares them the same way)
transport_t *tls_transport(void);
bool tls_release_if_unreusable(void);
void tls_set_noverify(bool on);

volatile net_state_t g_net_state = NET_STARTING;
volatile uint32_t g_net_version;   // the desired version we have converged to
volatile uint32_t g_net_step;      // how far the network's start-up got (the console's "net" shows it)
static rc_desired_t s_desired;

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

// The portal: blocks until a network is submitted and joined (or, with a saved config, 5 idle minutes).
static void run_portal(const char *last_error) {
    release_kept_connection();
    g_net_state = NET_PORTAL;
    for (;;) {
        static setup_form_t submitted;
        view_fill(&s_view);
        uint32_t wait = prov.have_config ? PORTAL_IDLE_TIMEOUT_MS : 0u;
        portal_run_result_t pr = portal_run(&submitted, last_error, wait, &s_view, view_forget, NULL);
        portal_stop();   // gives the STA netif back the default route: before any join
        if (pr == PORTAL_RUN_IDLE_TIMEOUT) { prov_on_portal_idle_timeout(&prov); return; }
        g_net_state = NET_JOINING;
        net_join_t jr = net_radio_sta_connect(submitted.ssid, submitted.pass, 15000);
        if (jr != NET_JOIN_OK) {
            s_note.err = PORTAL_ERR_JOIN;
            s_note.join = jr;
            memcpy(s_note.prefill, submitted.ssid, sizeof s_note.prefill);
            last_error = NULL;
            wf_logf(WF_WARN, "portal: join %s failed (%d)", submitted.ssid, (int)jr);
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

static void report_status(rom_client_t *c, const char *token, const char *error) {
    static char json[256];
    snprintf(json, sizeof json,
             "{\"mountedSha256\":%s%s%s,\"version\":%lu,\"firmwareVersion\":\"%s\",\"rssi\":%ld,\"error\":%s%s%s}",
             s_desired.present ? "\"" : "", s_desired.present ? s_desired.sha256 : "null", s_desired.present ? "\"" : "",
             (unsigned long)g_net_version, WIFIROM_FW_VERSION, (long)net_radio_rssi(),
             error ? "\"" : "", error ? error : "null", error ? "\"" : "");
    rc_result_t r = rc_status(c, token, json);
    if (r != RC_OK) wf_logf(WF_WARN, "status: not sent (%d, HTTP %lu)", (int)r, (unsigned long)c->http_status);
}

// The poll loop. Returns when the board must pair again (its token was refused).
static void poll_loop(rom_client_t *c, const char *token) {
    g_net_state = NET_ONLINE;
    uint32_t since = 0;               // 0 on every cold boot (the device contract)
    uint32_t backoff = 1000, last_status = 0;
    bool owe_status = true;
    for (;;) {
        uint32_t now = to_ms_since_boot(get_absolute_time());
        if (owe_status || now - last_status >= 60000) {
            report_status(c, token, NULL);
            owe_status = false;
            last_status = now;
        }
        uint32_t version = 0;
        rc_desired_t d;
        rc_result_t r = rc_poll(c, token, since, &version, &d);
        tls_release_if_unreusable();
        if (r == RC_HALTED) { wf_logf(WF_WARN, "poll: token refused: pairing again"); return; }
        if (r == RC_RETRY) {
            wf_logf(WF_WARN, "poll: failed (HTTP %lu), retry in %lu s", (unsigned long)c->http_status,
                    (unsigned long)backoff / 1000);
            g_net_state = NET_OFFLINE;
            sleep_ms(backoff);
            backoff = backoff < 60000 ? backoff * 2 : 60000;
            continue;
        }
        backoff = 1000;
        g_net_state = NET_ONLINE;
        if (r == RC_IDLE || version == since) continue;
        // A new desired. Fetching it and switching the adapters is the next stage; for now: say what it is.
        if (d.present)
            wf_logf(WF_INFO, "desired v%lu: %s (%lu KB, %lu-bit) sha256 %.16s...", (unsigned long)version, d.label,
                    (unsigned long)d.size / 1024, (unsigned long)d.bus, d.sha256);
        else
            wf_logf(WF_INFO, "desired v%lu: none (keep serving what is there)", (unsigned long)version);
        s_desired = d;
        since = version;
        g_net_version = version;
        owe_status = true;
    }
}

void net_run(void) {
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

    prov_init(&prov);
    const char *last_error = NULL;
    static rom_client_t client;
    static char mac[18];
    static char token[TOKEN_STORE_MAX_LEN + 1];

    for (;;) {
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
        prov_on_join_result(&prov, jr);
        if (jr != NET_JOIN_OK) {
            wf_logf(WF_WARN, "join %s failed (%d)", net->ssid, (int)jr);
            if (prov.state == PROV_PORTAL) { memset(&s_note, 0, sizeof s_note); s_note.err = PORTAL_ERR_ROUND; }
            continue;
        }
        wf_logf(WF_INFO, "joined %s", net->ssid);
        bool clock = sntp_sync_blocking(30000);
        wf_logf(clock ? WF_INFO : WF_WARN, "sntp: %s", clock ? "clock set" : "NO clock: TLS will fail until it syncs");

        mac_string(mac, sizeof mac);
        rc_init(&client, tls_transport(), server.host, server.port, host_header);
        if (!token_store_load(token, sizeof token)) {
            g_net_state = NET_PAIRING;
            uint32_t backoff = 2000;
            rc_result_t r;
            while ((r = rc_register(&client, prov.cfg.code, WIFIROM_FW_VERSION, mac)) == RC_RETRY) {
                wf_logf(WF_WARN, "register: failed (HTTP %lu), retry in %lu s", (unsigned long)client.http_status,
                        (unsigned long)backoff / 1000);
                sleep_ms(backoff);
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
        poll_loop(&client, token);
        // Token refused: forget it and pair again with a new code from the setup page.
        token_store_erase();
        secure_zero(token, sizeof token);
        prov_on_pairing_code_rejected(&prov);
        last_error = "This board was removed from webadf. Enter a new pairing code.";
    }
}

const char *net_state_name(net_state_t s) {
    static const char *const names[] = {"starting", "setup page", "joining", "pairing", "online", "offline",
                                        "radio failed"};
    return s <= NET_FAILED ? names[s] : "?";
}

void net_desired(rc_desired_t *out) { *out = s_desired; }
