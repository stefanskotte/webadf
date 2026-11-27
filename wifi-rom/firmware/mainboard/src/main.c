/*
 * wifirom main board.
 *   core0: the network side (net_main.c): Wi-Fi setup page, join, pairing with webadf, polling for the ROM.
 *   core1: the USB-serial console ("rom ..." for the adapters, "net" for the network side, "wf server ..." for
 *          the server override, as on the floppy) and the log drain.
 * The adapters serve the Amiga by themselves; nothing here is in their timing path.
 */
#include <stdio.h>
#include <string.h>
#include "adapter_link.h"
#include "hardware/watchdog.h"
#include "net_main.h"
#include "net_radio.h"
#include "portal_http.h"
#include "override_store.h"
#include "pico/flash.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "pico/stdio_usb.h"
#include "rom_console.h"
#include "serial_cmd.h"
#include "wf_log.h"

static void net_line(void) {
    rc_desired_t d;
    net_desired(&d);
    uint8_t m[6];
    net_radio_mac(m);
    printf("net: %s; setup network %s%02X%02X; desired version %lu", net_state_name(g_net_state), PORTAL_AP_PREFIX,
           m[4], m[5], (unsigned long)g_net_version);
    if (d.present) printf(": %s (%lu KB, %lu-bit, sha256 %.16s...)", d.label, (unsigned long)d.size / 1024,
                          (unsigned long)d.bus, d.sha256);
    printf("\n");
}

// The floppy's server-override grammar ("wf server ...", "wf reboot"): serial_cmd.c parses, this acts.
static void wf_action(const sc_cmd_t *c) {
    server_override_t o;
    switch (c->kind) {
    case SC_SHOW: {
        bool have = override_store_load(&o);
        if (have) printf("wf: server %s:%u (tls %s)\n", o.host, o.port, o.tls ? "noverify" : "verify");
        else printf("wf: server %s (default)\n", WEBADF_HOST);
        break;
    }
    case SC_SET:
        memset(&o, 0, sizeof o);
        snprintf(o.host, sizeof o.host, "%s", c->host);
        o.port = c->port;
        o.tls = OVR_TLS_VERIFY;
        printf("wf: %s; rebooting\n", override_store_save(&o) ? "saved" : "NOT saved");
        sleep_ms(100);
        watchdog_reboot(0, 0, 10);
        break;
    case SC_TLS:
        if (!override_store_load(&o)) { printf("wf: no server override to change\n"); break; }
        o.tls = c->tls;
        printf("wf: %s; rebooting\n", override_store_save(&o) ? "saved" : "NOT saved");
        sleep_ms(100);
        watchdog_reboot(0, 0, 10);
        break;
    case SC_CLEAR:
        override_store_erase();
        printf("wf: back to %s; rebooting\n", WEBADF_HOST);
        sleep_ms(100);
        watchdog_reboot(0, 0, 10);
        break;
    case SC_REBOOT:
        printf("wf: rebooting\n");
        sleep_ms(100);
        watchdog_reboot(0, 0, 10);
        break;
    case SC_ASK:
    case SC_ERROR:
        if (c->text) printf("wf: %s\n", c->text);
        break;
    default:
        break;
    }
}

#define LINE_MAX 128

static void console_main(void) {
    flash_safe_execute_core_init();   // core0 writes settings to flash: this core must be parkable
    static sc_state_t sc;
    sc_init(&sc);
    static char line[LINE_MAX + 1];
    int len = 0;
    while (true) {
        wf_log_drain(4);
        int ch = getchar_timeout_us(5000);
        if (ch == PICO_ERROR_TIMEOUT) continue;
        sc_cmd_t cmd;
        if (sc_feed_char(&sc, ch, &cmd) && cmd.kind != SC_NONE) { wf_action(&cmd); len = 0; continue; }
        if (ch == '\r' || ch == '\n') {
            line[len] = 0;
            if (!strcmp(line, "net")) net_line();
            else if (len) rom_console_line(line);
            len = 0;
        } else if (len < LINE_MAX) {
            line[len++] = (char)ch;
        }
    }
}

static __attribute__((aligned(32))) uint32_t console_stack[8 * 1024 / 4];

int main(void) {
    stdio_init_all();
    wf_log_init();
    link_init();
    flash_safe_execute_core_init();
    printf("wifirom main board %s (" __DATE__ " " __TIME__ "): \"rom help\", \"net\"\n", WIFIROM_FW_VERSION);
    multicore_launch_core1_with_stack(console_main, console_stack, sizeof console_stack);
    net_run();
}
