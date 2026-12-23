#include "join_log.h"
#include <stdio.h>
#include <string.h>

const char *join_why_name(net_join_t why) {
    switch (why) {
    case NET_JOIN_NOT_FOUND:  return "not-found";
    case NET_JOIN_BAD_AUTH:   return "bad-auth";
    case NET_JOIN_FAILED:     return "failed";
    case NET_JOIN_NO_ADDRESS: return "no-address";
    case NET_JOIN_TIMEOUT:    return "timeout";
    default:                  return "error";
    }
}

const char *join_stage_name(net_join_stage_t stage) {
    switch (stage) {
    case NET_STAGE_AUTH:    return "auth";
    case NET_STAGE_KEYS:    return "keys";
    case NET_STAGE_ADDRESS: return "address";
    default:                return "air";
    }
}

void join_log_failed(join_log_t *l, const char *ssid, net_join_t why, net_join_stage_t stage, uint32_t now_ms) {
    if (why == NET_JOIN_OK) return;
    // Failures after a join that was never reported (the fallback, a server that did not answer): the same list goes on.
    if (l->n == 0) l->first_ms = now_ms;
    // The time online in between is not time spent getting online.
    else if (l->online) l->first_ms = now_ms - (l->online_ms - l->first_ms);
    l->online = false;
    if (l->n < UINT16_MAX) l->n++;
    join_log_net_t *e = NULL;
    for (int i = 0; i < l->n_nets; i++)
        if (strcmp(l->net[i].ssid, ssid) == 0) e = &l->net[i];
    if (!e) {
        if (l->n_nets >= CONFIG_NETS_MAX) return;
        e = &l->net[l->n_nets++];
        memset(e, 0, sizeof *e);
        snprintf(e->ssid, sizeof e->ssid, "%s", ssid);
    }
    if (e->n < UINT16_MAX) e->n++;
    e->why = (uint8_t)why;
    e->stage = (uint8_t)stage;
}

void join_log_page(join_log_t *l) { if (l->n) l->page = true; }

void join_log_joined(join_log_t *l, uint32_t now_ms) {
    if (!l->n || l->online) return;
    l->online = true;
    l->online_ms = now_ms;
}

void join_log_clear(join_log_t *l) { memset(l, 0, sizeof *l); }

int join_log_json(const join_log_t *l, char *out, size_t cap) {
    if (cap == 0) return 0;
    out[0] = '\0';
    if (!l->n || !l->online) return 0;
    size_t at = 0;
#define PUT(...) do { \
        const int k_ = snprintf(out + at, cap - at, __VA_ARGS__); \
        if (k_ < 0 || (size_t)k_ >= cap - at) { out[0] = '\0'; return 0; } \
        at += (size_t)k_; \
    } while (0)
    PUT("{\"n\":%u,\"s\":%lu,\"page\":%s,\"nets\":[", (unsigned)l->n,
        (unsigned long)((l->online_ms - l->first_ms) / 1000u), l->page ? "true" : "false");
    for (int i = 0; i < l->n_nets; i++) {
        const join_log_net_t *e = &l->net[i];
        PUT("%s{\"ssid\":\"", i ? "," : "");
        for (const char *p = e->ssid; *p; p++) PUT("%02x", (unsigned)(unsigned char)*p);
        PUT("\",\"n\":%u,\"why\":\"%s\",\"at\":\"%s\"}", (unsigned)e->n, join_why_name((net_join_t)e->why),
            join_stage_name((net_join_stage_t)e->stage));
    }
    PUT("]}");
#undef PUT
    return (int)at;
}
