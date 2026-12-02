#ifndef COMBO_LWIP_HOOKS_H
#define COMBO_LWIP_HOOKS_H
// lwIP's hook file on the combined board (LWIP_HOOK_FILENAME, lwipopts.h: WF_PNET_L2 and WF_ROMNET_NAT both on, the
// WF_ROM_HOST build; spec 2026-12-02-combined-board-design.md section 5). Both sets, which touch different hooks:
//   PaulaNET (pnet_lwip_hooks.h): the DHCP client-id (LWIP_HOOK_DHCP_APPEND_OPTIONS) and the Amiga upload's
//     out-of-order limit (TCP_OOSEQ_BYTES_LIMIT);
//   romnet (wifi-rom mainboard romnet_lwip_hooks.h): every IPv4 datagram past the router's NAT first
//     (LWIP_HOOK_IP4_INPUT), which takes only answers to the romnet Amiga's own mappings (outside ports 0x6000-0x7FFF).
// PaulaNET's frames for its Amiga are sorted off before lwIP's input (pnet_bridge.c), so the two never see each other's.
#include "pnet_lwip_hooks.h"
#include "romnet_lwip_hooks.h"
#endif
