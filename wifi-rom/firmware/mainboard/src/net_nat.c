// romnet phase 4's NAPT: see net_nat.h.
#include "net_nat.h"

#include <string.h>

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

uint16_t nat_cksum(const uint8_t *b, size_t len, uint32_t s) {
    for (size_t i = 0; i + 1 < len; i += 2) s += rd16(b + i);
    if (len & 1) s += (uint32_t)b[len - 1] << 8;
    while (s >> 16) s = (s & 0xffff) + (s >> 16);
    return (uint16_t)~s;
}

// RFC 1624 eqn. 3: HC' = ~(~HC + ~m + m')
uint16_t nat_cksum_adjust(uint16_t sum, uint16_t old, uint16_t neu) {
    uint32_t s = (uint16_t)~sum + (uint32_t)(uint16_t)~old + neu;
    while (s >> 16) s = (s & 0xffff) + (s >> 16);
    return (uint16_t)~s;
}

// A 16-bit field at f changes to v: the checksum at c follows (c may be NULL; a UDP checksum of 0 means none, and a
// computed 0 is sent as 0xffff).
static void set16(uint8_t *f, uint16_t v, uint8_t *c, bool udp) {
    uint16_t old = rd16(f);
    wr16(f, v);
    if (!c || (udp && rd16(c) == 0)) return;
    uint16_t s = nat_cksum_adjust(rd16(c), old, v);
    wr16(c, udp && s == 0 ? 0xffff : s);
}
// A 32-bit address at f changes to v: the IP header's checksum at ipc and the transport's at tc (pseudo-header).
static void set32(uint8_t *f, uint32_t v, uint8_t *ipc, uint8_t *tc, bool udp) {
    uint8_t n[4] = {(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v};
    for (int h = 0; h < 4; h += 2) {
        uint16_t old = rd16(f + h), neu = rd16(n + h);
        wr16(f + h, neu);
        if (ipc) wr16(ipc, nat_cksum_adjust(rd16(ipc), old, neu));
        if (tc && !(udp && rd16(tc) == 0)) {
            uint16_t s = nat_cksum_adjust(rd16(tc), old, neu);
            wr16(tc, udp && s == 0 ? 0xffff : s);
        }
    }
}

void nat_init(nat_t *n) { memset(n, 0, sizeof *n); }

static bool live(const nat_entry_t *e, uint32_t now) {
    if (!e->proto) return false;
    uint32_t ttl = e->proto == 6 ? (e->closing ? NAT_FIN_MS : NAT_TCP_MS) : NAT_UDP_MS;
    return now - e->last_ms < ttl;
}

int nat_live(const nat_t *n, uint32_t now) {
    int k = 0;
    for (int i = 0; i < NAT_ENTRIES; i++) k += live(&n->e[i], now);
    return k;
}

// The header's fields: false for anything not translated. *hl: the IP header's length; *tl: the transport's.
static bool parse(const uint8_t *p, size_t len, size_t *hl, size_t *tl) {
    if (len < 20 || p[0] >> 4 != 4) return false;
    *hl = (size_t)(p[0] & 15) * 4;
    size_t tot = rd16(p + 2);
    if (*hl < 20 || tot < *hl || tot > len) return false;
    if (rd16(p + 6) & 0x3fff) return false;   // a fragment (MF or an offset)
    *tl = tot - *hl;
    uint8_t pr = p[9];
    if (pr == 6) return *tl >= 20;
    if (pr == 17) return *tl >= 8;
    if (pr == 1) return *tl >= 8;
    return false;
}

static nat_entry_t *find_out(nat_t *n, uint8_t pr, uint16_t aport, uint32_t oip, uint16_t oport, uint32_t now) {
    for (int i = 0; i < NAT_ENTRIES; i++) {
        nat_entry_t *e = &n->e[i];
        if (e->proto == pr && e->aport == aport && e->oip == oip && e->oport == oport && live(e, now)) return e;
    }
    return NULL;
}

static bool port_used(const nat_t *n, uint8_t pr, uint16_t x, uint32_t now) {
    for (int i = 0; i < NAT_ENTRIES; i++)
        if (n->e[i].proto == pr && n->e[i].xport == x && live(&n->e[i], now)) return true;
    return false;
}

static nat_entry_t *add(nat_t *n, uint8_t pr, uint32_t now) {
    nat_entry_t *slot = NULL, *old = NULL;
    for (int i = 0; i < NAT_ENTRIES && !slot; i++) {
        nat_entry_t *e = &n->e[i];
        if (!live(e, now)) slot = e;
        else if (!old || now - e->last_ms > now - old->last_ms) old = e;
    }
    if (!slot) { n->full++; slot = old; }   // full: the oldest goes
    uint16_t x = 0;
    for (uint32_t t = 0; t < NAT_PORT_N; t++) {
        x = (uint16_t)(NAT_PORT_LO + n->next++ % NAT_PORT_N);
        if (!port_used(n, pr, x, now)) break;
    }
    memset(slot, 0, sizeof *slot);
    slot->proto = pr;
    slot->xport = x;
    return slot;
}

// TCP: the MSS option of a SYN, clamped.
static void clamp_mss(nat_t *n, uint8_t *t, size_t tl) {
    if (!(t[13] & 0x02)) return;
    size_t off = (size_t)(t[12] >> 4) * 4;
    if (off > tl) return;
    for (size_t i = 20; i + 1 < off;) {
        uint8_t k = t[i];
        if (k == 0) break;
        if (k == 1) { i++; continue; }
        uint8_t l = t[i + 1];
        if (l < 2 || i + l > off) break;
        if (k == 2 && l == 4 && rd16(t + i + 2) > NAT_MSS) { set16(t + i + 2, NAT_MSS, t + 16, false); n->mss_clamped++; }
        i += l;
    }
}

int nat_out(nat_t *n, uint8_t *p, size_t len, uint32_t now) {
    size_t hl, tl;
    if (!parse(p, len, &hl, &tl) || rd32(p + 12) != RN_NAT_AMIGA || nat_cksum(p, hl, 0) != 0) { n->drops++; return NAT_DROP; }
    uint8_t pr = p[9], *t = p + hl;
    uint32_t dst = rd32(p + 16);
    if (pr == 1) {
        if (t[0] != 8) { n->drops++; return NAT_DROP; }   // only echo requests out
        if (dst == RN_NAT_GW) {   // the gateway's own: answered here
            p[16] = p[12]; p[17] = p[13]; p[18] = p[14]; p[19] = p[15];   // (swap: the checksum stays right)
            p[12] = (uint8_t)(RN_NAT_GW >> 24); p[13] = (uint8_t)(RN_NAT_GW >> 16); p[14] = (uint8_t)(RN_NAT_GW >> 8); p[15] = (uint8_t)RN_NAT_GW;
            set16(t, 0x0000, t + 2, false);   // type 8 -> 0, code 0
            n->replies++;
            return NAT_REPLY;
        }
    }
    if (dst == RN_NAT_GW && !(pr == 17 && rd16(t + 2) == 53)) { n->local++; return NAT_LOCAL; }   // the board's own stack
    if (!n->wan_ip) { n->drops++; return NAT_DROP; }   // no Wi-Fi address yet
    bool udp = pr == 17;
    uint8_t *tc = pr == 6 ? t + 16 : udp ? t + 6 : t + 2;
    uint16_t aport = pr == 1 ? rd16(t + 4) : rd16(t);
    uint16_t oport = pr == 1 ? 0 : rd16(t + 2);
    uint32_t rip = dst;
    uint16_t rport = oport;
    if (udp && dst == RN_NAT_GW && oport == 53) {   // DNS: to the Wi-Fi's server
        if (!n->dns_ip) { n->drops++; return NAT_DROP; }
        rip = n->dns_ip;
    } else if ((dst >> 24) == 127 || dst >= 0xE0000000u) {
        n->drops++;   // loopback, multicast and broadcast: not forwarded
        return NAT_DROP;
    }
    nat_entry_t *e = find_out(n, pr, aport, dst, oport, now);
    if (!e) {
        e = add(n, pr, now);
        e->aport = aport;
        e->oip = dst;
        e->oport = oport;
        e->rip = rip;
        e->rport = rport;
    }
    e->last_ms = now;
    if (pr == 6) {
        if (t[13] & 0x05) e->closing = 1;   // FIN or RST
        clamp_mss(n, t, tl);
    }
    set32(p + 12, n->wan_ip, p + 10, pr == 1 ? NULL : tc, udp);
    if (rip != dst) set32(p + 16, rip, p + 10, tc, udp);
    if (pr == 1) set16(t + 4, e->xport, tc, false);
    else set16(t, e->xport, tc, udp);
    n->out++;
    return NAT_SEND;
}

// The live mapping an answer from rip:rport to outside port x (ICMP: id x, rport 0) belongs to, or NULL.
static nat_entry_t *find(const nat_t *n, uint8_t pr, uint16_t x, uint32_t rip, uint16_t rport, uint32_t now) {
    if ((uint16_t)(x - NAT_PORT_LO) >= NAT_PORT_N) return NULL;
    for (int i = 0; i < NAT_ENTRIES; i++) {
        const nat_entry_t *c = &n->e[i];
        if (c->proto == pr && c->xport == x && c->rip == rip && c->rport == rport && live(c, now))
            return (nat_entry_t *)c;
    }
    return NULL;
}

bool nat_owns(const nat_t *n, uint8_t pr, uint16_t x, uint32_t rip, uint16_t rport, uint32_t now) {
    return n->wan_ip && (pr == 6 || pr == 17 || pr == 1) && find(n, pr, x, rip, pr == 1 ? 0 : rport, now) != NULL;
}

int nat_in(nat_t *n, uint8_t *p, size_t len, uint32_t now) {
    size_t hl, tl;
    if (!n->wan_ip || len < 20 || p[0] >> 4 != 4 || rd32(p + 16) != n->wan_ip) return NAT_NOT_OURS;
    uint8_t pr = p[9];
    if (pr != 6 && pr != 17 && pr != 1) return NAT_NOT_OURS;
    if (!parse(p, len, &hl, &tl)) return NAT_NOT_OURS;   // (a fragment, a bad header: lwIP's to judge)
    uint8_t *t = p + hl;
    if (pr == 1 && t[0] != 0) return NAT_NOT_OURS;   // only echo replies in
    uint16_t x = pr == 1 ? rd16(t + 4) : rd16(t + 2);
    if (x - NAT_PORT_LO >= NAT_PORT_N) return NAT_NOT_OURS;
    uint32_t src = rd32(p + 12);
    uint16_t sport = pr == 1 ? 0 : rd16(t);
    nat_entry_t *e = find(n, pr, x, src, sport, now);
    if (!e) { n->not_ours++; return NAT_NOT_OURS; }
    bool udp = pr == 17;
    uint8_t *tc = pr == 6 ? t + 16 : udp ? t + 6 : t + 2;
    e->last_ms = now;
    if (pr == 6 && (t[13] & 0x05)) e->closing = 1;
    set32(p + 16, RN_NAT_AMIGA, p + 10, pr == 1 ? NULL : tc, udp);
    if (e->oip != e->rip) set32(p + 12, e->oip, p + 10, tc, udp);   // DNS: back from the gateway
    if (pr == 1) set16(t + 4, e->aport, tc, false);
    else set16(t + 2, e->aport, tc, udp);
    n->in++;
    return NAT_SEND;
}
