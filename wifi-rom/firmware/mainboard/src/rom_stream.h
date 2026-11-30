#pragma once
/*
 * Transfer over romnet's file channel (option c, owner 2026-11-30): amiga_send.c's socket ops (connect, state, send,
 * recv_line, close, raw_arm) over rn_stream.c instead of lwIP's TCP. Transfer's protocol is unchanged; only its transport
 * is (the Amiga: romnet.device's stream commands, no TCP/IP there). The pump (core1) moves its frames: rs_up for one from
 * the Amiga, rs_down for the next to it. As amiga_tcp.c does, the Amiga's lines go to the line ring (amiga_rxring.c) and
 * an upload's raw bytes to the upload ring (as_raw_feed).
 *
 * rs_dual_ops: the stream when a listener answers (a Transfer with it, on a romnet.device with it), else lwIP's TCP as
 * before (an older Transfer or driver). Decided at each connect.
 *
 * Pure (no pico-sdk): the caller gives the clock and the lock (core0's ops against core1's pump); host-tested.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "amiga_send.h"
#include "amiga_rxring.h"
#include "rn_stream.h"

#define RS_TBUF 16384u
#define RS_RBUF 8192u
#define RS_LISTEN_MS 35000u     // a listener heard this lately: connect over the stream (the driver says it every 10 s)
#define RS_CONNECT_MS 3000u     // no ACCEPT by then: closed (amiga_send.c tries again; the dual ops fall back to TCP)
#define RS_RTO_MS 5000u         // the board's go-back (the link loses nothing this way: only a pathological case)
#define RS_PROBE_MS 1000u       // ... and its probe for a window update the Amiga's UP lost (rn_stream.h RN_STR_PROBE)

typedef struct rom_stream_s {
    rns_t s;
    uint8_t tbuf[RS_TBUF], rbuf[RS_RBUF];
    rr_ring_t ring;
    as_raw_t *raw;
    uint32_t heard_ms, conn_ms;   // a LISTEN last heard (0: never); the connect started
    uint16_t next_conn;
    bool failed;                  // this connection ended (a RESET, the connect timed out, the line ring full)
    bool refused;                 // ... by a RESET to its CONNECT (no listener after all)
    uint32_t (*now)(void);
    void (*lock)(void), (*unlock)(void);
    uint32_t frames_up, frames_down, bytes_up, bytes_down;
} rom_stream_t;

void rs_init(rom_stream_t *r, uint8_t *ring, int ring_bytes, uint32_t (*now)(void), void (*lock)(void), void (*unlock)(void));
void rs_sock_ops(rom_stream_t *r, as_ops_t *ops);   // the socket ops (ops->ctx = r)
bool rs_listener(rom_stream_t *r);                   // a listener heard lately
// The pump (core1): a stream frame from the Amiga; the next frame for it (its length, 0: none).
void rs_up(rom_stream_t *r, const uint8_t *f, size_t n);
size_t rs_down(rom_stream_t *r, uint8_t *out);
bool rs_pending(rom_stream_t *r);

// The stream when a listener is there, else TCP (tcp: amiga_tcp's socket ops). ops->ctx = d.
typedef struct { rom_stream_t *rs; as_ops_t tcp; bool on_stream, moving; uint32_t moved_ms; } rs_dual_t;
void rs_dual_ops(rs_dual_t *d, rom_stream_t *rs, const as_ops_t *tcp, as_ops_t *ops);
// Connected over TCP (rx 'c') while a listener says the file channel is there (Transfer 2.16 on a romnet.device with
// it; bench a0b09286: with romnet0 up at boot TCP connected first and kept Transfer, 8 KB/s against the stream's 23):
// true while the board should stand by (amiga_send.c lets go once nothing moves), false once it has let go, and the next
// connect takes the stream. At most once a minute (RS_MOVE_MS), so a stream that fails can't make it flap.
#define RS_MOVE_MS 60000u
bool rs_move_to_stream(rs_dual_t *d, char rx);
