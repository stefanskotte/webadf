// Host tests for romnet phase 4's NAPT (net_nat.c) against packet fixtures: an ICMP echo out and its reply in, a DNS
// query to the gateway and its answer, a TCP handshake and data both ways (the MSS clamped), every checksum
// recomputed from scratch and compared; what isn't the Amiga's left to lwIP; a ping to the gateway answered here; the
// table full; timeouts; fragments and other ICMP dropped. Run: make -C wifi-rom/firmware/mainboard/test
#include <stdio.h>
#include <string.h>
#include "net_nat.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

#define WAN   0xC0A8012Au   // 192.168.1.42, the board on the Wi-Fi
#define DNS   0xC0A80101u   // 192.168.1.1
#define SITE  0x5DB8D822u   // 93.184.216.34

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void wr32(uint8_t *p, uint32_t v) { wr16(p, (uint16_t)(v >> 16)); wr16(p + 2, (uint16_t)v); }

// A datagram: IPv4 header (20 bytes) + transport t[0..tl), every checksum right.
static size_t ip(uint8_t *p, uint8_t pr, uint32_t src, uint32_t dst, const uint8_t *t, size_t tl) {
    memset(p, 0, 20);
    p[0] = 0x45; wr16(p + 2, (uint16_t)(20 + tl)); wr16(p + 4, 0x1234); p[8] = 64; p[9] = pr;
    wr32(p + 12, src); wr32(p + 16, dst);
    memcpy(p + 20, t, tl);
    wr16(p + 10, nat_cksum(p, 20, 0));
    uint8_t *q = p + 20;
    uint32_t ps = (src >> 16) + (src & 0xffff) + (dst >> 16) + (dst & 0xffff) + pr + (uint32_t)tl;
    if (pr == 6) { wr16(q + 16, 0); wr16(q + 16, nat_cksum(q, tl, ps)); }
    if (pr == 17) { wr16(q + 6, 0); uint16_t c = nat_cksum(q, tl, ps); wr16(q + 6, c ? c : 0xffff); }
    if (pr == 1) { wr16(q + 2, 0); wr16(q + 2, nat_cksum(q, tl, 0)); }
    return 20 + tl;
}
// Every checksum of a datagram, recomputed from scratch: right?
static bool sums_ok(const uint8_t *p) {
    size_t tot = rd16(p + 2), tl = tot - 20;
    if (nat_cksum(p, 20, 0) != 0) return false;
    uint32_t src = rd32(p + 12), dst = rd32(p + 16);
    uint32_t ps = (src >> 16) + (src & 0xffff) + (dst >> 16) + (dst & 0xffff) + p[9] + (uint32_t)tl;
    if (p[9] == 6) return nat_cksum(p + 20, tl, ps) == 0;
    if (p[9] == 17) return rd16(p + 26) == 0 || nat_cksum(p + 20, tl, ps) == 0;
    return nat_cksum(p + 20, tl, 0) == 0;
}

static nat_t n;
static void setup(void) { nat_init(&n); n.wan_ip = WAN; n.dns_ip = DNS; }

static void test_icmp(void) {
    setup();
    uint8_t t[16] = {8, 0, 0, 0, 0x12, 0x34, 0, 1, 'p', 'i', 'n', 'g'}, p[64], r[64];
    size_t l = ip(p, 1, RN_NAT_AMIGA, SITE, t, 12);
    CHECK(nat_out(&n, p, l, 1000) == NAT_SEND && sums_ok(p));
    CHECK(rd32(p + 12) == WAN && rd32(p + 16) == SITE);
    uint16_t id = rd16(p + 24);
    CHECK(id >= NAT_PORT_LO && id < NAT_PORT_LO + NAT_PORT_N);
    uint8_t rt[16] = {0, 0, 0, 0, (uint8_t)(id >> 8), (uint8_t)id, 0, 1, 'p', 'i', 'n', 'g'};
    l = ip(r, 1, SITE, WAN, rt, 12);
    CHECK(nat_in(&n, r, l, 1100) == NAT_SEND && sums_ok(r));
    CHECK(rd32(r + 12) == SITE && rd32(r + 16) == RN_NAT_AMIGA && rd16(r + 24) == 0x1234);
    // the reply from somewhere else, or for an id never sent: lwIP's, untouched
    l = ip(r, 1, SITE + 1, WAN, rt, 12);
    CHECK(nat_in(&n, r, l, 1100) == NAT_NOT_OURS && rd32(r + 16) == WAN);
    // other ICMP out (an unreachable, say): dropped
    uint8_t u[8] = {3, 3, 0, 0, 0, 0, 0, 0};
    l = ip(p, 1, RN_NAT_AMIGA, SITE, u, 8);
    CHECK(nat_out(&n, p, l, 1000) == NAT_DROP);
}

static void test_ping_gateway(void) {
    setup();
    n.wan_ip = 0;   // (no Wi-Fi at all: the link still answers)
    uint8_t t[12] = {8, 0, 0, 0, 0, 7, 0, 3, 'h', 'i', '!', '!'}, p[64];
    size_t l = ip(p, 1, RN_NAT_AMIGA, RN_NAT_GW, t, 12);
    CHECK(nat_out(&n, p, l, 1) == NAT_REPLY && sums_ok(p));
    CHECK(p[20] == 0 && rd32(p + 12) == RN_NAT_GW && rd32(p + 16) == RN_NAT_AMIGA && rd16(p + 24) == 7 && !memcmp(p + 28, "hi!!", 4));
}

static void test_dns(void) {
    setup();
    uint8_t q[29] = {0x04, 0x00, 0, 53, 0, 29, 0, 0, 0xab, 0xcd, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 3, 'w', 'w', 'w', 0, 0, 1, 0, 1};
    uint8_t p[128], r[128];
    size_t l = ip(p, 17, RN_NAT_AMIGA, RN_NAT_GW, q, 29);
    CHECK(nat_out(&n, p, l, 5) == NAT_SEND && sums_ok(p));
    CHECK(rd32(p + 12) == WAN && rd32(p + 16) == DNS && rd16(p + 22) == 53);   // to the Wi-Fi's DNS server
    uint16_t x = rd16(p + 20);
    uint8_t a[33];
    memcpy(a, q, 29);
    wr16(a, 53); wr16(a + 2, x); wr16(a + 4, 33); a[10] = 0x81; a[11] = 0x80; memcpy(a + 29, "\x01\x02\x03\x04", 4);
    l = ip(r, 17, DNS, WAN, a, 33);
    CHECK(nat_in(&n, r, l, 6) == NAT_SEND && sums_ok(r));
    CHECK(rd32(r + 12) == RN_NAT_GW && rd16(r + 20) == 53 && rd32(r + 16) == RN_NAT_AMIGA && rd16(r + 22) == 0x0400);
    // UDP with no checksum (0) keeps none
    l = ip(p, 17, RN_NAT_AMIGA, SITE, q, 29);
    wr16(p + 26, 0);
    CHECK(nat_out(&n, p, l, 7) == NAT_SEND && rd16(p + 26) == 0 && nat_cksum(p, 20, 0) == 0);
    // no DNS server known: dropped; other ports of the gateway, broadcast: dropped
    n.dns_ip = 0;
    l = ip(p, 17, RN_NAT_AMIGA, RN_NAT_GW, q, 29);
    CHECK(nat_out(&n, p, l, 8) == NAT_DROP);
    wr16(q + 2, 80);
    l = ip(p, 17, RN_NAT_AMIGA, RN_NAT_GW, q, 29);
    CHECK(nat_out(&n, p, l, 8) == NAT_LOCAL && rd32(p + 16) == RN_NAT_GW && n.local == 1);   // the board's own stack's
    l = ip(p, 17, RN_NAT_AMIGA, 0xFFFFFFFFu, q, 29);
    CHECK(nat_out(&n, p, l, 8) == NAT_DROP);
}

static void tcp(uint8_t *t, uint16_t sp, uint16_t dp, uint32_t seq, uint32_t ack, uint8_t flags, const char *data, int mss) {
    size_t off = mss ? 24 : 20;
    memset(t, 0, off);
    wr16(t, sp); wr16(t + 2, dp); wr32(t + 4, seq); wr32(t + 8, ack);
    t[12] = (uint8_t)(off / 4 << 4); t[13] = flags; wr16(t + 14, 8192);
    if (mss) { t[20] = 2; t[21] = 4; wr16(t + 22, (uint16_t)mss); }
    if (data) memcpy(t + off, data, strlen(data));
}

static void test_tcp(void) {
    setup();
    uint8_t t[64], p[128], r[128];
    // SYN, MSS 1460: clamped to 536
    tcp(t, 1025, 80, 100, 0, 0x02, NULL, 1460);
    size_t l = ip(p, 6, RN_NAT_AMIGA, SITE, t, 24);
    CHECK(nat_out(&n, p, l, 10) == NAT_SEND && sums_ok(p));
    CHECK(rd16(p + 42) == NAT_MSS && n.mss_clamped == 1 && rd32(p + 12) == WAN && rd16(p + 22) == 80);
    uint16_t x = rd16(p + 20);
    // SYN-ACK in
    tcp(t, 80, x, 5000, 101, 0x12, NULL, 1460);
    l = ip(r, 6, SITE, WAN, t, 24);
    CHECK(nat_in(&n, r, l, 11) == NAT_SEND && sums_ok(r) && rd16(r + 22) == 1025 && rd32(r + 16) == RN_NAT_AMIGA);
    // ACK + data out, the same mapping
    tcp(t, 1025, 80, 101, 5001, 0x18, "GET / HTTP/1.0\r\n\r\n", 0);
    l = ip(p, 6, RN_NAT_AMIGA, SITE, t, 20 + 18);
    CHECK(nat_out(&n, p, l, 12) == NAT_SEND && sums_ok(p) && rd16(p + 20) == x && !memcmp(p + 40, "GET / ", 6));
    // data in
    tcp(t, 80, x, 5001, 119, 0x18, "HTTP/1.0 200 OK\r\n", 0);
    l = ip(r, 6, SITE, WAN, t, 20 + 17);
    CHECK(nat_in(&n, r, l, 13) == NAT_SEND && sums_ok(r) && !memcmp(r + 40, "HTTP/1.0 200", 12));
    // a segment from another port of the site, or to a port outside the range: lwIP's
    tcp(t, 81, x, 1, 1, 0x10, NULL, 0);
    l = ip(r, 6, SITE, WAN, t, 20);
    CHECK(nat_in(&n, r, l, 14) == NAT_NOT_OURS);
    tcp(t, 443, 0xC123, 1, 1, 0x10, NULL, 0);
    l = ip(r, 6, SITE, WAN, t, 20);
    CHECK(nat_in(&n, r, l, 14) == NAT_NOT_OURS && rd16(r + 22) == 0xC123);
    // FIN: the mapping goes NAT_FIN_MS later
    tcp(t, 1025, 80, 119, 5018, 0x11, NULL, 0);
    l = ip(p, 6, RN_NAT_AMIGA, SITE, t, 20);
    CHECK(nat_out(&n, p, l, 20) == NAT_SEND);
    CHECK(nat_live(&n, 20 + NAT_FIN_MS - 1) == 1 && nat_live(&n, 20 + NAT_FIN_MS + 1) == 0);
    tcp(t, 80, x, 5018, 120, 0x10, NULL, 0);
    l = ip(r, 6, SITE, WAN, t, 20);
    CHECK(nat_in(&n, r, l, 20 + NAT_FIN_MS + 1) == NAT_NOT_OURS);
}

static void test_bad_and_full(void) {
    setup();
    uint8_t t[64], p[128];
    tcp(t, 1025, 80, 1, 0, 0x02, NULL, 0);
    size_t l = ip(p, 6, RN_NAT_AMIGA, SITE, t, 20);
    wr16(p + 6, 0x2000);   // MF: a fragment
    CHECK(nat_out(&n, p, l, 1) == NAT_DROP);
    l = ip(p, 6, 0x0A2A0003u, SITE, t, 20);   // not from the Amiga
    CHECK(nat_out(&n, p, l, 1) == NAT_DROP);
    l = ip(p, 6, RN_NAT_AMIGA, SITE, t, 20);
    p[10] ^= 1;   // a bad header checksum
    CHECK(nat_out(&n, p, l, 1) == NAT_DROP);
    CHECK(nat_out(&n, p, 19, 1) == NAT_DROP);   // too short
    // the table full: the oldest goes, every mapping distinct
    for (int i = 0; i < NAT_ENTRIES + 10; i++) {
        tcp(t, (uint16_t)(2000 + i), 80, 1, 0, 0x02, NULL, 0);
        l = ip(p, 6, RN_NAT_AMIGA, SITE, t, 20);
        CHECK(nat_out(&n, p, l, (uint32_t)(100 + i)) == NAT_SEND);
    }
    CHECK(n.full == 10 && nat_live(&n, 300) == NAT_ENTRIES);
    // UDP mappings time out after NAT_UDP_MS
    setup();
    uint8_t u[12] = {0x10, 0x00, 0, 123, 0, 12, 0, 0, 1, 2, 3, 4};
    l = ip(p, 17, RN_NAT_AMIGA, SITE, u, 12);
    CHECK(nat_out(&n, p, l, 0) == NAT_SEND && nat_live(&n, NAT_UDP_MS - 1) == 1 && nat_live(&n, NAT_UDP_MS) == 0);
    // no Wi-Fi address: dropped (only the gateway's ping is answered)
    n.wan_ip = 0;
    l = ip(p, 17, RN_NAT_AMIGA, SITE, u, 12);
    CHECK(nat_out(&n, p, l, 0) == NAT_DROP);
}

static void test_local(void) {
    // TCP to the gateway (the board's own stack: Transfer's connection, phase 4 / webadf#9): NAT_LOCAL, untouched,
    // with or without a Wi-Fi address
    setup();
    n.wan_ip = 0;
    uint8_t t[64], p[128], before[128];
    tcp(t, 1025, 5000, 1, 0, 0x02, NULL, 0);
    size_t l = ip(p, 6, RN_NAT_AMIGA, RN_NAT_GW, t, 20);
    memcpy(before, p, l);
    CHECK(nat_out(&n, p, l, 1) == NAT_LOCAL && !memcmp(p, before, l) && n.local == 1 && nat_live(&n, 1) == 0);
}

static void test_adjust(void) {
    // RFC 1624's own example: HC = 0xDD2F, m = 0x5555 -> m' = 0x3285: HC' = 0x0000
    CHECK(nat_cksum_adjust(0xDD2F, 0x5555, 0x3285) == 0x0000);
}

// nat_owns (the combined board's PaulaNET sort asks it, review 2026-12-02 MEDIUM 3): exactly what nat_in would take.
static void test_owns(void) {
    setup();
    uint8_t t[16] = {8, 0, 0, 0, 0x12, 0x34, 0, 1, 'p', 'i', 'n', 'g'}, p[64];
    size_t l = ip(p, 1, RN_NAT_AMIGA, SITE, t, 12);
    CHECK(nat_out(&n, p, l, 1000) == NAT_SEND);
    uint16_t id = rd16(p + 24);
    CHECK(nat_owns(&n, 1, id, SITE, 0, 1100));
    CHECK(nat_owns(&n, 1, id, SITE, 999, 1100));          // (ICMP: no port)
    CHECK(!nat_owns(&n, 1, id, SITE + 1, 0, 1100));       // from elsewhere
    CHECK(!nat_owns(&n, 1, (uint16_t)(id + 1), SITE, 0, 1100));
    CHECK(!nat_owns(&n, 1, id, SITE, 0, 1000 + NAT_UDP_MS + 1));   // timed out
    // UDP: a query out, its answer's tuple owned; the same port from another remote port is not
    uint8_t u[12] = {0x04, 0x00, 0x00, 0x35, 0, 12, 0, 0, 'q', 'u', 'e', 'r'};
    l = ip(p, 17, RN_NAT_AMIGA, SITE, u, 12);
    CHECK(nat_out(&n, p, l, 2000) == NAT_SEND);
    uint16_t x = rd16(p + 20);
    CHECK(nat_owns(&n, 17, x, SITE, 53, 2100));
    CHECK(!nat_owns(&n, 17, x, SITE, 54, 2100));
    CHECK(!nat_owns(&n, 6, x, SITE, 53, 2100));            // another protocol
    CHECK(!nat_owns(&n, 17, 0xC000, SITE, 53, 2100));      // lwIP's own range: never
    // and nothing changed: nat_in still translates the answer
    uint8_t a[12] = {0x00, 0x35, (uint8_t)(x >> 8), (uint8_t)x, 0, 12, 0, 0, 'a', 'n', 's', 'w'};
    l = ip(p, 17, SITE, WAN, a, 12);
    CHECK(nat_in(&n, p, l, 2200) == NAT_SEND && rd32(p + 16) == RN_NAT_AMIGA);
    // no Wi-Fi address: nothing is the NAT's
    n.wan_ip = 0;
    CHECK(!nat_owns(&n, 17, x, SITE, 53, 2300));
}

int main(void) {
    test_adjust();
    test_owns();
    test_icmp();
    test_ping_gateway();
    test_dns();
    test_tcp();
    test_bad_and_full();
    test_local();
    printf("%s (%d failures)\n", failures ? "FAILED" : "ok", failures);
    return failures != 0;
}
