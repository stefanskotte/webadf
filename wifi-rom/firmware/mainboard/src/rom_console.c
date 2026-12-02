// The USB-serial console for the adapters: lines starting "rom ". See rom_console.h.
#include "rom_console.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "adapter_link.h"
#include "crc32.h"
#include "fw_version.h"
#include "link_stream.h"
#include "net_echo.h"
#include "romnet_router.h"
#include "net_setting.h"
#include "menu_config.h"
#include "pico/time.h"

static const char *ROLE_NAMES[] = {"16-bit, whole images", "32-bit pair, high half", "32-bit pair, low half"};

static int port_of(const char **p) {
    // an optional "a" or "b" first; port A by default
    while (**p == ' ') (*p)++;
    if (((*p)[0] == 'a' || (*p)[0] == 'b' || (*p)[0] == 'A' || (*p)[0] == 'B') && ((*p)[1] == ' ' || (*p)[1] == 0)) {
        int port = ((*p)[0] | 0x20) == 'a' ? LINK_PORT_A : LINK_PORT_B;
        (*p)++;
        while (**p == ' ') (*p)++;
        return port;
    }
    return LINK_PORT_A;
}

static void while_spaces(const char **p) {
    while (**p == ' ') (*p)++;
}

static bool number(const char **p, int *v) {
    while (**p == ' ') (*p)++;
    char *end;
    long n = strtol(*p, &end, 10);
    if (end == *p) return false;
    *p = end;
    *v = (int)n;
    return true;
}

static void report(int port, link_status_t s) {
    printf("rom %c: %s\n", 'A' + port, link_status_str(s));
}

static void cmd_status(int port) {
    link_hello_t h;
    link_status_t s = link_hello(port, &h);
    if (s) { report(port, s); return; }
    char ver[FW_VERSION_MAX];
    printf("rom %c: %s (version %s, link protocol %u)\n", 'A' + port, h.fw,
           fw_adapter_version(h.fw, ver, sizeof ver) ? ver : "unknown", h.proto);
    printf("rom %c: role %s; %u image(s); serving %d (crc32 %08lx); selected %d\n", 'A' + port,
           h.role < 3 ? ROLE_NAMES[h.role] : "?", h.count, h.current, (unsigned long)h.serving_crc, h.selected);
    printf("rom %c: bus %lu reads, %lu late; %lu switches; %lu KB free\n", 'A' + port, (unsigned long)h.reads,
           (unsigned long)h.late, (unsigned long)h.switches, (unsigned long)(h.free / 1024));
    if (h.want_size)   // proto 4: the boot menu is fetching a ROM: library image (net_main.c answers it)
        printf("rom %c: the boot menu wants %08lx (%lu KB) over Wi-Fi\n", 'A' + port, (unsigned long)h.want_crc,
               (unsigned long)(h.want_size / 1024));
    if (h.want_page)   // proto 5: the menu's ROM: folder wants a page of the library (net_main.c answers it)
        printf("rom %c: the boot menu's ROM: folder wants entries from %lu (up to %u)\n", 'A' + port,
               (unsigned long)h.want_offset, h.want_limit);
}

static void cmd_list(int port) {
    static link_list_t l;
    link_status_t s = link_list(port, &l);
    if (s) { report(port, s); return; }
    for (int i = 0; i < l.count; i++) {
        const link_image_t *m = &l.img[i];
        printf("rom %c: %c%c %2d  %4lu KB  crc32 %08lx  ", 'A' + port, i == l.selected ? '*' : ' ',
               i == l.current ? '>' : ' ', i, (unsigned long)(m->size / 1024), (unsigned long)m->crc32);
        if (m->kick) printf("Kickstart %u.%u", m->ver, m->rev);
        else printf("ROM image");
        printf("%s\n", m->servable ? "" : "  [wrong size for this role]");
    }
    printf("rom %c: (* = selected for the next reset, > = being served now)\n", 'A' + port);
}

static void cmd_log(int port) {
    static char buf[620];
    size_t n;
    link_status_t s = link_log(port, buf, sizeof buf, &n);
    if (s) { report(port, s); return; }
    // the adapter's own lines, prefixed so they can't be mistaken for this board's
    char *line = buf;
    while (*line) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        if (*line) printf("rom %c| %s\n", 'A' + port, line);
        if (!nl) break;
        line = nl + 1;
    }
}

// rom netspike: romnet's transport spike (RESTART 0xfb), then the adapter's log until its "netspike  done" line: the
// rates both ways and the errors. The adapter answers the LOG between the measured phases (not during them: they
// take well under 2 s), so each call may wait a little.
#define NETSPIKE_KB_DEF   64
#define NETSPIKE_POLLS    60    // log calls, NETSPIKE_POLL_MS apart: 15 s at most
#define NETSPIKE_POLL_MS  250
static const char NETSPIKE_USAGE[] = "rom [a|b] netspike [kb]   (kb 1..512, default 64)";

static void cmd_netspike(int port, const char *p) {
    int kb = NETSPIKE_KB_DEF;
    while_spaces(&p);
    if (*p) {
        bool ok = number(&p, &kb) && kb >= 1 && kb <= LINK_NETSPIKE_KB_MAX;
        while_spaces(&p);
        if (!ok || *p) { printf("usage: %s\n", NETSPIKE_USAGE); return; }
    }
    // The log comes a piece at a time (a LOG answer is ~600 bytes), so a line may be split between two: whole lines
    // only, the rest kept for the next piece.
    static char acc[1300];
    size_t have = 0, n;
    for (int t = 0; t < 8 && !link_log(port, acc, sizeof acc, &n) && n; t++) {}   // an earlier run's lines: read away
    link_status_t s = link_netspike(port, kb);
    if (s) { report(port, s); return; }
    printf("rom %c: netspike: %d KB each way, the Amiga restarts afterwards\n", 'A' + port, kb);
    for (int t = 0; t < NETSPIKE_POLLS; t++) {
        sleep_ms(NETSPIKE_POLL_MS);
        if (link_log(port, acc + have, sizeof acc - have, &n)) continue;
        have += n;
        acc[have] = 0;
        bool done = false;
        char *line = acc, *nl;
        while ((nl = strchr(line, '\n'))) {
            *nl = 0;
            if (!strncmp(line, "netspike", 8) || strstr(line, "trap:")) printf("rom %c| %s\n", 'A' + port, line);
            done |= !strncmp(line, "netspike  done", 14);
            line = nl + 1;
        }
        have = strlen(line);
        if (have > sizeof acc / 2) have = 0;   // (no newline in half the buffer: not a log line worth keeping)
        memmove(acc, line, have + 1);
        if (done) return;
    }
    printf("rom %c: netspike: no result in %d s (see rom log)\n", 'A' + port, NETSPIKE_POLLS * NETSPIKE_POLL_MS / 1000);
}

// rom linkspeed: the link's self-test (LINKTEST, proto 8: no Amiga involved): kb KB to the adapter's sink in 1 KB
// frames, then kb KB from its source in 580-byte frames, at SCK mhz (default 4, the link's own: link_clock.h), timed;
// then back to the port's own clock.
#define LINKSPEED_KB_DEF  256
#define LINKSPEED_MHZ_DEF 4
static const char LINKSPEED_USAGE[] = "rom [a|b] linkspeed [kb] [mhz]   (kb 1..4096, default 256; mhz 1..16, default 4)";

static link_status_t console_xfer(void *ctx, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got) {
    return link_call_ms(*(int *)ctx, req, n, out, max, got, 200);   // (a frame takes a millisecond: a lost one, 200)
}

static void linkspeed_line(int port, const char *what, link_status_t s, const ls_stats_t *st, uint64_t us) {
    uint32_t kbs = us ? (uint32_t)((uint64_t)st->bytes * 1000000u / 1024u / us) : 0;
    printf("rom %c: linkspeed %s: %s, %lu bytes in %lu frames, %lu ms, %lu KB/s; %lu sent, %lu lost, %lu crc, %lu gaps, %lu dups\n",
           'A' + port, what, s ? link_status_str(s) : "ok", (unsigned long)st->bytes, (unsigned long)st->frames,
           (unsigned long)(us / 1000), (unsigned long)kbs, (unsigned long)st->sent, (unsigned long)st->lost,
           (unsigned long)st->crc, (unsigned long)st->gaps, (unsigned long)st->dups);
}

static void cmd_linkspeed(int port, const char *p) {
    int kb = LINKSPEED_KB_DEF, mhz = LINKSPEED_MHZ_DEF;
    while_spaces(&p);
    bool ok = true;
    if (*p) ok = number(&p, &kb) && kb >= 1 && kb <= 4096;
    while_spaces(&p);
    if (ok && *p) ok = number(&p, &mhz) && mhz >= 1 && mhz <= (int)(LINK_SCK_FAST_MAX / 1000000u);
    while_spaces(&p);
    if (!ok || *p) { printf("usage: %s\n", LINKSPEED_USAGE); return; }
    link_hello_t h;
    link_status_t s = link_hello(port, &h);
    if (s) { report(port, s); return; }
    if (h.proto < LINK_PROTO_STREAM) {
        printf("rom %c: linkspeed: the adapter's firmware has no LINKTEST (link protocol %u, needs %u)\n", 'A' + port,
               h.proto, LINK_PROTO_STREAM);
        return;
    }
    uint32_t hz = link_set_sck(port, (uint32_t)mhz * 1000000u);
    printf("rom %c: linkspeed: %d KB each way at SCK %lu kHz\n", 'A' + port, kb, (unsigned long)(hz / 1000));
    ls_stats_t st;
    uint64_t t0 = time_us_64();
    s = ls_sink(console_xfer, &port, (uint32_t)kb * 1024u, LT_SINK_MAX, &st);
    linkspeed_line(port, "to the adapter", s, &st, time_us_64() - t0);
    t0 = time_us_64();
    s = ls_source(console_xfer, &port, (uint32_t)kb * 1024u, LT_SOURCE_MAX, &st);
    linkspeed_line(port, "from the adapter", s, &st, time_us_64() - t0);
    link_set_sck(port, 0);   // back to the port's own clock (link_clock.h)
}

// rom netecho: romnet phase 3's echo endpoint (net_echo.h), pumped from the console's loop (rom_console_idle).
static net_echo_t s_echo;
#define NETECHO_POLL_MS 200   // a POLL with a DOWN frame waits for the Amiga to take it: a few ms

static void cmd_xfer(int port);
static uint32_t s_poll_us_sum, s_poll_us_max, s_poll_n, s_poll_t0;
static void cmd_netecho(int port, const char *p) {
    while_spaces(&p);
    if (!strcmp(p, "on")) {
        link_hello_t h;
        link_status_t s = link_hello(port, &h);
        if (s) { report(port, s); return; }
        if (h.proto < LINK_PROTO_NET) {
            printf("rom %c: netecho: the adapter's firmware has no NET (link protocol %u, needs %u)\n", 'A' + port, h.proto,
                   LINK_PROTO_NET);
            return;
        }
        romnet_router_set(false);
        net_echo_reset(&s_echo, port);
        s_echo.on = true;
        printf("rom %c: netecho on: every frame the Amiga sends comes back\n", 'A' + port);
    } else if (!strcmp(p, "off")) {
        s_echo.on = false;
        printf("rom %c: netecho off\n", 'A' + port);
    } else if (!strcmp(p, "stats") || !*p) {
        printf("rom %c: netecho %s: %lu polls, %lu frames echoed (%lu delivered), %lu again, %lu bad CRC, %lu refused, "
               "%lu dropped, %lu link errors\n", 'A' + port, s_echo.on ? "on" : "off", (unsigned long)s_echo.polls,
               (unsigned long)s_echo.ups, (unsigned long)s_echo.downs, (unsigned long)s_echo.dups,
               (unsigned long)s_echo.upbad, (unsigned long)s_echo.refused, (unsigned long)s_echo.dropped,
               (unsigned long)s_echo.errors);
        uint8_t q[2] = {RN_LINK_CMD, RN_LINK_STATS}, a[160];   // (82 bytes from romnet phase 5)
        size_t got;
        link_status_t s = link_call_ms(port, q, 2, a, sizeof a, &got, NETECHO_POLL_MS);
        if (s || got < 30) { printf("rom %c: adapter: %s\n", 'A' + port, s ? link_status_str(s) : "short answer"); return; }
        uint32_t v[7];
        for (int i = 0; i < 7; i++) v[i] = a[4 * i] | a[4 * i + 1] << 8 | a[4 * i + 2] << 16 | (uint32_t)a[4 * i + 3] << 24;
        uint32_t drop = got >= 34 ? a[30] | a[31] << 8 | a[32] << 16 | (uint32_t)a[33] << 24 : 0;
        printf("rom %c: adapter: %lu knocks, %lu sessions, %lu up (%lu bad, %lu dropped), %lu down (%lu bad), %lu stray "
               "reads; session %s\n", 'A' + port, (unsigned long)v[0], (unsigned long)v[1], (unsigned long)v[2],
               (unsigned long)v[3], (unsigned long)drop, (unsigned long)v[4], (unsigned long)v[5], (unsigned long)v[6],
               a[28] ? "open" : "none");
    } else {
        printf("usage: rom [a|b] netecho on|off|stats\n");
    }
}

// rom net: romnet phase 4, the Amiga on IPv4 (10.42.0.2, gateway and DNS 10.42.0.1) through the router: the same pump
// as netecho's, the router behind it (romnet_router.h). Kept across restarts (net_setting.h): on again at boot, as soon
// as the adapter answers.
static bool drop_up(void *ctx, const uint8_t *d, size_t n) { (void)ctx; (void)d; (void)n; return true; }   // (taken: dropped)
static link_status_t echo_xfer(void *ctx, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got);
// The router on, for the adapter on port. An adapter BUSY with an UP kept for a POLL (before b76a82c7's fix, bench
// c71534f7: with the router off it is BUSY for good while the driver sends) is drained first: a NET POLL takes the UP
// (dropped here), then HELLO goes through. False: not now (said unless quiet).
static bool net_enable(int port, bool quiet) {
    link_hello_t h;
    link_status_t s = link_hello(port, &h);
    for (int k = 0; (s == LINK_E_BUSY || s == LINK_E_BUSY_MENU) && k < 3; k++) {   // (adapter_link.c drains too)
        net_echo_reset(&s_echo, port);
        s_echo.up_fn = drop_up;
        (void)net_echo_step(&s_echo, echo_xfer, &s_echo.port);
        s = link_hello(port, &h);
    }
    if (s) { if (!quiet) report(port, s); return false; }
    if (h.proto < LINK_PROTO_NET) {
        if (!quiet) printf("rom %c: net: the adapter's firmware has no NET (link protocol %u, needs %u)\n", 'A' + port, h.proto,
                           LINK_PROTO_NET);
        return false;
    }
    net_echo_reset(&s_echo, port);
    s_echo.up_fn = romnet_router_up;
    s_echo.down_fn = romnet_router_down;
    romnet_router_set(true);
    s_echo.on = true;
    printf("rom %c: net on%s: the Amiga is 10.42.0.2, its gateway and DNS 10.42.0.1, NAT onto this board's Wi-Fi\n", 'A' + port,
           quiet ? " (the saved setting)" : "");
    return true;
}
static void cmd_net(int port, const char *p) {
    while_spaces(&p);
    if (!strcmp(p, "on")) {
        if (net_enable(port, false)) net_setting_want(true, port);
    } else if (!strcmp(p, "off")) {
        s_echo.on = false;
        romnet_router_set(false);
        net_setting_want(false, port);
        printf("rom %c: net off (kept across restarts)\n", 'A' + port);
    } else if (!strcmp(p, "stats") || !*p) {
        romnet_router_stats_t st;
        romnet_router_stats(&st);
        printf("rom %c: net %s: link %lu up, %lu down (%lu dropped), %lu link errors\n", 'A' + port,
               romnet_router_on() ? "on" : "off", (unsigned long)s_echo.ups, (unsigned long)s_echo.downs,
               (unsigned long)s_echo.dropped, (unsigned long)s_echo.errors);
        printf("rom %c: nat: %lu out, %lu in, %lu gateway pings, %lu dropped, %lu not ours, %d live, %lu evicted, "
               "%lu MSS clamped; %lu sent, %lu queued, %lu ring full, %lu too big, %lu no pbuf\n", 'A' + port,
               (unsigned long)st.nat.out, (unsigned long)st.nat.in, (unsigned long)st.nat.replies, (unsigned long)st.nat.drops,
               (unsigned long)st.nat.not_ours, st.live, (unsigned long)st.nat.full, (unsigned long)st.nat.mss_clamped,
               (unsigned long)st.sent, (unsigned long)st.queued, (unsigned long)st.ring_drops, (unsigned long)st.too_big,
               (unsigned long)st.no_pbuf);
    } else {
        printf("usage: rom [a|b] net on|off|stats\n");
    }
}

void (*rom_console_xfer_print)(void);

// rom xfer stats: where a transfer's time goes (romnet spec phase 5; bench 2026-11-30, Transfer at 13 KB/s). The link
// (the pump's POLLs, DOWNs delivered and refused), the adapter's sessions (length, frames, the gaps between them, the
// refusals by why), then Transfer's side (rom_xfer.c: each file's split between HTTPS and the Amiga, TCP's state).
static void cmd_xfer(int port) {
    printf("rom %c: link: %lu polls, %lu up, %lu down delivered, %lu refused, %lu link errors\n", 'A' + port,
           (unsigned long)s_echo.polls, (unsigned long)s_echo.ups, (unsigned long)s_echo.downs, (unsigned long)s_echo.refused,
           (unsigned long)s_echo.errors);
    {   // the POLL rate and turnaround since the last stats
        uint32_t now = time_us_32(), span = now - s_poll_t0;
        printf("rom %c: link: %lu POLLs in the last %lu ms (%lu a second), %lu us each on average, %lu at most (a POLL with a "
               "DOWN waits for the Amiga to take it)\n", 'A' + port, (unsigned long)s_poll_n, (unsigned long)(span / 1000),
               (unsigned long)(span >= 1000000 ? s_poll_n / (span / 1000000) : s_poll_n),
               (unsigned long)(s_poll_n ? s_poll_us_sum / s_poll_n : 0), (unsigned long)s_poll_us_max);
        s_poll_t0 = now; s_poll_n = s_poll_us_sum = s_poll_us_max = 0;
    }
    // The whole answer (adapter link.c RN_LINK_STATS): 84 bytes of counters, the driver's INFO (RN_INFO_MAX words), its
    // count, then the two refusals ref_badsum and ref_aborted: 164 bytes. (It was read into 160: the answer clipped, the
    // last two never shown, and the read of them past the buffer only kept out by the length check: -Warray-bounds.)
#define STATS_ANSWER (84 + 2 * RN_INFO_MAX + 4 + 8)
    uint8_t q[2] = {RN_LINK_CMD, RN_LINK_STATS}, a[STATS_ANSWER];
    size_t got;
    link_status_t s = link_call_ms(port, q, 2, a, sizeof a, &got, NETECHO_POLL_MS);
    if (s || got < 34 + 48) {
        printf("rom %c: adapter: %s\n", 'A' + port, s ? link_status_str(s) : "no session figures (its firmware is older)");
    } else {
        uint32_t v[12];
        for (int i = 0; i < 12; i++) { const uint8_t *b = a + 34 + 4 * i; v[i] = b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }
        uint32_t n = a[4] | a[5] << 8 | a[6] << 16 | (uint32_t)a[7] << 24;   // sessions
        printf("rom %c: sessions: %lu, %lu us on average (longest %lu), %lu.%lu frames on average (most %lu)\n", 'A' + port,
               (unsigned long)n, (unsigned long)(n ? v[0] / n : 0), (unsigned long)v[1], (unsigned long)(n ? v[2] / n : 0),
               (unsigned long)(n ? v[2] * 10 / n % 10 : 0), (unsigned long)v[3]);
        printf("rom %c: gaps between sessions: %lu under 6 ms (follow-on turns), %lu under 25 (a VBL), %lu under 110, %lu more\n",
               'A' + port, (unsigned long)v[4], (unsigned long)v[5], (unsigned long)v[6], (unsigned long)v[7]);
        const size_t eo = 84 + 2 * RN_INFO_MAX + 4;   // (after the driver's INFO: the rest of the refusals)
        _Static_assert(84 + 2 * RN_INFO_MAX + 4 + 8 <= STATS_ANSWER, "the refusals after the INFO fit the buffer");
        const uint8_t *e = a + eo;
        const bool tail = got >= eo + 8;   // (an older adapter's answer ends before them)
        uint32_t badsum = tail ? (e[0] | e[1] << 8 | e[2] << 16 | (uint32_t)e[3] << 24) : 0;
        uint32_t aborted = tail ? (e[4] | e[5] << 8 | e[6] << 16 | (uint32_t)e[7] << 24) : 0;
        printf("rom %c: DOWNs refused: %lu no session, %lu another in, %lu late (held, no session came), %lu the link's CRC, "
               "%lu the Amiga's check, %lu read when its session ended without a LOCK\n", 'A' + port, (unsigned long)v[8],
               (unsigned long)v[9], (unsigned long)v[10], (unsigned long)v[11], (unsigned long)badsum, (unsigned long)aborted);
        // the driver's last INFO (romnet_proto.h RN_SAY_INFO): which romnet.device runs, and how it turns. Its word count,
        // then RN_INFO_MAX words; what an older driver didn't send reads as absent.
        if (got >= 82 + 2 + 2 * RN_INFO_MAX + 4) {
            unsigned dn = a[82];
            uint16_t w[RN_INFO_MAX];
            for (int i = 0; i < RN_INFO_MAX; i++) w[i] = (uint16_t)(a[84 + 2 * i] | a[85 + 2 * i] << 8);
            const uint8_t *b = a + 84 + 2 * RN_INFO_MAX;
            uint32_t infos = b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24;
            if (!infos) printf("rom %c: driver: no INFO yet (none running, or a romnet.device without INFO)\n", 'A' + port);
            else {
                printf("rom %c: driver: romnet.device %04x%04x (%lu INFOs, %u words); turns: %u on a VBL, %u follow-on (timer), %u "
                       "on a write, %u on a read waiting; %u cut by the budget with work left; busy -> idle %u times\n",
                       'A' + port, w[0], w[1], (unsigned long)infos, dn, w[2], w[3], w[4], w[5], w[6], w[7]);
                if (dn >= 16)
                    printf("rom %c: driver: follow-on timer %u sent, %u fired (one that completes during a VBL's turn is not "
                           "counted); its longest session %lu us: opening %lu, UPs %lu, DOWNs %lu, closing %lu; an UP frame "
                           "costs it %lu us, a DOWN piece %lu us; the knock's wait %s\n", 'A' + port, w[8], w[3],
                           64ul * w[10], 64ul * w[11], 64ul * w[12], 64ul * w[13], 64ul * w[14], 64ul * (w[15] & 0x7fff),
                           64ul * w[9], w[15] & 0x8000 ? "under Disable() (the adapter hasn't said it may be otherwise)" : "with interrupts on");
                if (dn >= 21) {
                    // 17-22 (driver 28 words): the last 16 turns that moved 1 KB or more, i.e. the copy, not the idle after
                    // it (bench 634a5cda: read after a copy, 97% idle and no CPU per KB: that window had moved nothing)
                    static uint32_t idle_most;   // loops a frame at their most (the board's own record: the baseline)
                    uint32_t per = w[20] ? ((uint32_t)w[19] << 4) / w[20] : 0;
                    uint32_t now = dn >= 28 && w[27] ? ((uint32_t)w[26] << 4) / w[27] : per;   // (this window's: idle now)
                    if (per > idle_most) idle_most = per;
                    if (now > idle_most) idle_most = now;
                    printf("rom %c: driver: %s: wake latency (signal to turn) %lu us on average, %lu us at most ever; the "
                           "68000 idle %lu loops a frame against %lu at the most seen: %lu%% idle\n", 'A' + port,
                           dn >= 28 ? "during its last transfer (its 16-turn windows that moved 1 KB or more, summed)" : "lately",
                           w[18] ? 64ul * w[17] / w[18] : 0ul, 64ul * w[16], (unsigned long)per, (unsigned long)idle_most,
                           (unsigned long)(idle_most ? 100ul * per / idle_most : 0));
                }
                if (dn >= 23 && w[22]) {   // interrupts-off time per KB moved (us), and what that is at PaulaNET's 47 KB/s
                    uint32_t us_kb = (uint32_t)w[21] * 1024u / w[22];   // (lines of 64 us over bytes / 64)
                    printf("rom %c: driver: sessions cost %lu us with interrupts off per KB moved (%lu%% of the 68000 at "
                           "47 KB/s)\n", 'A' + port, (unsigned long)us_kb, (unsigned long)(us_kb * 47u / 10000u));
                }
                if (dn >= 34 && w[22]) {   // the session's cost by step, the same window (romnet_proto.h INFO 28-33)
                    uint32_t kb64 = w[22];   // (bytes / 64)
#define USKB(l) ((unsigned long)((uint32_t)(l) * 1024u / kb64))   // (64 us lines a KB: lines x 64 x 1024 / (kb64 x 64))
                    uint32_t steps = (uint32_t)w[28] + w[29] + w[30];
                    printf("rom %c: driver: us a KB in that transfer: sessions %lu = reading the window %lu + DOWNPOLL and the "
                           "wait for a DOWN said coming %lu + placing partial frames %lu + the rest (opening, closing, UPs, "
                           "handshakes) %lu; the file channel's copies outside the sessions %lu; %u pieces (%lu bytes each), "
                           "%u sessions\n", 'A' + port, USKB(w[21]), USKB(w[28]), USKB(w[29]), USKB(w[30]),
                           w[21] > steps ? USKB(w[21] - steps) : 0ul, USKB(w[31]), w[32],
                           w[32] ? (unsigned long)((uint32_t)kb64 * 64u / w[32]) : 0ul, w[33]);
#undef USKB
                }
                if (dn >= 26)
                    printf("rom %c: driver: %u datagrams dropped (the stack refused them, had no reader, or fell behind: lost after the board was told they came), "
                           "%u writes failed (UPs lost), %u DOWN piece waits ran out\n", 'A' + port, w[23], w[24], w[25]);
            }
        }
    }
    link_hello_t h;
    if (link_hello(port, &h) == LINK_OK) printf("rom %c: adapter firmware %s\n", 'A' + port, h.fw);
    if (rom_console_xfer_print) rom_console_xfer_print();
}

// The POLLs' own time (calibrating the host model's main board, bench b76a82c7): each call's turnaround (a POLL with a
// DOWN waits for the Amiga to take it), summed and at most, since the last `rom xfer stats`.
static link_status_t echo_xfer(void *ctx, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got) {
    uint32_t t = time_us_32();
    link_status_t s = link_call_ms(*(const int *)ctx, req, n, out, max, got, NETECHO_POLL_MS);
    uint32_t d = time_us_32() - t;
    s_poll_us_sum += d;
    if (d > s_poll_us_max) s_poll_us_max = d;
    s_poll_n++;
    return s;
}

void rom_console_idle(void) {
    // Off from elsewhere (the web app's romnet switch, net_setting.h): the router stops here, as `rom net off` stops it.
    // Only the router's pump: `rom netecho` (no down_fn) is the bench's and stays.
    int net_port;
    if (s_echo.on && s_echo.down_fn == romnet_router_down && (!net_setting_on(&net_port) || net_port != s_echo.port)) {
        // (another port: off here, and on again on the new one below, from the next pass)
        s_echo.on = false;
        romnet_router_set(false);
        printf("rom %c: net off (the web app's setting)\n", 'A' + s_echo.port);
        return;
    }
    if (!s_echo.on) {   // the saved `rom net on`: on again as soon as the adapter answers (every 2 s until then)
        static uint32_t tried;
        int port;
        if (!net_setting_on(&port) || (tried && time_us_32() - tried < 2000000u)) return;
        tried = time_us_32() | 1u;
        if (!net_enable(port, true)) return;
    }
    net_echo_step(&s_echo, echo_xfer, &s_echo.port);
    // A session open: romnet.device runs on the Amiga (it opens one every 100 ms even idle). Transfer's engine takes
    // that as the Amiga's driver live (rom_xfer.c), so the board connects to Transfer within 15 s of its start: Transfer
    // can be asked to trust it without a file sent first (bench 2026-11-30).
    if (s_echo.down_fn && s_echo.open) romnet_router_driver_seen();
}

bool rom_console_busy(void) { return s_echo.on; }

void rom_console_net_diag(void *ctx, rom_diag_net_t *out) {
    (void)ctx;
    memset(out, 0, sizeof *out);
    out->known = true;
    out->on = s_echo.on && s_echo.down_fn == romnet_router_down;
    out->open = s_echo.open;
    out->port = s_echo.port;
    out->polls = s_echo.polls; out->ups = s_echo.ups; out->downs = s_echo.downs; out->dropped = s_echo.dropped;
    out->refused = s_echo.refused; out->errors = s_echo.errors;
    romnet_router_counts(&out->nat_out, &out->nat_in, &out->nat_drops, &out->live);
}

static const char ARRANGE_USAGE[] = "rom [a|b] arrange <i> <j> ... [--default <i>]";

// rom arrange: the menu order by list index (images not named follow in store order) and, with --default, the
// default; one ARRANGE. Indices are the list's as `rom list` shows them now.
static void cmd_arrange(int port, const char *p) {
    int idx[LINK_MAX_IMAGES], n = 0, def = -1;
    for (;;) {
        while (*p == ' ') p++;
        if (!*p) break;
        if (!strncmp(p, "--default", 9) && (p[9] == ' ' || p[9] == 0)) {
            p += 9;
            if (def >= 0 || !number(&p, &def) || def < 0) { printf("usage: %s\n", ARRANGE_USAGE); return; }
            continue;
        }
        int v;
        if (n == LINK_MAX_IMAGES || !number(&p, &v) || v < 0 || (*p && *p != ' ')) {
            printf("usage: %s\n", ARRANGE_USAGE);
            return;
        }
        idx[n++] = v;
    }
    if (n == 0 && def < 0) { printf("usage: %s\n", ARRANGE_USAGE); return; }
    static link_list_t l;
    link_status_t s = link_list(port, &l);
    if (s) { report(port, s); return; }
    link_ref_t order[LINK_MAX_IMAGES], d;
    for (int j = 0; j < n; j++) {
        if (idx[j] >= l.count) { printf("rom %c: no image %d\n", 'A' + port, idx[j]); return; }
        for (int k = 0; k < j; k++)
            if (idx[k] == idx[j]) { printf("rom %c: image %d named twice\n", 'A' + port, idx[j]); return; }
        order[j] = (link_ref_t){l.img[idx[j]].crc32, l.img[idx[j]].size};
    }
    if (def >= l.count) { printf("rom %c: no image %d\n", 'A' + port, def); return; }
    if (def >= 0) d = (link_ref_t){l.img[def].crc32, l.img[def].size};
    if ((s = link_arrange(port, order, n, def >= 0 ? &d : NULL))) { report(port, s); return; }
    printf("rom %c: menu order", 'A' + port);
    if (!n) printf(" as stored");
    for (int j = 0; j < n; j++) printf(" %d", idx[j]);
    if (def >= 0) printf(", default %d", def);
    printf(" (indices as listed before; `rom list` shows the new ones)\n");
}

// rom read: image n read back over the link, as a fetch does, and checked against its listed CRC.
static void cmd_read(int port, int n) {
    static link_list_t l;
    static uint8_t buf[LINK_READ_MAX];
    link_status_t s = link_list(port, &l);
    if (s) { report(port, s); return; }
    if (n < 0 || n >= l.count) { printf("rom %c: no image %d\n", 'A' + port, n); return; }
    link_ref_t r = {l.img[n].crc32, l.img[n].size};
    uint32_t crc = 0;
    for (uint32_t pos = 0; pos < r.size; pos += LINK_READ_MAX) {
        uint16_t k = (uint16_t)(r.size - pos < LINK_READ_MAX ? r.size - pos : LINK_READ_MAX);
        if ((s = link_read(port, r, pos, buf, k))) {
            printf("rom %c: image %d: read failed at %lu of %lu: %s\n", 'A' + port, n, (unsigned long)pos,
                   (unsigned long)r.size, link_status_str(s));
            return;
        }
        crc = crc32_update(crc, buf, k);
    }
    printf("rom %c: image %d: %lu KB (%lu bytes) read, crc32 %08lx %s the list's %08lx\n", 'A' + port, n,
           (unsigned long)(r.size / 1024), (unsigned long)r.size, (unsigned long)crc,
           crc == r.crc ? "matches" : "MISMATCH: not", (unsigned long)r.crc);
}

// rom menu-get: the boot menu's settings the adapter holds, read back and decoded.
static void cmd_menu_get(int port) {
    static uint8_t blob[LINK_MENU_BLOB_MAX];
    static menu_config_t m;
    uint16_t len;
    link_status_t s = link_menu_get(port, blob, sizeof blob, &len);
    if (s) { report(port, s); return; }
    if (!len) { printf("rom %c: no menu settings stored (the menu uses its defaults)\n", 'A' + port); return; }
    if (!menu_config_parse(blob, len, &m)) { printf("rom %c: the stored settings (%u bytes) don't parse\n", 'A' + port, len); return; }
    // The start-up trigger is a bit set (menu_config.h MENU_TRIGGER_*): each one held opens the menu.
    char trig[96] = "";
    static const char *const BIT[] = {"right mouse button", "Help", "left mouse button", "Del", "long reset"};
    for (int b = 0; b < 5; b++)
        if (m.trigger & (1u << b)) snprintf(trig + strlen(trig), sizeof trig - strlen(trig), "%s%s", trig[0] ? " or " : "", BIT[b]);
    printf("rom %c: menu settings (%u bytes): title \"%s\", countdown %s, start-up trigger %s, %d item(s)\n", 'A' + port,
           len, m.title[0] ? m.title : MENU_TITLE_DEF, m.countdown ? "on" : "off", trig[0] ? trig : "off", m.n);
    if (m.countdown) printf("rom %c: countdown %u s\n", 'A' + port, m.countdown);
    if (m.trigger & MENU_TRIGGER_LONG)
        printf("rom %c: long reset: Ctrl+Amiga+Amiga held at least %u.%u s\n", 'A' + port, m.hold / 10, m.hold % 10);
    uint8_t show = menu_look_shows(&m.look);
    printf("rom %c: look: %s layout, notes %s, key hints %s, colours $%03X $%03X $%03X $%03X%s\n", 'A' + port,
           m.look.layout == MENU_LAYOUT_ICONS ? "icon" : "list", show & MENU_SHOW_NOTES ? "on" : "off",
           show & MENU_SHOW_HINTS ? "on" : "off", menu_look_colour(&m.look, 0), menu_look_colour(&m.look, 1),
           menu_look_colour(&m.look, 2), menu_look_colour(&m.look, 3), menu_look_is_default(&m.look) ? " (the default)" : "");
    for (int i = 0; i < m.n; i++)
        printf("rom %c: crc32 %08lx %4lu KB%s%s%s  \"%s\"  \"%s\"\n", 'A' + port, (unsigned long)m.item[i].crc,
               (unsigned long)(m.item[i].size / 1024), m.item[i].flags & MENU_FLAG_HIDDEN ? "  hidden" : "",
               m.item[i].flags & MENU_FLAG_LIBRARY ? "  library" : "",
               (m.item[i].flags >> MENU_FLAG_KEY_SHIFT) ? (const char *[]){"", "  F1", "  F2", "  F3", "  F4", "  F5", "  F6",
                   "  F7", "  F8", "  F9", "  F10", "", "", "", "", ""}[m.item[i].flags >> MENU_FLAG_KEY_SHIFT & 15] : "",
               m.item[i].name, m.item[i].note);
}

static const char HELP[] =
    "rom [a|b] status            the adapter: firmware, role, what it serves\n"
    "rom [a|b] list              its images (* selected, > serving)\n"
    "rom [a|b] restart <n>       restart the running Amiga into image n now (it becomes the default)\n"
    "rom [a|b] menu              restart the running Amiga into the ROM menu\n"
    "rom [a|b] menu-get          the boot menu's settings the adapter holds\n"
    "rom [a|b] linkspeed [kb] [mhz]  the link's self-test: kb KB each way (default 256) at SCK mhz (default 4)\n"
    "rom [a|b] netecho on|off|stats  romnet: return every frame the Amiga sends (romnettest), and the counts\n"
    "rom [a|b] net on|off|stats  romnet: the Amiga on IPv4 through this board's Wi-Fi (10.42.0.2, gw 10.42.0.1)\n"
    "rom [a|b] netspike [kb]     romnet's transport spike: kb KB each way (default 64), checked and timed;\n"
    "                            the running Amiga restarts afterwards\n"
    "rom [a|b] select <n>        boot image n from the next reset\n"
    "rom [a|b] role 16|hi|lo     this adapter's half of a 32-bit pair (from the next reset)\n"
    "rom [a|b] delete <n>        remove image n\n"
    "rom [a|b] arrange <i> <j> ... [--default <i>]\n"
    "                            the menu order by list index (the rest follow) and the default\n"
    "rom [a|b] read <n>          read image n back over the link and check its CRC\n"
    "rom [a|b] log               the adapter's log since the last call\n"
    "rom reset [ms]              hold the Amiga's /RST (chips only on a 68000: use restart)\n"
    "rom rstwatch [s]            time the Amiga's /RST low periods for s seconds (default 10)\n";

bool rom_console_line(const char *line) {
    if (strncmp(line, "rom", 3) != 0 || (line[3] != ' ' && line[3] != 0)) return false;
    const char *p = line + 3;
    int port = port_of(&p);
    int n = 0;
    link_status_t s;
    if (!strncmp(p, "readtest", 8)) {   // bench: read image n over the link in 512-byte pieces, as a fetch does
        p += 8;
        int n = 0;
        number(&p, &n);
        static link_list_t l; static uint8_t buf[LINK_READ_MAX];
        link_status_t s = link_list(port, &l);
        if (s || n < 0 || n >= l.count) { printf("rom %c: readtest: list %d\n", 'A' + port, (int)s); return true; }
        link_ref_t r = {l.img[n].crc32, l.img[n].size};
        uint64_t t0 = time_us_64(), worst = 0;
        uint32_t pos = 0;
        for (; pos < r.size; pos += LINK_READ_MAX) {
            uint64_t a = time_us_64();
            s = link_read(port, r, pos, buf, LINK_READ_MAX);
            uint64_t d = time_us_64() - a;
            if (d > worst) worst = d;
            if (s) break;
        }
        printf("rom %c: readtest image %d: %s at %lu of %lu, %lu ms total, worst piece %lu us\n", 'A' + port, n,
               s ? link_status_str(s) : "ok", (unsigned long)pos, (unsigned long)r.size,
               (unsigned long)((time_us_64() - t0) / 1000), (unsigned long)worst);
    } else
    if (!strncmp(p, "quick", 5)) {   // bench: the watch's calls (HELLO + LIST with the 500 ms READY wait), timed
        static link_hello_t h; static link_list_t l;
        uint64_t t0 = time_us_64();
        link_status_t a = link_hello_ms(port, &h, LINK_WAIT_QUICK);
        uint64_t t1 = time_us_64();
        link_status_t b = link_list_ms(port, &l, LINK_WAIT_QUICK);
        uint64_t t2 = time_us_64();
        printf("rom %c: quick hello %d (%lu us), list %d (%lu us)\n", 'A' + port, (int)a, (unsigned long)(t1 - t0),
               (int)b, (unsigned long)(t2 - t1));
    } else
    if (!strncmp(p, "arrange", 7) && (p[7] == ' ' || p[7] == 0)) cmd_arrange(port, p + 7);
    else if (!strncmp(p, "read", 4) && (p += 4, number(&p, &n))) cmd_read(port, n);
    else if (!strncmp(p, "status", 6)) cmd_status(port);
    else if (!strncmp(p, "list", 4)) cmd_list(port);
    else if (!strncmp(p, "log", 3)) cmd_log(port);
    else if (!strncmp(p, "menu-get", 8) && (p[8] == ' ' || p[8] == 0)) cmd_menu_get(port);
    else if (!strncmp(p, "netspike", 8) && (p[8] == ' ' || p[8] == 0)) cmd_netspike(port, p + 8);
    else if (!strncmp(p, "linkspeed", 9) && (p[9] == ' ' || p[9] == 0)) cmd_linkspeed(port, p + 9);
    else if (!strncmp(p, "netecho", 7) && (p[7] == ' ' || p[7] == 0)) cmd_netecho(port, p + 7);
    else if (!strncmp(p, "net", 3) && (p[3] == ' ' || p[3] == 0)) cmd_net(port, p + 3);
    else if (!strncmp(p, "xfer", 4) && (p[4] == ' ' || p[4] == 0)) cmd_xfer(port);
    else if (!strncmp(p, "menu", 4)) {
        if ((s = link_restart(port, -1))) report(port, s);
        else printf("rom %c: restarting into the menu\n", 'A' + port);
    } else if (!strncmp(p, "restart", 7) && (p += 7, number(&p, &n))) {
        if ((s = link_restart(port, n))) report(port, s);
        else printf("rom %c: restarting into image %d\n", 'A' + port, n);
    } else if (!strncmp(p, "select", 6) && (p += 6, number(&p, &n))) {
        if ((s = link_select(port, n))) report(port, s);
        else printf("rom %c: image %d boots from the next reset\n", 'A' + port, n);
    } else if (!strncmp(p, "delete", 6) && (p += 6, number(&p, &n))) {
        if ((s = link_delete(port, n))) report(port, s);
        else printf("rom %c: deleted image %d\n", 'A' + port, n);
    } else if (!strncmp(p, "role", 4)) {
        p += 4;
        while (*p == ' ') p++;
        int r = !strcmp(p, "16") ? 0 : !strcmp(p, "hi") ? 1 : !strcmp(p, "lo") ? 2 : -1;
        if (r < 0) printf("rom: role must be 16, hi or lo\n");
        else if ((s = link_role(port, r))) report(port, s);
        else printf("rom %c: role %s from the next reset\n", 'A' + port, ROLE_NAMES[r]);
    } else if (!strncmp(p, "rstwatch", 8)) {
        // Times the Amiga's /RST (GP21) for n seconds: each low period and how long it lasted. For telling whether a
        // held Ctrl+Amiga+Amiga keeps /RST low as long as the keys are held (a long-reset trigger, wifirom#25).
        p += 8;
        if (!number(&p, &n) || n < 1 || n > 30) n = 10;
        printf("rom: watching /RST for %d s\n", n);
        uint64_t t0 = time_us_64(), end = t0 + (uint64_t)n * 1000000u, low_at = 0;
        bool low = link_amiga_in_reset();
        if (low) { low_at = t0; printf("rom: /RST low at the start\n"); }
        int pulses = 0;
        for (uint64_t t = t0; t < end; t = time_us_64()) {
            bool now = link_amiga_in_reset();
            if (now == low) continue;
            low = now;
            if (low) low_at = t;
            else { pulses++; printf("rom: /RST low %lu ms (at +%lu ms)\n", (unsigned long)((t - low_at) / 1000), (unsigned long)((low_at - t0) / 1000)); }
        }
        if (low) printf("rom: /RST still low after %lu ms\n", (unsigned long)((end - low_at) / 1000));
        printf("rom: %d /RST pulse%s\n", pulses, pulses == 1 ? "" : "s");
    } else if (!strncmp(p, "reset", 5)) {
        p += 5;
        if (!number(&p, &n)) n = 500;
        if (n < 10 || n > 5000) n = 500;
        link_amiga_reset((uint32_t)n);
        printf("rom: held /RST for %d ms\n", n);
    } else {
        fputs(HELP, stdout);
    }
    return true;
}
