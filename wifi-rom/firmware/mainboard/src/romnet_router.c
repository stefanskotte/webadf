// romnet phase 4's router on the main board: see romnet_router.h, and net_nat.h for the translation.
#include "romnet_router.h"
#include "rom_psram.h"

#include <string.h>
#include "lwip/dns.h"
#include "lwip/ip4.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "pico/critical_section.h"
#include "pico/cyw43_arch.h"
#include "pico/time.h"
#include "romnet_proto.h"
#include "tcp_watch.h"
#include "rom_stream.h"

// The datagrams for the Amiga: the lwIP input hook (core0's network context) and the gateway's own echo replies
// (core1) put them in, core1's pump takes them out. A spin lock, as two put.
#define RING 16
static ROM_PSRAM_COMBO("rnring") uint8_t s_ring[RING][RN_MTU];   // (each slot written before s_n counts it)
static uint16_t s_len[RING];
static uint8_t s_head, s_n;
static critical_section_t s_cs;
static bool s_cs_up, s_on;
// The translation table: PSRAM (not zeroed: nat_ready clears it before its first use; read in lwIP's input hook only
// while s_on, which is set after it). Off every timing path (the link's pump is core1's, the hook is the network's).
static ROM_PSRAM_COMBO("rnnat") nat_t s_nat;
static bool s_nat_ready;
static void nat_ready(void) { if (!s_nat_ready) { nat_init(&s_nat); s_nat_ready = true; } }
static uint32_t s_ring_drops, s_too_big, s_no_pbuf, s_sent;
static ROM_PSRAM_COMBO("rnbuf") uint8_t s_buf[RN_MTU];   // core1's datagram being translated (the lwIP lock held)
static tcp_watch_t s_tw;
static rom_stream_t *volatile s_stream;   // romnet's file channel (rom_xfer.c), its frames beside the datagrams
void romnet_router_set_stream(rom_stream_t *r) { s_stream = r; }        // the board's own TCP to the Amiga, as the link sees it (tcp_watch.h; the lwIP lock held)

// The link as a netif of the board's own stack: 10.42.0.1 on 10.42.0.0/30, no ARP (a point-to-point link). What lwIP
// sends to 10.42.0.2 goes down the link; what the Amiga sends to 10.42.0.1 (other than DNS and a ping, the router's)
// comes up into it. So the board's own TCP reaches the Amiga as on PaulaNET: Transfer over romnet (spec "Phase 4",
// NET:, webadf#9).
static struct netif s_rn0;
static bool s_rn0_up;
static bool put(const uint8_t *d, size_t n);
static uint32_t now_ms(void);
static err_t rn0_output(struct netif *nif, struct pbuf *p, const ip4_addr_t *dst) {
    (void)nif; (void)dst;
    static ROM_PSRAM_COMBO("rnb") uint8_t b[RN_MTU];   // (filled before each use)
    if (p->tot_len > RN_MTU) { s_too_big++; return ERR_OK; }
    u16_t n = pbuf_copy_partial(p, b, p->tot_len, 0);
    bool ok = put(b, n);
    tw_down(&s_tw, b, n, now_ms(), ok);
    return ERR_OK;
}
static err_t rn0_init(struct netif *nif) {
    nif->name[0] = 'r';
    nif->name[1] = 'n';
    nif->mtu = RN_MTU;
    nif->output = rn0_output;
    nif->flags = 0;   // (no ARP, no broadcast: point to point)
    return ERR_OK;
}

static uint32_t now_ms(void) { return to_ms_since_boot(get_absolute_time()); }
static struct netif *sta(void) { return &cyw43_state.netif[CYW43_ITF_STA]; }

// The Wi-Fi's address and DNS server, as lwIP has them now (the lwIP lock held).
static void addresses(void) {
    struct netif *n = sta();
    s_nat.wan_ip = netif_is_up(n) && netif_is_link_up(n) ? lwip_ntohl(ip4_addr_get_u32(netif_ip4_addr(n))) : 0;
    const ip_addr_t *d = dns_getserver(0);
    s_nat.dns_ip = d ? lwip_ntohl(ip4_addr_get_u32(ip_2_ip4(d))) : 0;
}

static bool put(const uint8_t *d, size_t n) {
    bool ok = false;
    critical_section_enter_blocking(&s_cs);
    if (s_n == RING) s_ring_drops++;
    else {
        ok = true;
        uint8_t t = (uint8_t)((s_head + s_n) % RING);
        memcpy(s_ring[t], d, n);
        s_len[t] = (uint16_t)n;
        s_n++;
    }
    critical_section_exit(&s_cs);
    return ok;
}

void romnet_router_set(bool on) {
    if (!s_cs_up) { critical_section_init(&s_cs); s_cs_up = true; }
    cyw43_arch_lwip_begin();
    nat_ready();
    if (on && !s_on) { nat_init(&s_nat); s_head = s_n = 0; tw_reset(&s_tw); }
    if (on && !s_rn0_up) {
        ip4_addr_t a, m, g;
        IP4_ADDR(&a, 10, 42, 0, 1);
        IP4_ADDR(&m, 255, 255, 255, 252);
        IP4_ADDR(&g, 0, 0, 0, 0);
        if (netif_add(&s_rn0, &a, &m, &g, NULL, rn0_init, ip4_input)) s_rn0_up = true;
    }
    if (s_rn0_up) {
        if (on) { netif_set_up(&s_rn0); netif_set_link_up(&s_rn0); }
        else { netif_set_link_down(&s_rn0); netif_set_down(&s_rn0); }
    }
    s_on = on;
    cyw43_arch_lwip_end();
}

bool romnet_router_on(void) { return s_on; }

static volatile uint32_t s_last_up_ms;   // the Amiga's last datagram (romnet_router_last_up_ms)
uint32_t romnet_router_last_up_ms(void) { return s_last_up_ms; }
void romnet_router_driver_seen(void) { s_last_up_ms = now_ms() | 1; }

bool romnet_router_up(void *ctx, const uint8_t *d, size_t n) {
    (void)ctx;
    if (!s_on || n > RN_MTU) return true;   // (taken: dropped)
    s_last_up_ms = now_ms() | 1;   // (0: never)
    if (n && d[0] == RN_STR_TAG) { if (s_stream) rs_up(s_stream, d, n); return true; }   // the file channel's
    memcpy(s_buf, d, n);
    cyw43_arch_lwip_begin();
    addresses();
    int r = nat_out(&s_nat, s_buf, n, now_ms());
    if (r == NAT_LOCAL && s_rn0_up) {   // to the board's own stack, on the link's netif
        struct pbuf *p = pbuf_alloc(PBUF_RAW, (u16_t)n, PBUF_RAM);
        tw_up(&s_tw, s_buf, n, now_ms());
        if (!p) s_no_pbuf++;
        else { memcpy(p->payload, s_buf, n); if (s_rn0.input(p, &s_rn0) != ERR_OK) pbuf_free(p); }
    }
    if (r == NAT_SEND) {
        struct netif *nif = sta();
        struct pbuf *p = pbuf_alloc(PBUF_LINK, (u16_t)n, PBUF_RAM);   // (lwIP's heap: none to spare, dropped)
        if (!p) s_no_pbuf++;
        else {
            memcpy(p->payload, s_buf, n);
            ip4_addr_t dst;
            ip4_addr_set_u32(&dst, lwip_htonl((uint32_t)s_buf[16] << 24 | (uint32_t)s_buf[17] << 16 | (uint32_t)s_buf[18] << 8 | s_buf[19]));
            if (nif->output(nif, p, &dst) == ERR_OK) s_sent++;
            pbuf_free(p);
        }
    }
    cyw43_arch_lwip_end();
    if (r == NAT_REPLY) put(s_buf, n);   // the gateway's own echo reply
    return true;
}

size_t romnet_router_down(void *ctx, uint8_t *d) {
    (void)ctx;
    if (!s_cs_up) return 0;
    size_t n = 0;
    critical_section_enter_blocking(&s_cs);
    if (s_n) {
        n = s_len[s_head];
        memcpy(d, s_ring[s_head], n);
        s_head = (uint8_t)((s_head + 1) % RING);
        s_n--;
    }
    critical_section_exit(&s_cs);
    if (!n && s_stream && s_on) n = rs_down(s_stream, d);   // the file channel's frames when no datagram waits
    return n;
}

// lwIP's input hook (romnet_lwip_hooks.h): 1 takes the datagram (freed here), 0 leaves it to lwIP.
int romnet_ip4_input(struct pbuf *p, struct netif *inp) {
    if (!s_on || inp != sta() || p->tot_len < 20) return 0;
    static ROM_PSRAM_COMBO("rnb") uint8_t b[RN_MTU];   // (filled before each use)
    if (p->tot_len > RN_MTU) {
        // Too big for the link: if it is the Amiga's (a NAT port), dropped here; lwIP's own pass.
        uint8_t h[28];
        if (pbuf_copy_partial(p, h, sizeof h, 0) != sizeof h) return 0;
        size_t hl = (size_t)(h[0] & 15) * 4;
        uint8_t hp[4];
        if (pbuf_copy_partial(p, hp, 4, (u16_t)hl) != 4) return 0;
        uint16_t port = h[9] == 1 ? 0 : (uint16_t)(hp[2] << 8 | hp[3]);
        if (h[9] != 1 && port - NAT_PORT_LO < NAT_PORT_N) { s_too_big++; pbuf_free(p); return 1; }
        return 0;
    }
    u16_t n = pbuf_copy_partial(p, b, p->tot_len, 0);
    if (n != p->tot_len) return 0;
    if (nat_in(&s_nat, b, n, now_ms()) != NAT_SEND) return 0;
    put(b, n);
    pbuf_free(p);
    return 1;
}

bool romnet_router_owns(uint8_t proto, uint16_t port, uint32_t rip, uint16_t rport) {
    return s_on && nat_owns(&s_nat, proto, port, rip, rport, now_ms());
}

void romnet_router_counts(uint32_t *out, uint32_t *in, uint32_t *drops, int *live) {
    cyw43_arch_lwip_begin();
    nat_ready();
    *out = s_nat.out;
    *in = s_nat.in;
    *drops = s_nat.drops;
    *live = nat_live(&s_nat, now_ms());
    cyw43_arch_lwip_end();
}

void romnet_router_stats(romnet_router_stats_t *s) {
    cyw43_arch_lwip_begin();
    nat_ready();
    s->nat = s_nat;
    s->live = nat_live(&s_nat, now_ms());
    cyw43_arch_lwip_end();
    s->ring_drops = s_ring_drops;
    s->too_big = s_too_big;
    s->no_pbuf = s_no_pbuf;
    s->sent = s_sent;
    s->queued = s_n;
}

void romnet_router_tcp(tw_counts_t *out, bool mark) {
    cyw43_arch_lwip_begin();
    if (mark) tw_mark(&s_tw, now_ms());
    *out = s_tw.n;
    cyw43_arch_lwip_end();
}
