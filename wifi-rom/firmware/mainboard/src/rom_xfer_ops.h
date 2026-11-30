#pragma once
/*
 * Transfer over romnet (docs/superpowers/specs/2026-11-30-romnet-design.md, phase 5): the HTTPS half of amiga_send.c's
 * ops on this board's connection (rom_client.c), the floppy's eight requests (wifi-floppy device_client.c) with its
 * return conventions, and the poll body's Transfer cursors. Pure: host-tested (test/test_xfer.c, the floppy's fake
 * transport). The socket half is the floppy's amiga_tcp.c; rom_xfer.c puts the two together.
 */
#include <stdbool.h>
#include <stdint.h>
#include "amiga_send.h"
#include "rom_client.h"

// The fetch_queue, fetch_chunk, post_done, upload_open/chunk/close, fetch_req and post_req fields of ops, on c with the
// token *token (read at each request: a re-pairing changes it).
void rom_xfer_http_ops(as_ops_t *ops, rom_client_t *c, const char *const *token);

// A poll body's Transfer cursors: xfer.v (the send queue) and req.v (the requests), as the server sends them to a board
// whose poll says xferAck / reqAck. False for one that isn't there (the value is left alone).
// standby: xfer.standby (one Amiga, two boards: the other board serves it), set with xfer.v (false when absent).
bool rom_xfer_body(char *body, uint32_t *xfer_v, bool *xfer_seen, uint32_t *req_v, bool *req_seen, bool *standby);
