#ifndef ROMNET_LWIP_HOOKS_H
#define ROMNET_LWIP_HOOKS_H
// lwIP's hook file on the main board (LWIP_HOOK_FILENAME, lwipopts.h, WF_ROMNET_NAT): every IPv4 datagram the Wi-Fi
// brings goes past romnet's router first (romnet_router.c), which takes only those that answer the Amiga's (a NAT
// mapping matches them) and returns 0 for everything else, the board's own, which lwIP then handles as ever.
struct pbuf;
struct netif;
int romnet_ip4_input(struct pbuf *p, struct netif *inp);
#define LWIP_HOOK_IP4_INPUT(p, inp) romnet_ip4_input((p), (inp))
#endif
