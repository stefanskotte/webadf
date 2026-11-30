#pragma once
/*
 * romnet's file channel (option c, owner 2026-11-30): a reliable byte stream each way between the main board and the
 * Amiga, carried in romnet frames beside the IP datagrams, with no TCP/IP on the Amiga. Transfer's protocol runs over
 * it unchanged (rx_proto.c on the Amiga, amiga_send.c on the board); only the transport differs. One endpoint, both
 * sides: romnet.device (the Amiga: it listens), the main board (it connects), the host tests.
 *
 * A frame: RN_STR_TAG, then its kind, the connection, and three byte positions (big-endian):
 *   [0] tag  [1] kind  [2..3] conn  [4..7] pos (DATA: its first byte's place in the stream; FIN: the stream's end)
 *   [8..11] ack (the bytes of the other side's stream taken, in order)  [12..15] edge (it may send up to here)
 *   then DATA's payload, up to RN_STR_MAXP bytes.
 * The tag is not an IPv4 datagram's first byte (0x4N), so the two never mix up; an older driver hands a stream frame
 * to its stack, which drops it.
 *
 * Reliability: positions, not frame numbers. A receiver takes DATA at its position only (a repeat or a frame past a
 * gap is dropped); the sender goes back to the first byte not acknowledged after `rto` ticks with no progress. The
 * link itself loses nothing board to Amiga (net_echo.c resends until delivered); Amiga to board an UP can be lost
 * after its UPOK (the adapter drops it if no POLL comes for RN_HOLD_US), and the go-back covers that.
 *
 * Portable C for the 68000 too: additions, compares and masks only (no 32-bit multiply or divide: romnet.device has no
 * utility.library), bytes stored one by one (no misaligned word).
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "romnet_proto.h"

#define RN_STR_TAG  0x53   // 'S'
#define RN_STR_HDR  16
#define RN_STR_MAXP (RN_MTU - RN_STR_HDR)
enum {
    RN_STR_CONNECT = 1,   // board -> Amiga: a connection (conn), as a TCP connect to Transfer's port
    RN_STR_ACCEPT,        // Amiga -> board: taken
    RN_STR_DATA,
    RN_STR_ACK,           // no payload: ack and edge only (a credit, or an ack owed)
    RN_STR_FIN,           // the sender's stream ends at pos (after its data)
    RN_STR_RESET,         // the connection is gone (or refused: no listener)
    RN_STR_LISTEN,        // Amiga -> board: a listener (Transfer) is there; said at its start and every so often
    RN_STR_PROBE,         // the window closed with data waiting and nothing heard for probe ticks: say your edge again
                          // (bench c71534f7+: a lost window update left both sides waiting at 63 KB)
};

enum { RNS_CLOSED, RNS_LISTEN, RNS_CONNECTING, RNS_OPEN };
// rns_input's events (bits)
#define RNS_EV_CONNECTED 1   // the Amiga: a CONNECT taken (a listener); the board: ACCEPT came
#define RNS_EV_DATA      2   // bytes to read
#define RNS_EV_FIN       4   // the other side's stream ended (all read when rns_readable is 0)
#define RNS_EV_RESET     8   // the connection is gone
#define RNS_EV_LISTEN   16   // the board: a listener said so
#define RNS_EV_ACKED    32   // the board/Amiga: bytes acknowledged (room to write)

typedef struct {
    uint8_t state, ctl;        // ctl: control frames owed (bits of 1 << kind)
    uint16_t conn, rst_conn;   // this connection; the one a RESET owed names
    bool listening;            // the Amiga: a listener (a CONNECT is taken)
    bool lazy_ack;             // acknowledge in-order data only with the window's updates (the Amiga: every UP costs)
    bool fin_rcvd, fin_want, fin_sent, fin_acked, ack_owed;
    // to send: tbuf holds [t_una, t_end); t_nxt is the next byte to frame
    uint8_t *tbuf;
    uint32_t tmask, t_una, t_nxt, t_end, peer_edge;
    // received: rbuf holds [r_read, r_pos)
    uint8_t *rbuf;
    uint32_t rmask, r_pos, r_read, adv_edge, fin_pos;
    uint32_t rto, t_prog;      // go back after rto ticks with no progress (the caller's tick: ms, VBLs...)
    uint32_t probe, t_probe;   // a closed window probed every probe ticks (rns_init: rto, or the caller's)
    uint32_t again, dropped;   // counters: go-backs, frames dropped (a repeat, past a gap, another conn)
} rns_t;

// The buffers' sizes are powers of two.
void rns_init(rns_t *s, uint8_t *tbuf, uint32_t tcap, uint8_t *rbuf, uint32_t rcap, uint32_t rto);
void rns_listen(rns_t *s);                     // the Amiga: take a CONNECT; say LISTEN (again: say it again)
void rns_unlisten(rns_t *s);
void rns_connect(rns_t *s, uint16_t conn);     // the board
void rns_close(rns_t *s);                      // FIN after what is written
void rns_reset(rns_t *s);                      // RESET now, closed
// A frame from the other side; now: the tick. Events.
int rns_input(rns_t *s, const uint8_t *f, size_t n, uint32_t now);
// Bytes taken into the send buffer (0..n).
uint32_t rns_write(rns_t *s, const uint8_t *src, uint32_t n);
uint32_t rns_writable(const rns_t *s);
// Bytes read out (0..n); reading opens the window (an ACK is owed once it opens by a quarter of the buffer).
uint32_t rns_read(rns_t *s, uint8_t *dst, uint32_t n);
uint32_t rns_readable(const rns_t *s);
// The next frame to send (its length; 0: nothing owed). Control frames first, then DATA within the peer's window,
// then FIN, then an ACK owed.
size_t rns_frame(rns_t *s, uint8_t *out, uint32_t now);
// A frame rns_frame built that didn't go (the session's budget, or lost before UPOK): what it carried is owed again.
void rns_unsent(rns_t *s, const uint8_t *f);
// Something to send now (the caller turns again soon).
bool rns_pending(const rns_t *s);
// Everything written is acknowledged.
static inline bool rns_drained(const rns_t *s) { return s->t_una == s->t_end; }
