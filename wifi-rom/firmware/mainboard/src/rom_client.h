#pragma once
/*
 * The main board's webadf client for the `rom` device kind (INTEGRATION.md): register with a pairing code,
 * long-poll for the desired ROM, report status. Built on the floppy firmware's transport (TLS), HTTP framing
 * and JSON scanner (wifi-floppy/firmware/src), so it speaks to the server exactly as a floppy board does;
 * only the payloads are the ROM ones.
 *
 * Every call blocks (core1, the network core) and is bounded by the transport's timeouts. Not thread-safe.
 */
#include <stdbool.h>
#include <stdint.h>
#include "transport.h"

#define RC_SHA_HEX 64

typedef struct {
    bool present;                      // false: "desired": null (keep what is served)
    char sha256[RC_SHA_HEX + 1];       // the key for GET /api/device/rom/<sha256>
    char rom_id[40];
    char label[64];
    uint32_t size;                     // 262144 or 524288
    uint32_t bus;                      // 16 or 32
} rc_desired_t;

typedef enum {
    RC_OK,          // a 2xx answer (poll: a body with a version)
    RC_IDLE,        // poll: 204, nothing new during the hold
    RC_BAD_CODE,    // register: the pairing code was refused
    RC_HALTED,      // 401 (or 404 device_not_found): this board's token is gone; pair again
    RC_RETRY,       // network or server trouble: back off and try again
} rc_result_t;

typedef struct {
    transport_t *t;
    const char *host;          // connect to
    uint16_t port;
    const char *host_header;   // Host: (with the port when not the default)
    uint32_t http_status;      // the last answer's status, for the log
} rom_client_t;

void rc_init(rom_client_t *c, transport_t *t, const char *host, uint16_t port, const char *host_header);

// POST /api/device/register; on success the token is saved (token_store).
rc_result_t rc_register(rom_client_t *c, const char *pairing_code, const char *fw_version, const char *mac);

// GET /api/device/poll?since=<since>. On RC_OK, *version and *d hold the answer.
rc_result_t rc_poll(rom_client_t *c, const char *token, uint32_t since, uint32_t *version, rc_desired_t *d);

// POST /api/device/status with the given JSON object (the caller builds it).
rc_result_t rc_status(rom_client_t *c, const char *token, const char *json);
