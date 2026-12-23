#ifndef JOIN_LOG_H
#define JOIN_LOG_H
// The joins that failed since the server last heard from the board (operator 2026-12-23: a board beside its own
// router ended in setup mode a few times, and nothing said why -- the reason went to the USB log only). Kept in RAM
// (never flash: a write at power-on is a cut away from losing the networks, review I2), so a power cut before the
// board is online loses it. Sent once online as the status report's "joinFail", until a report is heard:
//   {"n":7,"s":131,"page":true,"nets":[{"ssid":"77617966617274","n":4,"why":"timeout","at":"keys"}]}
// n: failed attempts; s: seconds from the first failure to being online; page: the setup page was opened;
// nets: per network, how many, and the NEWEST failure's reason and how far that attempt got.
// "at" is what tells a router that never answered ("air") from one that let the board in but never finished the key
// exchange ("keys": AUTH and LINK, no KEYED -- bench 2026-11-15) and one that gave no address ("address").
//
// Pure C, core1 only.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "config_store.h"
#include "net_radio.h"   // net_join_t, net_join_stage_t: the header itself includes no SDK header

typedef struct {
    char     ssid[CONFIG_SSID_MAX + 1];
    uint16_t n;
    uint8_t  why;     // net_join_t
    uint8_t  stage;   // net_join_stage_t
} join_log_net_t;

typedef struct join_log {
    join_log_net_t net[CONFIG_NETS_MAX];
    int      n_nets;
    uint16_t n;          // every failed attempt, also of a network past the table
    bool     page;
    bool     online;     // joined since the first failure; `online_ms` holds when
    uint32_t first_ms, online_ms;
} join_log_t;

void join_log_failed(join_log_t *l, const char *ssid, net_join_t why, net_join_stage_t stage, uint32_t now_ms);
void join_log_page(join_log_t *l);                     // the setup page opened because of them
void join_log_joined(join_log_t *l, uint32_t now_ms);  // the first join after them counts
void join_log_clear(join_log_t *l);                    // a report carrying them was heard
// The JSON object into out (NUL-terminated). Its length; 0 when there is nothing to say or it does not fit.
int  join_log_json(const join_log_t *l, char *out, size_t cap);
const char *join_why_name(net_join_t why);
const char *join_stage_name(net_join_stage_t stage);
#endif
