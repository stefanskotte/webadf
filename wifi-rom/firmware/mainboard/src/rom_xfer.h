#pragma once
/*
 * Transfer over romnet (docs/superpowers/specs/2026-11-30-romnet-design.md, phase 5): this board serves Transfer's
 * protocol to the Amiga as a WiFiFloppy does over PaulaNET, with the floppy's engine (amiga_send.c), its socket half
 * (amiga_tcp.c, to 10.42.0.2:6800 through the romnet link's netif) and this board's HTTPS half (rom_xfer_ops.c). Core0
 * (net_main.c's poll loop), as amiga_send.c's one HTTPS request per as_step: the board's one connection.
 */
#include <stdbool.h>
#include <stdint.h>
#include "rom_client.h"
#include "rom_report.h"
#include "tcp_watch.h"

// Once, with the client and the token (read at each request). False: off (no PSRAM): nothing else here does anything.
bool rom_xfer_init(rom_client_t *c, const char *const *token);
// The combined board (WiFiFloppy + ROM, WF_ROM_HOST) instead: the floppy's board key (its core0 made and stored it:
// one board, one key) and the floppy's TCP line ring (amiga_tcp.c has ONE connection to Transfer, which the floppy's
// PaulaNET engine and this one take in turn, never both: rom_xfer_set_local_standby, rom_xfer_idle).
bool rom_xfer_init_combo(rom_client_t *c, const char *const *token, const char *key_hex, uint8_t *tcp_ring);
// The board's other engine serves this Amiga (the combined board's PaulaNET): stand by, as for the server's
// xfer.standby (the two are OR'ed).
void rom_xfer_set_local_standby(bool standby);
// The engine holds no connection to Transfer (its phase is idle; true while off): the other engine may take the socket.
bool rom_xfer_idle(void);
// romnet's router is on and the Amiga's driver sent a datagram within the last 10 s (its link is up).
bool rom_xfer_driver_live(void);
// Every poll body (the client's on_body): the Transfer cursors (xfer.v, req.v).
void rom_xfer_body_take(char *body);
// Every pass of the poll loop: the inputs (romnet's router on, the Amiga's driver live) and the cheap work.
void rom_xfer_tick(void);
// A file is moving, a reply awaited, the queue to fetch...: one rom_xfer_step instead of the long poll.
bool rom_xfer_has_work(void);
// One bounded unit of work (at most one HTTPS request). False: nothing moved (pause a little).
bool rom_xfer_step(void);
// A reconnect to Transfer is due while the Amiga's driver runs: worth ending a held poll for (loads only).
bool rom_xfer_reconnect_due(void);
// The poll's Transfer parameters; NULL while off.
const rom_poll_xfer_t *rom_xfer_poll(void);
// The board key's first four hex digits (the status report's upKey); NULL while off.
const char *rom_xfer_up_key(void);
// A finished file (`rom xfer stats`): dir 1 to the Amiga, 2 from it; its bytes and ms, the ms in HTTPS requests (the web
// side; the rest is the Amiga side) and how many, and the longest gap between the engine's ticks; and what TCP to the
// Amiga did meanwhile, as the link saw it (tcp_watch.h: retransmissions, RTOs, dup ACKs, the Amiga's window).
typedef struct { int dir; uint32_t bytes, ms, https_ms, https_n, tick_gap, overlap_ms, prefetches, pumped; tw_counts_t tcp; } rom_xfer_rec_t;
unsigned rom_xfer_recs(rom_xfer_rec_t *out, unsigned max);   // newest first
