#pragma once
// The main board's network side, on core0 (net_main.c). The console on core1 reads its state.
#include <stdbool.h>
#include <stdint.h>
#include "pico/multicore.h"
#include "rom_client.h"

typedef enum { NET_STARTING, NET_PORTAL, NET_JOINING, NET_PAIRING, NET_ONLINE, NET_OFFLINE, NET_FAILED } net_state_t;

extern volatile net_state_t g_net_state;
extern volatile uint32_t g_net_version;   // the last poll version
extern volatile uint32_t g_net_step;
extern volatile int g_net_job;            // the last ROM job delivered (0: none; -1: one that didn't parse)

// Runs the network side. Never returns.
void net_run(void);
const char *net_state_name(net_state_t s);
void net_ports_line(char *out, int cap);
// The board's own firmware update at boot (net_main.c): the update record loaded (the trial's deadline armed when there
// is an image to go back to), a plain boot's record settled, updateProtocol decided. main(), core0, after PSRAM is up
// and the log runs, before core1 starts.
void net_fw_boot(void);
// The console's (core1) line about it: version, partition, updateProtocol, the update's state, the adapter image.
void net_fw_line(char *out, int cap);

// Reboots the firmware asks for itself (the console's "wf reboot", "wf server ...", "bootsel", the 1200-baud touch)
// leave the Wi-Fi first, so the router drops this board's association and keys now (the floppy's leave_before_reboot:
// without it the router kept the old keys and refused the next join for minutes; issue #20). Only core0 touches the
// radio, so any core -- or the USB interrupt -- asks with net_request_reboot; core0 sees it within ~100 ms wherever
// it waits (net_reboot_service), leaves, logs "left the network" and reboots. If core0 has not done so within
// NET_REBOOT_GRACE_MS, core1's console loop reboots anyway (net_reboot_overdue).
typedef enum { NET_REBOOT_NONE = 0, NET_REBOOT_APP, NET_REBOOT_BOOTSEL } net_reboot_t;
#define NET_REBOOT_GRACE_MS 3000u
void net_request_reboot(net_reboot_t kind, const char *why);   // any core, IRQ-safe (two stores)
bool net_reboot_pending(void);
bool net_reboot_overdue(void);                                 // pending for longer than NET_REBOOT_GRACE_MS
void __attribute__((noreturn)) net_reboot_now(void);           // the reboot itself, without the leave
