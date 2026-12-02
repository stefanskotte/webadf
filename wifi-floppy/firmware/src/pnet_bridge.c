/*
 * PaulaNET protocol: Copyright (C) 2026 RobSmithDev, https://github.com/RobSmithDev/PaulaNET.
 * Used with the author's permission (2026-10-09).
 */
// PaulaNET Phase 1, core1 (pnet_bridge.h). Device-only: excluded from the host build by run.sh;
// every decision it acts on is pnet_sort.c / pnet_ring.c, which are tested.
//
// RECEIVE. The radio driver copies each received frame into a PBUF_POOL pbuf -- one pbuf for
// anything up to PBUF_POOL_BUFSIZE (1516 bytes here), a chain beyond -- and calls the station
// netif's input (the driver's lwIP glue, its process-ethernet callback). We sit there: an
// Amiga-only frame is copied into the PSRAM RX ring and its pbuf freed at once, so the pool the
// TLS receive window depends on (lwipopts.h) is never held by the Amiga; a board frame goes on to
// lwIP's own input, unchanged. This runs in the network context, the lwIP lock held.
//
// SEND. A 2 ms worker in the same context (net_radio_every_ms) hands up to PNET_TX_PER_TICK frames
// from the TX ring to the radio. Not core1's loop: that blocks for seconds inside the long poll.
//
// LOCAL (Phase 4). The board and the Amiga share one MAC, so a frame between them never comes back from the
// radio. The worker hands a frame from the Amiga for the board's address (pnet_sort_a2b_local) to lwIP's own input
// instead of the radio; a hook on the station netif's linkoutput puts a frame from the board for the Amiga's
// address (pnet_sort_b2a_local) into the Amiga's RX ring instead of the radio. Both run on core1 with the lwIP lock
// held -- the worker, and lwIP's own output from core1's code (the poll's TLS, timers) -- so the RX ring keeps one
// producer context. lwIP may call linkoutput from inside the input
// (an ARP or ICMP answer): pnet_input commits its own copy before calling lwIP, so the ring is never mid-write.
//
// SHARED-IP MODE, the default (pnet_shared.h; operator rulings 2026-11-15 and 2026-11-16). Every decision is
// pnet_shared.c's; this file only hands it lwIP's pcb lists (pnet_owns), the board's lease (lease_of) and mask, the
// RX ring slots its DHCP replies are built in, and core0's re-address cursor (pnet_bridge_down). The replies are
// committed from this same context (the worker), so the ring keeps one producer context.
#include "pnet_bridge.h"
#include "pnet_shared.h"
#include "pnet_frame.h"        // PNET_MAX_FRAMES
#include "net_radio.h"
#include "wf_log.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/def.h"          // lwip_ntohl
#include "lwip/tcp.h"
#include "lwip/priv/tcp_priv.h"   // tcp_active_pcbs, tcp_listen_pcbs, tcp_tw_pcbs (shared mode's demux)
#include "lwip/udp.h"             // udp_pcbs
#include "lwip/dns.h"             // dns_getserver
#include "lwip/dhcp.h"            // netif_dhcp_data: the network's DHCP server id
#include <string.h>
#include "hardware/psram.h"    // psram_check_address
#include "pico/stdlib.h"
#include "hardware/sync.h"       // __dmb (pnet_bridge_down_req)
#if WF_ROMNET_NAT
#include "romnet_router.h"       // the combined board: romnet's NAT answers on the shared address (pnet_owns)
#endif

#define PNET_RX_SLOTS    64u
#define PNET_TX_SLOTS    32u
#define PNET_TX_TICK_MS  2u
#define PNET_TX_PER_TICK 8u
#define PNET_ETH_HDR     14u   // the shortest frame the Amiga's ring may carry
_Static_assert(PNET_TX_SLOTS >= PNET_MAX_FRAMES, "a batch of PNET_MAX_FRAMES frames fits an empty TX ring; any frames that do not fit the ring are dropped and counted (pnet_link_take)");

static __uninitialized_psram("pnetrx") uint8_t s_rx_mem[PNET_RX_SLOTS * PNET_RING_SLOT];
static __uninitialized_psram("pnettx") uint8_t s_tx_mem[PNET_TX_SLOTS * PNET_RING_SLOT];
pnet_ring_t g_pnet_rx, g_pnet_tx;

static pnet_sort_t s_sort;           // the network context only
static netif_input_fn s_next;        // lwIP's own input, taken over by the hook
static netif_linkoutput_fn s_next_out;   // the radio driver's linkoutput, taken over by the local hook
static volatile uint32_t s_a2b, s_b2a, s_local_drops;
static volatile uint32_t s_in_amiga, s_in_both, s_big, s_chained, s_hooks, s_tx_sent, s_tx_err;
static volatile uint32_t s_tx_no[PNET_TX_N], s_board_ip;
// Phase 3 (plan 2026-10-12, ruling 3): Network mode on. Written by core0, read here in the network context.
// Off: the hook hands every frame to lwIP untouched and the worker sends nothing.
static volatile bool s_on;
void pnet_bridge_set_on(bool on) { s_on = on; }

void pnet_bridge_init(void) {
    pnet_ring_init(&g_pnet_rx, s_rx_mem, PNET_RX_SLOTS);
    pnet_ring_init(&g_pnet_tx, s_tx_mem, PNET_TX_SLOTS);
    if (!psram_check_address(&s_rx_mem[sizeof s_rx_mem - 1]) ||
        !psram_check_address(&s_tx_mem[sizeof s_tx_mem - 1]))
        wf_logf(WF_ERR, "pnet: the frame rings are not backed by PSRAM -- L2 sharing will fail");
}

static uint32_t board_ip_of(struct netif *nif) { return lwip_ntohl(ip4_addr_get_u32(netif_ip4_addr(nif))); }
static uint32_t host_ip(const ip_addr_t *a) { return a ? lwip_ntohl(ip4_addr_get_u32(ip_2_ip4(a))) : 0u; }

// Shared mode's demux (pnet_shared.h IN): does lwIP hold a live pcb for this tuple? The network context, lock held.
static bool pnet_owns(void *ctx, uint8_t proto, uint16_t lport, uint32_t rip, uint16_t rport) {
    (void)ctx;
#if WF_ROMNET_NAT
    // The combined board: romnet's NAT sends its Amiga's datagrams from this same address (outside ports and echo ids
    // NAT_PORT_LO..), and takes their answers in lwIP's IPv4 input hook -- after this sort, and with no pcb lwIP could
    // show here. An answer to a live mapping is the board's (lwIP's input, then the hook); never PaulaNET's Amiga.
    if (romnet_router_owns(proto, lport, rip, rport)) return true;
#endif
    if (proto == 6u) {
        for (struct tcp_pcb *p = tcp_active_pcbs; p; p = p->next)
            if (p->local_port == lport && p->remote_port == rport && host_ip(&p->remote_ip) == rip) return true;
        for (struct tcp_pcb *p = tcp_tw_pcbs; p; p = p->next)
            if (p->local_port == lport && p->remote_port == rport && host_ip(&p->remote_ip) == rip) return true;
        for (struct tcp_pcb_listen *l = tcp_listen_pcbs.listen_pcbs; l; l = l->next)
            if (l->local_port == lport) return true;
        return false;
    }
    if (proto == 17u) {
        for (struct udp_pcb *u = udp_pcbs; u; u = u->next) {
            if (u->local_port != lport) continue;
            if (!(u->flags & UDP_FLAGS_CONNECTED)) return true;          // DNS, SNTP: bound, unconnected
            // udp_input's own rule: a connected pcb's remote address may be ANY (the DHCP client: ANY:67).
            const uint32_t r = host_ip(&u->remote_ip);
            if (u->remote_port == rport && (r == 0u || r == rip)) return true;
        }
    }
    return false;
}

// The board's own lease, which shared mode hands the Amiga. Static: core1's stack is measured tight.
static pnet_lease_t s_lease;
static const pnet_lease_t *lease_of(struct netif *nif) {
    s_lease.ip = board_ip_of(nif);
    s_lease.mask = lwip_ntohl(ip4_addr_get_u32(netif_ip4_netmask(nif)));
    s_lease.gw = lwip_ntohl(ip4_addr_get_u32(netif_ip4_gw(nif)));
    for (u8_t i = 0; i < 2u; i++) s_lease.dns[i] = host_ip(dns_getserver(i));
    const struct dhcp *d = netif_dhcp_data(nif);
    s_lease.server = d ? host_ip(&d->server_ip_addr) : 0u;
    memcpy(s_lease.mac, nif->hwaddr, 6);
    return &s_lease;
}

// Before every sorter call: the board's mask (the static-address escape), core0's finished re-address, and the
// board's address itself -- so shared mode begins (and follows a move) with no frame needed, and lwIP's own frames
// (pnet_linkoutput) and the Transfer address (pnet_bridge_stats) see it at once.
static volatile uint32_t s_down_done;   // core0 writes (pnet_bridge_down_done), the network context reads
static void pnet_sort_inputs(struct netif *nif) {
    pnet_sort_set_mask(&s_sort, lwip_ntohl(ip4_addr_get_u32(netif_ip4_netmask(nif))));
    s_sort.sh.down_done = s_down_done;
    pnet_shared_follow(&s_sort, board_ip_of(nif));
}

static err_t pnet_input(struct pbuf *p, struct netif *nif) {
    if (!s_on) return s_next(p, nif);   // not Network: lwIP's own input, as before
    if (p->len != p->tot_len) s_chained++;            // sorted on the first pbuf's bytes
    pnet_sort_inputs(nif);
    const pnet_sort_to_t to = pnet_sort_rx(&s_sort, (const uint8_t *)p->payload, p->len, board_ip_of(nif));
    if (to & PNET_SORT_AMIGA) {
        // pnet_ring_commit does not check the length: 14..PNET_RING_MTU is enforced here. (The
        // sorter never says AMIGA below 14 bytes; the lower bound states the contract, not a case.)
        if (p->tot_len > PNET_RING_MTU || p->tot_len < PNET_ETH_HDR) {
            s_big++;
        } else {
            uint8_t *d = pnet_ring_claim(&g_pnet_rx);   // NULL when full: counted in drops
            if (d) {
                pbuf_copy_partial(p, d, p->tot_len, 0);
                pnet_ring_commit(&g_pnet_rx, p->tot_len);
                if (to == PNET_SORT_BOTH) s_in_both++; else s_in_amiga++;
            }
        }
    }
    if (to & PNET_SORT_BOARD) return s_next(p, nif);  // lwIP's input owns p from here
    pbuf_free(p);
    return ERR_OK;
}

// Phase 4: a frame from the Amiga for the board, into lwIP's own input as if the radio had received it. From the
// lwIP heap (PBUF_RAM), never PBUF_POOL: the pool is the long poll's TLS receive window (lwipopts.h), and IPv4
// reassembly could pin pool buffers for seconds (review I1). Capped at PNET_LOCAL_A2B_MAX: ARP, a ping, TCP SYNs and
// ACKs -- and Receive's replies (Phase 4): its longest OK line (a 36-char id and a 255-byte saved path) is ~310 bytes
// of TCP payload, ~364 on the wire, and a frame dropped here is dropped on every retransmit too, so the board never
// sees the OK and sends the file again (review C2).
// Uploads (fw 1.19.0, spec 2026-10-18 U9): any frame the ring holds (PNET_RING_MTU; the spec's "1,514" is this cap,
// plan ruling P4). The frame's pbuf lives only until amiga_tcp.c's receive callback copies it into PSRAM and frees
// it, before the next frame is input, so lwIP heap use stays at about one frame (measured in plan Task 1).
#define PNET_LOCAL_A2B_MAX PNET_RING_MTU
static void pnet_to_board(struct netif *nif, const uint8_t *f, uint16_t len) {
    struct pbuf *p = s_next && len <= PNET_LOCAL_A2B_MAX ? pbuf_alloc(PBUF_RAW, len, PBUF_RAM) : NULL;
    if (!p) { s_local_drops++; return; }
    pbuf_take(p, f, len);
    if (s_sort.sh.on) pnet_shared_to_board((uint8_t *)p->payload, len, s_sort.sh.ip, nif->hwaddr);
    else pnet_local_to_board((uint8_t *)p->payload, len, nif->hwaddr);   // PBUF_RAM: one contiguous buffer
    if (s_next(p, nif) != ERR_OK) { pbuf_free(p); s_local_drops++; return; }
    s_a2b++;
}

// Phase 4: the board's own frames. One for the Amiga goes into its RX ring, not the radio; anything else is the
// radio driver's, unchanged. lwIP keeps ownership of p either way.
static err_t pnet_linkoutput(struct netif *nif, struct pbuf *p) {
    if (s_on && p->tot_len >= PNET_ETH_HDR) {
        uint8_t head[64];                                // ARP (42) and an IPv4 header (34+) fit
        const uint16_t n = pbuf_copy_partial(p, head, sizeof head, 0);
        pnet_sort_inputs(nif);                           // review minor 5: sh.on and sh.ip current for this frame
        const bool shared = s_sort.sh.on;                // shared mode: the Amiga is PNET_SHARED_AMIGA on the bus
        if (shared ? pnet_shared_b2a(&s_sort, head, n) : pnet_sort_b2a_local(&s_sort, head, n, board_ip_of(nif))) {
            if (p->tot_len > PNET_RING_MTU) { s_local_drops++; return ERR_OK; }
            uint8_t *d = pnet_ring_claim(&g_pnet_rx);
            if (!d) return ERR_OK;                       // ring full: lost, counted by the ring (rx drops)
            pbuf_copy_partial(p, d, p->tot_len, 0);
            if (shared) pnet_shared_to_amiga(d, p->tot_len, s_sort.sh.ip, nif->hwaddr);
            else pnet_local_to_amiga(d, p->tot_len, nif->hwaddr);   // the Amiga ignores ARP from its own MAC
            pnet_ring_commit(&g_pnet_rx, p->tot_len);
            s_b2a++;
            return ERR_OK;
        }
    }
    return s_next_out(nif, p);
}

static void pnet_tx_tick(void) {
    if (!s_on) {
        // Not Network: nothing may go out. Frames queued before the mode changed are dropped here (this worker
        // is the TX ring's consumer), so a later Network mode never sends a stale one.
        const uint32_t n = pnet_ring_count(&g_pnet_tx);
        if (n) pnet_ring_drop(&g_pnet_tx, n);
        return;
    }
    struct netif *nif = net_radio_sta_netif();
    const uint32_t board_ip = board_ip_of(nif);
    s_board_ip = board_ip;
    pnet_sort_inputs(nif);
    for (unsigned k = 0; k < PNET_TX_PER_TICK; k++) {
        uint16_t len;
        const uint8_t *f = pnet_ring_peek(&g_pnet_tx, 0, &len);
        if (!f) break;
        const pnet_tx_t v = pnet_sort_tx(&s_sort, f, len, nif->hwaddr, board_ip);
        if (v != PNET_TX_SEND) s_tx_no[v]++;
        else if (pnet_shared_is_dhcp(&s_sort, f, len)) {     // shared mode: the board is the Amiga's DHCP server
            uint8_t *d = pnet_ring_claim(&g_pnet_rx);        // NULL when full: counted; the Amiga resends
            const size_t n = d ? pnet_shared_dhcp_reply(&s_sort, f, len, lease_of(nif), d, PNET_RING_MTU) : 0u;
            if (n) pnet_ring_commit(&g_pnet_rx, (uint16_t)n);
        }
        else if (s_sort.sh.on) {
            if (pnet_shared_a2b(&s_sort, f, len)) pnet_to_board(nif, f, len);
            else if (net_radio_send_ethernet(f, len) == 0) s_tx_sent++;
            else s_tx_err++;
        }
        else if (pnet_sort_a2b_local(f, len, board_ip)) pnet_to_board(nif, f, len);
        else if (net_radio_send_ethernet(f, len) == 0) s_tx_sent++;
        else s_tx_err++;
        pnet_ring_drop(&g_pnet_tx, 1);
    }
}

void pnet_bridge_check(void) {
    net_radio_lock();
    struct netif *nif = net_radio_sta_netif();
    if (nif->input != NULL && nif->input != pnet_input) {
        s_next = nif->input;
        nif->input = pnet_input;
        s_hooks++;
    }
    if (nif->linkoutput != NULL && nif->linkoutput != pnet_linkoutput) {
        s_next_out = nif->linkoutput;
        nif->linkoutput = pnet_linkoutput;
        s_hooks++;
    }
    net_radio_unlock();
}

void pnet_bridge_start(void) {
    pnet_sort_init(&s_sort);                           // before the hook can run
    s_sort.owns = pnet_owns;                           // shared mode's inbound demux (pnet_shared.h)
    pnet_bridge_check();
    if (!net_radio_every_ms(PNET_TX_TICK_MS, pnet_tx_tick))
        wf_logf(WF_ERR, "pnet: no send worker -- the Amiga's frames will not go out");
    uint8_t m[6];
    net_radio_mac(m);
    wf_logf(WF_INFO, "pnet: L2 sharing ready (runs in DF1 Network mode), MAC %02x:%02x:%02x:%02x:%02x:%02x",
            m[0], m[1], m[2], m[3], m[4], m[5]);
}

void pnet_bridge_stats(pnet_bridge_stats_t *o) {
    o->in_amiga = s_in_amiga;
    o->in_both = s_in_both;
    o->rx_drops = g_pnet_rx.drops + s_big;
    o->chained = s_chained;
    o->hooks = s_hooks;
    o->tx_sent = s_tx_sent;
    o->tx_err = s_tx_err;
    for (unsigned i = 0; i < PNET_TX_N; i++) o->tx_no[i] = s_tx_no[i];
    o->clash = *(volatile uint32_t *)&s_sort.clash;    // written in the network context; a log reading
    o->amiga_ip = *(volatile uint32_t *)&s_sort.amiga_ip;
    o->board_ip = s_board_ip;
    o->a2b = s_a2b;
    o->b2a = s_b2a;
    o->local_drops = s_local_drops;
    // Shared mode (pnet_shared.h): written in the network context; a log and report reading, field by field.
    const volatile pnet_shared_t *sh = &s_sort.sh;
    o->shared = sh->on;
    o->own = sh->own;
    o->send_ip = sh->on ? PNET_SHARED_AMIGA : o->amiga_ip;   // pnet_sort_send_ip, read once
    o->sh_entered = sh->entered;
    o->sh_moved = sh->moved;
    o->sh_own = sh->own_n;
    o->sh_held = sh->held;
    o->sh_stale = sh->stale;
    o->sh_down_req = sh->down_req;
    o->sh_old = sh->old;
    o->sh_offers = sh->offers;
    o->sh_acks = sh->acks;
    o->sh_naks = sh->naks;
    o->sh_late = sh->late;
    o->sh_frag_drops = sh->frag_drops;
    o->sh_arp_hidden = sh->arp_hidden;
}

// core0 (pnet_serve_status): the sorter's re-address cursor and whether it is still wanted, then what core0 finished.
// Single words across cores. Review minor 2: down_req FIRST, a barrier, then down_want -- the writer (ask_readdress)
// stores down_want, a barrier, then down_req, so a new request is never seen with the old (false) wish.
uint32_t pnet_bridge_down_req(bool *want) {
    const volatile pnet_shared_t *sh = &s_sort.sh;
    const uint32_t req = sh->down_req;
    __dmb();
    *want = sh->down_want;
    return req;
}
void pnet_bridge_down_done(uint32_t done) { s_down_done = done; }
