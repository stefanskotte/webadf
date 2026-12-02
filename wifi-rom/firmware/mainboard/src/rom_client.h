#pragma once
/*
 * The main board's webadf client for the `rom` device kind (INTEGRATION.md): register with a pairing code,
 * long-poll for ROM jobs (romAck / romJob), report status. Built on the floppy firmware's transport (TLS), HTTP framing
 * and JSON scanner (wifi-floppy/firmware/src), so it speaks to the server exactly as a floppy board does;
 * only the payloads are the ROM ones.
 *
 * Every call blocks (core0, the network core) and is bounded by the transport's timeouts. Not thread-safe.
 */
#include <stdbool.h>
#include <stdint.h>
#include "transport.h"
#include "rom_report.h"   // rom_poll_xfer_t

// A job from the poll's `romJob` (webadf src/lib/rom/job-wire.ts). args is the raw JSON object; an arrange of 32
// images is ~1.2 KB of it; a menu job with 32 named, noted images is ~3.4 KB, and up to ~5.3 KB when every
// character of the title (32), names (32) and notes (24) is a 2-byte UTF-8 Latin-1 one (5211), plus `,"l":1` on every
// item when all are ROM: library ones (5403), plus `,"f":10` on every item (7 x 32 = 224, and a two-digit trigger: 5628), hence 6656 (1 KB of margin). The poll's body (BODY_MAX 8192, rom_client.c) holds it with the rest and an `update` offer (rom_fw.h, up to 512).
typedef struct {
    int seq;              // > 0 when a job came; -1: one came without a readable seq; 0: none
    char kind[16];        // add | remove | arrange | restart | fetch | menu | boot | fwadapter; "" when kind or args didn't parse
    char args[6656];
    bool args_too_big;    // a menu job whose args didn't fit args[]: refused as "the menu settings don't fit"
} rc_job_t;

typedef enum {
    RC_OK,          // a 2xx answer (poll: a body with a version)
    RC_IDLE,        // poll: 204, nothing new during the hold
    RC_BAD_CODE,    // register: the pairing code was refused
    RC_HALTED,      // 401 (or 404 device_not_found): this board's token is gone; pair again
    RC_RETRY,       // network or server trouble: back off and try again
    RC_INTERRUPTED, // poll: the transport's interrupted() hook cut the hold short (no fault: no backoff)
} rc_result_t;

typedef struct {
    transport_t *t;
    const char *host;          // connect to
    uint16_t port;
    const char *host_header;   // Host: (with the port when not the default)
    uint32_t http_status;      // the last answer's status, for the log
    uint32_t version;          // poll: the last answer's version (the next poll's since)
    // poll: handed every 200 body after its romJob is lifted out and before the flat lookups (the version): the
    // firmware update's `update` and `instructionVersion` (rom_fw_take), which must come out of the body first.
    void (*on_body)(void *ctx, char *body);
    void *on_body_ctx;
    // poll: &romNetAck=<net_ack> after the rest when net_param (the web app's romnet switch, net_setting.h; the main
    // board sets both before each poll). Left false, the path is as before.
    bool net_param;
    uint32_t net_ack;
} rom_client_t;

void rc_init(rom_client_t *c, transport_t *t, const char *host, uint16_t port, const char *host_header);

// POST /api/device/register; on success the token is saved (token_store). tail: more members for the body (from
// ",": rom_fw_register_tail's updateProtocol), "" or NULL for none.
rc_result_t rc_register(rom_client_t *c, const char *pairing_code, const char *fw_version, const char *mac,
                        const char *tail);

// GET /api/device/poll?since=<since>&romAck=<rom_ack>&romBoot=<boot> (rom_poll_path). On RC_OK, c->version holds the answer's version and
// job->seq > 0 if it carried a romJob (else 0). A sent job that isn't acked comes again on every poll, at once.
// A hook installed on the transport (t->interrupted) can end the hold: RC_INTERRUPTED, the connection dropped.
// x: Transfer's poll parameters (rom_report.h rom_poll_path), NULL for none.
rc_result_t rc_poll(rom_client_t *c, const char *token, uint32_t since, uint32_t rom_ack, uint32_t boot,
                    const rom_poll_xfer_t *x, rc_job_t *job);
// The romJob of a 200 poll body (rc_poll's own; another board's poll, rom_host_take_job): lifted out of body and
// blanked there (the flat lookups after it can't see keys inside its args) into job: seq > 0 a job, -1 one without a
// readable seq (it comes again at once: don't poll straight back), 0 none; kind "" when kind or args didn't parse (the
// runner refuses it), args_too_big for a menu whose args didn't fit.
void rc_take_job(char *body, rc_job_t *job);
// True once any byte of the answer to the request in progress has been read: a hook must not end the hold then (the
// server may already have marked a job in it as sent; a restart comes again only to the same boot id).
bool rc_answer_started(void);

// GET /api/device/rom/<sha256>: the WROM container streamed into buf (up to cap bytes; more is refused). RC_OK
// with *len on a whole 200.
rc_result_t rc_get_rom(rom_client_t *c, const char *token, const char *sha256, uint8_t *buf, uint32_t cap,
                       uint32_t *len);
// GET /api/device/rom/by-ref/<crc 8 lower-case hex>-<size>: the WROM container of the ROM: library's ROM with that
// crc32 and size (the boot menu's fetch), as rc_get_rom; sha256 (65 bytes) gets the X-Rom-Sha256 header's value, ""
// when the answer had none (or not 64 characters).
rc_result_t rc_get_rom_ref(rom_client_t *c, const char *token, uint32_t crc, uint32_t size, uint8_t *buf, uint32_t cap,
                           uint32_t *len, char sha256[65]);
// A slice of a WROM container, for a caller that must not hold the connection seconds long (rom_jobs.c's step machine:
// a 512 KB download in ROM_PART_BYTES pieces, its caller's loop running between them, as the floppy's Transfer chunks):
// GET /api/device/rom/<sha256>?offset=&length= (sha256 not NULL), or /api/device/rom/by-ref/<crc>-<size>?offset=&length=
// (sha_out then gets X-Rom-Sha256, as rc_get_rom_ref), the bytes into buf (up to cap: more is refused), *got of them. A
// server from before the slices answers the whole container whatever the offset: *got is then its whole length (the
// caller tells by it, at offset 0, and takes the whole).
rc_result_t rc_get_rom_part(rom_client_t *c, const char *token, const char *sha256, uint32_t crc, uint32_t size,
                            uint32_t offset, uint32_t length, uint8_t *buf, uint32_t cap, uint32_t *got,
                            char sha_out[65]);
// GET /api/device/rom/library?offset=<offset>&limit=<limit>: a page of the ROM: library for the boot menu's folder
// (JSON, rom_jobs.h rom_lib_parse): RC_OK on a whole 200 that fits the client's body buffer (the poll's BODY_MAX, 8192
// bytes), *body then that buffer, NUL-terminated, valid until the client's next request (NULL otherwise).
rc_result_t rc_get_library(rom_client_t *c, const char *token, uint32_t offset, uint32_t limit, const char **body);
// POST /api/device/rom-upload with a WROM container as the body (binary, sent from the caller's memory).
rc_result_t rc_put_rom(rom_client_t *c, const char *token, const uint8_t *wrom, uint32_t len);
// The same in parts (POST /api/device/rom-upload?offset=&total=&sha256=): bytes [off, off + len) of a container of total
// bytes whose SHA-256 is sha_hex (64 lower-case hex), len <= RC_ROM_PART_MAX. The server stages each part (the same
// offset again replaces it: a retry is safe) and commits at the one that ends the container. RC_OK on a 2xx answer.
#define RC_ROM_PART_MAX 65536u
rc_result_t rc_put_rom_part(rom_client_t *c, const char *token, const uint8_t *part, uint32_t off, uint32_t len,
                            uint32_t total, const char *sha_hex);

// GET /api/device/firmware/<version>: this board's own firmware image (a release's .bin, the main board's), its body
// handed to sink as it arrives (fw_stage_sink: PSRAM, with a running SHA-256); restart (may be NULL) before a retry on
// a fresh connection. The HTTP status (200: the whole body went to sink), or -1 when the exchange broke. A 401 or a
// 404 device_not_found means the token is gone, as anywhere (the next poll finds out).
int rc_get_firmware(rom_client_t *c, const char *token, const char *version,
                    void (*sink)(void *ctx, const uint8_t *b, int n), void (*restart)(void *ctx), void *ctx);

// POST /api/device/status with the given JSON object (the caller builds it; up to RC_STATUS_MAX bytes).
#define RC_STATUS_MAX 4096   // the rom object with its diag (rom_host.h ROM_HOST_STATUS_JSON_MAX, 3,456) + the update tail (512) + the rest (test_report.c)
rc_result_t rc_status(rom_client_t *c, const char *token, const char *json);

// --- Transfer over romnet (romnet spec phase 5): the HTTPS half of amiga_send.c's ops (rom_xfer.c), the floppy's
// requests (wifi-floppy device_client.c dc_fetch_send_queue ... dc_post_req) with its return conventions. retryable:
// false for a request the server acts on (it is not sent again on a fresh connection when a kept one fails).
// GET path, a text body into buf (cap bytes): its length; -1 on a failure, any status but 200, or a body over cap.
int rc_get_text(rom_client_t *c, const char *token, const char *path, char *buf, int cap, bool retryable);
// GET path, exactly len bytes into buf: len; -status on any status but 200; -1 on a failure or any other length.
int rc_get_exact(rom_client_t *c, const char *token, const char *path, uint8_t *buf, uint32_t len);
// POST path with body (n bytes, content_type): the HTTP status, -1 on a failure. resp (cap bytes, may be NULL): the
// answer's body, NUL-terminated, cut to fit. Never sent again on a fresh connection (the server acts on it).
int rc_post(rom_client_t *c, const char *token, const char *path, const char *content_type, const uint8_t *body,
            uint32_t n, char *resp, int cap);
