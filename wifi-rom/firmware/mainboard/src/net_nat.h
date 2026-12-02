#pragma once
/*
 * romnet phase 4's NAPT (docs/superpowers/specs/2026-11-30-romnet-design.md, "Phase 4"): the Amiga at RN_NAT_AMIGA on
 * a point-to-point link with the main board at RN_NAT_GW; its IPv4 datagrams go out from the board's Wi-Fi address,
 * and what comes back for them comes back to it. Pure (no lwIP): datagrams in place, addresses host order.
 *   - TCP and UDP by port, ICMP echo by its id, to outside ports NAT_PORT_LO.. (clear of lwIP's own 0xC000-0xFFFF).
 *   - Symmetric: an answer must come from where the Amiga sent.
 *   - DNS: to RN_NAT_GW:53 goes to the Wi-Fi's DNS server; its answer comes back from RN_NAT_GW:53.
 *   - An echo request to RN_NAT_GW is answered here (NAT_REPLY): the link testable with no Internet.
 *   - TCP SYNs: MSS clamped to NAT_MSS (the link's 576-byte MTU).
 *   - Not translated (NAT_DROP, counted): fragments, ICMP other than echo, a bad header, the table full of live flows.
 * Checksums are adjusted incrementally (RFC 1624).
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RN_NAT_AMIGA  0x0A2A0002u   // 10.42.0.2
#define RN_NAT_GW     0x0A2A0001u   // 10.42.0.1
#define NAT_PORT_LO   0x6000u
#define NAT_PORT_N    0x2000u
#define NAT_ENTRIES   128
#define NAT_MSS       536
#define NAT_UDP_MS    60000u
#define NAT_TCP_MS    1800000u
#define NAT_FIN_MS    10000u

enum { NAT_DROP, NAT_SEND, NAT_REPLY, NAT_NOT_OURS, NAT_LOCAL };

typedef struct {
    uint8_t proto;                // 0: free
    uint8_t closing;              // TCP: a FIN or RST seen
    uint16_t aport, xport;        // the Amiga's port (ICMP: id), the outside one
    uint16_t rport, oport;        // the remote's port as sent to, and as the Amiga addressed it (DNS: 53 both)
    uint32_t rip, oip;            // the remote's address as sent to, and as the Amiga addressed it (DNS: RN_NAT_GW)
    uint32_t last_ms;
} nat_entry_t;

typedef struct {
    nat_entry_t e[NAT_ENTRIES];
    uint32_t wan_ip, dns_ip;      // the board's Wi-Fi address and its DNS server (0: none yet)
    uint16_t next;
    uint32_t out, in, replies, drops, full, mss_clamped, not_ours, local;
} nat_t;

void nat_init(nat_t *n);
// A datagram from the Amiga, pkt[0..len): translated in place for the Wi-Fi (NAT_SEND), answered in place for the
// Amiga (NAT_REPLY), for the board itself (NAT_LOCAL, untouched: to RN_NAT_GW other than DNS and its ping, for the
// board's own stack on the link, the way Transfer talks: spec "Phase 4", NET:), or NAT_DROP.
int nat_out(nat_t *n, uint8_t *pkt, size_t len, uint32_t now_ms);
// A datagram from the Wi-Fi: translated in place for the Amiga (NAT_SEND), or NAT_NOT_OURS (lwIP's own: untouched).
int nat_in(nat_t *n, uint8_t *pkt, size_t len, uint32_t now_ms);
// Would nat_in take an answer from rip:rport to outside port x (proto 6 or 17; ICMP 1: an echo reply with id x, rport
// ignored)? A live mapping matches it. Untouched, uncounted: the combined board's PaulaNET sort asks it (pnet_bridge.c)
// so an answer for romnet's Amiga, on the address PaulaNET's Amiga shares, reaches the NAT and not that Amiga.
bool nat_owns(const nat_t *n, uint8_t pr, uint16_t x, uint32_t rip, uint16_t rport, uint32_t now_ms);
// Live mappings now.
int nat_live(const nat_t *n, uint32_t now_ms);

// The Internet checksum of b[0..len) (RFC 1071), and its incremental update for a 16-bit field going from old to new
// (RFC 1624): for the tests too.
uint16_t nat_cksum(const uint8_t *b, size_t len, uint32_t seed);
uint16_t nat_cksum_adjust(uint16_t sum, uint16_t old, uint16_t neu);
