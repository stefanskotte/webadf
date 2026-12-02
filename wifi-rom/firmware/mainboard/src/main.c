/*
 * wifirom main board.
 *   core0: the network side (net_main.c): Wi-Fi setup page, join, pairing with webadf, polling for the ROM.
 *   core1: the USB-serial console ("rom ..." for the adapters, "net" for the network side, "wf server ..." for
 *          the server override, as on the floppy) and the log drain.
 * The adapters serve the Amiga by themselves; nothing here is in their timing path.
 *
 * Firmware updates (the floppy's A/B path, fw_rom.c compiled in place): main() first buys a trial that proved itself
 * last boot (fw_rom_boot_early, single-core, PSRAM still down: the boot ROM's buy hangs with PSRAM configured), then
 * brings PSRAM up itself (PICO_RUNTIME_SKIP_INIT_PSRAM, CMakeLists.txt). Core1's loop runs fw_rom_service: the one
 * place an update's reboot happens, the trial's 5-minute deadline, and the watchdog's feed while on trial.
 */
#include <stdio.h>
#include <string.h>
#include "wifirom_version.h"   // generated: WIFIROM_FW_VERSION (../VERSION + git)
#include "adapter_link.h"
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
#include "tusb.h"
#include "wf_log.h"
#include "fw_rom.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"

static void net_line(void) {
    uint8_t m[6];
    net_radio_mac(m);
    printf("net: %s; setup network %s%02X%02X; poll version %lu; last job %d\n", net_state_name(g_net_state),
           PORTAL_AP_PREFIX, m[4], m[5], (unsigned long)g_net_version, g_net_job);
    static char ports[160];
    net_ports_line(ports, sizeof ports);
    printf("net: adapters %s\n", ports);
    static char fw[384];
    net_fw_line(fw, sizeof fw);
    printf("net: firmware %s\n", fw);
}

// The 1200-baud touch (tools/mb.py --bootsel): the SDK's own handler is off (PICO_ENABLE_USB_RESET_VIA_BAUD_RATE=0,
// CMakeLists.txt), so BOOTSEL goes through net_request_reboot and the board leaves the Wi-Fi first. Runs in the USB
// interrupt: the request is two stores; core1's loop bounds it. (picotool's reboot/-f goes through the SDK's reset
// interface instead, at once, without the leave.)
void tud_cdc_line_coding_cb(uint8_t itf, cdc_line_coding_t const *coding) {
    (void)itf;
    if (coding->bit_rate == 1200) net_request_reboot(NET_REBOOT_BOOTSEL, "1200-baud touch");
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
        net_request_reboot(NET_REBOOT_APP, "wf server set");
        break;
    case SC_TLS:
        if (!override_store_load(&o)) { printf("wf: no server override to change\n"); break; }
        o.tls = c->tls;
        printf("wf: %s; rebooting\n", override_store_save(&o) ? "saved" : "NOT saved");
        net_request_reboot(NET_REBOOT_APP, "wf server tls");
        break;
    case SC_CLEAR:
        override_store_erase();
        printf("wf: back to %s; rebooting\n", WEBADF_HOST);
        net_request_reboot(NET_REBOOT_APP, "wf server clear");
        break;
    case SC_REBOOT:
        printf("wf: rebooting\n");
        net_request_reboot(NET_REBOOT_APP, "wf reboot");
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
    // The watchdog fw_rom_boot_early armed for the boot path: on a trial, the trial's own (8 s, fed below: the boot ROM
    // reverts an image that hangs before it is kept); otherwise off, as this board always ran (core1 waits on the
    // link for as long as an upload holds it, and core0 on the network: neither feeds on a fixed beat).
    if (fw_rom_trial_boot()) fw_rom_watchdog_start();
    else watchdog_disable();
    static sc_state_t sc;
    sc_init(&sc);
    static char line[LINE_MAX + 1];
    int len = 0;
    while (true) {
        fw_rom_service();   // an update's reboot, the trial's deadline, the trial's watchdog
        wf_log_drain(4);
        // A reboot asked for: core0 leaves the network and reboots (net_main.h). If it hasn't by now, this core does.
        if (net_reboot_overdue()) {
            printf("reboot: the network side did not leave within %u ms: rebooting without leaving\n",
                   (unsigned)NET_REBOOT_GRACE_MS);
            sleep_ms(50);
            net_reboot_now();
        }
        rom_console_idle();   // romnet's echo, when on (rom_console.h)
        int ch = getchar_timeout_us(rom_console_busy() ? 100 : 5000);
        if (ch == PICO_ERROR_TIMEOUT) continue;
        sc_cmd_t cmd;
        if (sc_feed_char(&sc, ch, &cmd) && cmd.kind != SC_NONE) { wf_action(&cmd); len = 0; continue; }
        if (ch == '\r' || ch == '\n') {
            line[len] = 0;
            if (!strcmp(line, "net")) net_line();
            else if (!strcmp(line, "bootsel")) {
                printf("bootsel: leaving the network first\n");
                net_request_reboot(NET_REBOOT_BOOTSEL, "bootsel");
            }
            else if (len) rom_console_line(line);
            len = 0;
        } else if (len < LINE_MAX) {
            line[len++] = (char)ch;
        }
    }
}

static __attribute__((aligned(32))) uint32_t console_stack[8 * 1024 / 4];

// The SDK's (hardware_psram/psram.c), run here instead of before main (PICO_RUNTIME_SKIP_INIT_PSRAM).
extern void runtime_init_setup_psram(void);

int main(void) {
    // FIRST: a trial that proved itself last boot is bought here, single-core, before PSRAM (fw_rom.c).
    fw_rom_boot_early(WIFIROM_FW_VERSION);
    // THEN PSRAM, on every boot, before anything that touches it. IRQs off: it runs flash_start_xip (XIP briefly
    // down), which the pre-main init ran with no IRQ sources live; the default alarm pool's timer IRQ already is.
    {
        uint32_t irq = save_and_disable_interrupts();
        runtime_init_setup_psram();
        restore_interrupts(irq);
    }
    stdio_init_all();
    wf_log_init();
    fw_rom_boot_init();
    link_set_board(&LINK_BOARD_MAINBOARD);
    link_init();
    flash_safe_execute_core_init();
    net_fw_boot();
    printf("wifirom main board %s (" __DATE__ " " __TIME__ "): \"rom help\", \"net\", \"bootsel\", \"wf reboot\"\n",
           WIFIROM_FW_VERSION);
    multicore_launch_core1_with_stack(console_main, console_stack, sizeof console_stack);
    net_run();
}
