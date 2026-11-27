#pragma once
// How long the main board keeps trying its saved Wi-Fi when the router lets it on but hands out no address
// (issue #20: "join <ssid> failed (4)", NET_JOIN_NO_ADDRESS, three rounds, then the setup page). Pure C, host-tested
// (test/test_patience.c); net_main.c acts on it.
//
// A round in which some saved network ended NO_ADDRESS (associated: the network is there and the password is right,
// DHCP is merely slow or busy) is not a reason to open the setup page: the board waits JP_BACKOFF (10, 30, then 60 s)
// and tries the saved networks again, for up to JP_WINDOW_MS from the first such round. Rounds that fail otherwise
// (wrong password, no network) keep the provisioning count (provisioning.h, three rounds), exactly as before. A
// main-board policy, not the floppy's: the floppy has its own Wi-Fi fallback (wifi_fallback.h) and is not changed.
#include <stdbool.h>
#include <stdint.h>

#define JP_WINDOW_MS (10u * 60u * 1000u)

typedef struct {
    bool active;      // a NO_ADDRESS round was seen since the last join
    uint32_t since;   // when the first one was
    uint8_t step;     // how many waits so far (the backoff's index)
} join_patience_t;

typedef struct {
    bool keep;        // keep trying the saved networks: no setup page for this round
    uint32_t wait_ms; // wait this long first
} jp_verdict_t;

// A join: patience starts over.
void jp_joined(join_patience_t *jp);
// A round in which every saved network failed; `no_address`: one of them ended NO_ADDRESS. `now`: ms since boot.
jp_verdict_t jp_round_failed(join_patience_t *jp, bool no_address, uint32_t now);
