#pragma once
// The main board's network side, on core0 (net_main.c). The console on core1 reads its state.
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
