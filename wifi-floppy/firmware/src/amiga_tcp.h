#ifndef AMIGA_TCP_H
#define AMIGA_TCP_H
// PaulaNET Phase 4: the board's ops for amiga_send.c -- one lwIP raw-API TCP connection to the Amiga's Receive (over
// the PaulaNET local path, pnet_bridge.c) and the HTTPS calls to the server (device_client.c). Device-only.
#include "amiga_send.h"
#include "device_client.h"

// The line ring, in PSRAM: more than lwIP's TCP_WND (32 * 1460 = 46,720), so it holds a whole receive window.
#define AMIGA_TCP_RING_BYTES 49152

// ring: AMIGA_TCP_RING_BYTES in PSRAM, or NULL when PSRAM is missing (sending is off then).
void amiga_tcp_ops(as_ops_t *ops, device_client_t *c, uint8_t *ring);
// The socket half alone (connect, state, send, recv_line, close, raw_arm, now_ms): the wifirom main board pairs it with
// its own HTTPS half (wifi-rom/firmware/mainboard/src/rom_xfer.c; romnet spec phase 5).
void amiga_tcp_sock_ops(as_ops_t *ops, uint8_t *ring);
// The connection to Transfer, as lwIP's TCP sees it now (romnet spec phase 5: where a transfer's time goes): the
// Amiga's advertised window, the congestion window and threshold, the send buffer free, segments queued, unacked
// bytes, retransmissions of the segment in flight, the retransmission timeout (ms), the MSS, this side's window, and
// lwIP's TCP segments sent and dropped in all (every connection). open false: none.
typedef struct {
    bool open;
    uint32_t snd_wnd, cwnd, ssthresh, sndbuf, queuelen, unacked, nrtx, rto_ms, mss, rcv_wnd, xmit_all, drop_all, drop_chk, drop_nopcb;
} amiga_tcp_stats_t;
void amiga_tcp_stats(amiga_tcp_stats_t *st);

#endif
