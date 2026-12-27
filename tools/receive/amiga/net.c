/* bsdsocket glue shared by both front ends: one listener on RX_PORT, one connection at a time, WaitSelect on the
   sockets plus the front end's signals (Ctrl-C always). The connection is non-blocking, and what the core gives to
   send -- lines, a PUT, one 8 KB block of a file going up -- goes out as the socket takes it, so a slow link never
   freezes the window or Ctrl-C (spec 2026-10-18 §2). */
#include <string.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/socket.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <sys/errno.h>
#include <netinet/in.h>
#include <dos/dos.h>
#include "clock.h"
#include "net.h"
#include "romnet_stream.h"

struct Library *SocketBase;

int net_open(void) { SocketBase = OpenLibrary((STRPTR)"bsdsocket.library", 3); return SocketBase ? 0 : -1; }
void net_close(void) { if (SocketBase) { CloseLibrary(SocketBase); SocketBase = NULL; } }

static int send_all(LONG fd, const char *p, LONG n) {
    while (n > 0) { LONG w = send(fd, (APTR)p, n, 0); if (w <= 0) return -1; p += w; n -= w; }
    return 0;
}

static net_ui *cur_ui;
static rx_session *cur_s;
static void relay(void *u, const rx_event *e) { (void)u; cur_ui->on_event(cur_ui->u, e, cur_s); }

static char o[RX_UP_BLOCK];      /* the block going out */
static LONG o_len, o_off;
/* ENOBUFS: the stack is out of buffer memory for now (seen with fast memory hidden on the A500, bench 2026-10-31). Not
   fatal: wait RX_NOBUFS_US without asking for writability (the socket still reports writable, so asking would spin the
   68000 the stack needs to free its buffers), then send again. A board that hears nothing for long closes as usual. */
#define RX_NOBUFS_US 200000
static int nobufs;

static void drop(net_ui *ui, rx_session *s, LONG *cl) {
    rx_disconnected(s);
    CloseSocket(*cl);
    *cl = -1;
    o_len = o_off = 0; nobufs = 0;
    if (ui->on_link) ui->on_link(ui->u, 0);
}

/* The listener on RX_PORT, or -1. */
static LONG listen_on(void) {
    struct sockaddr_in a;
    LONG one = 1, ls = socket(AF_INET, SOCK_STREAM, 0);
    if (ls < 0) return -1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(RX_PORT); a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(ls, (struct sockaddr *)&a, sizeof a) != 0 || listen(ls, 2) != 0) { CloseSocket(ls); return -1; }
    return ls;
}

/* The connection on romnet's file channel (romnet_stream.c), not a socket: cl holds this then. */
#define STREAM_CL (-2)
static int w_out;   /* a WRITE on the channel in flight: o[o_off..o_len) is going */
static void drop_stream(net_ui *ui, rx_session *s, LONG *cl) {
    rx_disconnected(s);
    rs_hangup();
    *cl = -1;
    o_len = o_off = 0; w_out = 0;
    if (ui->on_link) ui->on_link(ui->u, 0);
}
static void drop_any(net_ui *ui, rx_session *s, LONG *cl) { if (*cl == STREAM_CL) drop_stream(ui, s, cl); else drop(ui, s, cl); }

const char *net_listening = "Listening on port 6800";
/* A wifirom's file channel beside the TCP listener (the board picks: rom_stream.h). 1: it listens there too. Asked again
   only when the TCP listener is: a wifirom sits in the Kickstart's socket, so it is there from the start or not at all. */
static int listen_stream(net_ui *ui) {
    int rc = rs_open();
    net_listening = rc == 0 ? "Listening on port 6800 and on romnet" : rc == -3 ? "Listening on port 6800 (no Wi-Fi ROM found)" : "Listening on port 6800";
    ui->on_status(ui->u, net_listening);
    if (rc == -2) ui->on_status(ui->u, "romnet: this Kickstart has no room for it (TCP only)");
    return rc == 0;
}

int net_run(net_ui *ui, afs_ctx *ctx, rx_fs *fs, rx_session *s, rx_upq *q) {
    static unsigned char buf[4096];
    LONG ls, cl = -1;
    ULONG last = 0;
    int said_no_listen = 0, stream = 0;
    (void)ctx;
    cur_ui = ui; cur_s = s;
    o_len = o_off = 0; w_out = 0;
    rx_init(s, fs, relay, NULL);   /* idle until the board connects */
    if ((ls = listen_on()) < 0) return -1;
    stream = listen_stream(ui);
    for (;;) {
        fd_set r, w;
        ULONG sigs = SIGBREAKF_CTRL_C | ui->extra_sigs | rs_sigmask();
        struct timeval tv;
        LONG n, maxfd;
        int bad = 0, round, heard = 0;
        /* Exchange's Disable (plan 2026-11-01 ruling R11): the connection and the listener go; Enable listens again. */
        if (ui->off && ui->off(ui->u)) {
            if (cl != -1) drop_any(ui, s, &cl);
            if (ls >= 0) { CloseSocket(ls); ls = -1; ui->on_status(ui->u, "Disabled in Exchange"); }
            if (stream) { rs_close(); stream = 0; }
            said_no_listen = 0;
        } else if (ls < 0) {
            if ((ls = listen_on()) >= 0) { if (stream) ui->on_status(ui->u, net_listening); else stream = listen_stream(ui); }
            else if (!said_no_listen) { said_no_listen = 1; ui->on_status(ui->u, "Could not listen on port 6800"); }
        }
        maxfd = ls >= 0 ? ls : 0;
        FD_ZERO(&r); FD_ZERO(&w); if (ls >= 0) FD_SET(ls, &r);
        if (cl >= 0) { FD_SET(cl, &r); if (o_off < o_len && !nobufs) FD_SET(cl, &w); if (cl > maxfd) maxfd = cl; }
        tv.tv_secs = (cl != -1 && o_off == o_len && rx_want_output(s)) ? 0 : 1; tv.tv_micro = 0;
        if (cl >= 0 && nobufs) { tv.tv_secs = 0; tv.tv_micro = RX_NOBUFS_US; }
        nobufs = 0;
        n = WaitSelect(maxfd + 1, &r, &w, NULL, &tv, &sigs);
        if (sigs & SIGBREAKF_CTRL_C) break;
        if ((sigs & ui->extra_sigs) && ui->on_signal(ui->u, sigs)) break;
        if (ui->on_pass && ui->on_pass(ui->u, s, cl != -1)) break;
        /* A resume's pre-read is our own silence, not the board's: it does not count (the board allows for it). */
        if (cl != -1 && rx_up_reading_ahead(s)) last = rx_now_secs();
        /* The file channel's news: a connection (a TCP one busy: refused), its bytes, its end */
        if (stream) {
            const UBYTE *p; LONG k; int ev;
            while ((ev = rs_next(&p, &k)) != RS_NONE) {
                if (ev == RS_CONNECTED) {
                    if (cl >= 0) { rs_hangup(); continue; }   /* (one connection at a time: the other board's) */
                    if (cl == STREAM_CL) { rx_disconnected(s); if (ui->on_link) ui->on_link(ui->u, 0); }   /* (it started over) */
                    cl = STREAM_CL; last = rx_now_secs(); o_len = o_off = 0; w_out = 0;
                    rx_init(s, fs, relay, NULL); rx_attach(s, q);
                    if (ui->on_link) ui->on_link(ui->u, 1);
                } else if (ev == RS_DATA && cl == STREAM_CL && !bad) {
                    heard = 1; last = rx_now_secs();
                    bad = rx_feed(s, p, (unsigned long)k) != 0;
                } else if (ev == RS_CLOSED && cl == STREAM_CL) {
                    rx_disconnected(s); cl = -1; o_len = o_off = 0; w_out = 0;
                    if (ui->on_link) ui->on_link(ui->u, 0);
                }
            }
            if (cl == STREAM_CL && w_out && rs_can_send()) { w_out = 0; o_off = o_len; }   /* the write went */
        }
        /* A peer that went silent (a rebooted board sends no FIN; a scanner just waits) must not hold the slot. */
        if (cl >= 0 && (n <= 0 || !FD_ISSET(cl, &r)) && rx_now_secs() - last > (ULONG)rx_idle_secs(s)) { drop(ui, s, &cl); continue; }
        if (cl == STREAM_CL && !heard && rx_now_secs() - last > (ULONG)rx_idle_secs(s)) { drop_stream(ui, s, &cl); continue; }
        /* The connection first: a board's close (EOF) is handled before its reconnect is accepted. */
        if (cl >= 0 && n > 0 && FD_ISSET(cl, &r)) {
            LONG got = recv(cl, buf, sizeof buf, 0);
            if (got > 0) bad = rx_feed(s, buf, (unsigned long)got) != 0;
            else if (got == 0 || Errno() != EWOULDBLOCK) bad = 1;
            last = rx_now_secs();
        }
        for (round = 0; cl != -1 && !bad && round < 4; round++) {
            if (o_off == o_len) {
                int k;
                if (!rx_want_output(s)) break;
                k = rx_take_output(s, o, sizeof o);
                if (k < 0) { bad = 1; break; }
                o_len = k; o_off = 0;
                if (k == 0) continue;   /* a block read only for the CRC */
            }
            if (cl == STREAM_CL) {   /* one WRITE in flight; o waits for it */
                if (!w_out && rs_can_send()) { rs_send(o + o_off, o_len - o_off); w_out = 1; }
                break;
            }
            {
                LONG sent = send(cl, (APTR)(o + o_off), o_len - o_off, 0);
                if (sent > 0) o_off += sent;
                else {
                    if (sent < 0 && Errno() == ENOBUFS) nobufs = 1;
                    else if (sent < 0 && Errno() != EWOULDBLOCK) bad = 1;
                    break;
                }
            }
        }
        /* The switch (or the trust) changed since READY 3: close once idle and everything sent (net.c's own
           buffer too, or the last chunk is lost), so the board reconnects and hears it (plan ruling T1). */
        if (cl != -1 && !bad && o_off == o_len && rx_hello_stale(s)) bad = 1;
        if (cl != -1 && bad) drop_any(ui, s, &cl);
        if (n > 0 && ls >= 0 && FD_ISSET(ls, &r)) {
            LONG ns = accept(ls, NULL, NULL);
            if (ns >= 0) {
                if (cl != -1) { send_all(ns, "ERR - busy receiver busy\n", 25); CloseSocket(ns); }
                else {
                    LONG nb = 1;
                    /* A blocking socket would freeze the loop on a full send buffer: refuse rather than risk it. */
                    if (IoctlSocket(ns, FIONBIO, (char *)&nb) != 0) { CloseSocket(ns); continue; }
                    cl = ns; last = rx_now_secs(); o_len = o_off = 0;
                    rx_init(s, fs, relay, NULL); rx_attach(s, q);
                    if (ui->on_link) ui->on_link(ui->u, 1);
                }
            }
        }
    }
    if (cl != -1) drop_any(ui, s, &cl);
    if (stream) rs_close();
    if (ls >= 0) CloseSocket(ls);
    return 0;
}
