#ifndef COMBO_LWIP_HOOKS_H
#define COMBO_LWIP_HOOKS_H
// lwIP's hook file on the combined board (LWIP_HOOK_FILENAME, lwipopts.h: WF_PNET_L2 and WF_ROMNET_NAT both on, the
// WF_ROM_HOST build; spec 2026-12-02-combined-board-design.md section 5). Both sets, which touch different hooks:
//   PaulaNET (pnet_lwip_hooks.h): the DHCP client-id (LWIP_HOOK_DHCP_APPEND_OPTIONS) and the Amiga upload's
//     out-of-order limit (TCP_OOSEQ_BYTES_LIMIT);
//   romnet (wifi-rom mainboard romnet_lwip_hooks.h): every IPv4 datagram past the router's NAT first
//     (LWIP_HOOK_IP4_INPUT), which takes only answers to the romnet Amiga's own mappings (outside ports 0x6000-0x7FFF).
// PaulaNET's sort runs first (pnet_bridge.c, before lwIP's input), so romnet's hook sees only what the sort left to the
// board. In shared-IP mode (pnet_shared.c) both Amigas' traffic goes out from the board's one address, and the sort would
// hand an answer with no lwIP pcb to PaulaNET's Amiga -- romnet's NAT answers included (it has no pcb). So the sort asks
// romnet's NAT too (pnet_owns -> romnet_router_owns -> nat_owns: a live mapping's TCP/UDP answer, or ICMP echo reply by
// id) and keeps those for the board, where this hook takes them.
#include "pnet_lwip_hooks.h"
#include "romnet_lwip_hooks.h"
#endif
