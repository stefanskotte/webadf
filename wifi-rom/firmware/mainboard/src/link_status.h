#pragma once
// The adapter link's status codes, apart from adapter_link.h so pure code (link_stream.c) can use them in a host build
// beside the adapter's own link.h, whose names (link_init, ...) clash with the main board's.
typedef enum {
    LINK_OK = 0,
    // the adapter's own status codes (link.c)
    LINK_E_UNKNOWN = 1, LINK_E_ARGS, LINK_E_SPACE, LINK_E_CRC, LINK_E_ORDER, LINK_E_FLASH,
    LINK_E_BUSY,             // compacting the store, or the banner/menu is up: ask again (link_retry.h does)
    // this end's
    LINK_E_UNPOWERED = 100,  // no 5 V on the port: no adapter, or the Amiga is off
    LINK_E_TIMEOUT,          // no READY: a busy adapter (mid-restart) or one without link firmware
    LINK_E_PROTOCOL,         // an answer that doesn't fit (wrong command echoed, bad length)
    LINK_E_BUSY_LOCAL,       // the other core holds the link (link_lock timed out)
    LINK_E_BUSY_MENU,        // still BUSY, the banner or boot menu up, after the wait (link_retry.h)
    LINK_E_PENDING,          // a non-blocking exchange not over yet (link_x_call): call again later; never a result
} link_status_t;
