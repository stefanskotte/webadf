#pragma once
/*
 * romnet phase 4's router on the main board (spec "Phase 4"): the Amiga's datagrams through net_nat.c onto the Wi-Fi,
 * and the answers back into a ring the pump (net_echo.c's, router mode) takes DOWN frames from. romnet_router.c (the
 * lwIP glue) on the board; the console uses only this.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "net_nat.h"
#include "tcp_watch.h"

void romnet_router_set(bool on);
bool romnet_router_on(void);
// When the Amiga's driver was last seen (a datagram from it, or its session: ms since boot, never 0), 0 never (rom_xfer.c).
uint32_t romnet_router_last_up_ms(void);
// romnet.device's session seen (the pump, rom_console.c): it runs, whether or not it sends anything.
void romnet_router_driver_seen(void);
// net_echo's router callbacks (net_up_fn, net_down_fn): an UP datagram from the Amiga (core1, takes the lwIP lock), and
// the next datagram for it (0: none).
bool romnet_router_up(void *ctx, const uint8_t *d, size_t n);
size_t romnet_router_down(void *ctx, uint8_t *d);
// The combined board (wifi-floppy pnet_bridge.c, PaulaNET's shared-IP sort): is a datagram from the Wi-Fi to port (ICMP
// echo reply: id) from rip:rport an answer romnet's NAT will take (nat_owns)? False while the router is off. lwIP's
// network context (the lwIP lock held), as the input hook.
bool romnet_router_owns(uint8_t proto, uint16_t port, uint32_t rip, uint16_t rport);
typedef struct { nat_t nat; uint32_t ring_drops, too_big, no_pbuf, sent, queued; int live; } romnet_router_stats_t;
void romnet_router_stats(romnet_router_stats_t *s);
// The NAT's counters alone (no table copy: the status's diag object, from the poll's core): out, in, dropped, live.
void romnet_router_counts(uint32_t *out, uint32_t *in, uint32_t *drops, int *live);
// The board's TCP to the Amiga as the link sees it (tcp_watch.h): its counters now; mark: a file starts (rom_xfer.c).
void romnet_router_tcp(tw_counts_t *out, bool mark);
// romnet's file channel (rom_stream.h): its frames from the Amiga go to it, and it fills the DOWNs no datagram takes.
struct rom_stream_s;
void romnet_router_set_stream(struct rom_stream_s *r);
