#ifndef STATUS_PACE_H
#define STATUS_PACE_H
// The combined board's status before a poll (WF_ROM_HOST, main.c). The floppy's status heartbeat (Item 4) runs after
// the poll, and a poll cut short `continue`s past it. On the combined board the ROM host's watch cuts the held poll
// whenever the `rom` object differs from the one last sent, and that object only goes out in a status: a status lost to
// the cut kept the next poll's watch cutting it again (every ~5 s), so neither the `rom` object nor the 60 s heartbeat
// ever went out (review 2026-12-02, HIGH 1). So, before a poll, a pass whose status is owed (the `rom` object), or due
// (the period passed), sends it instead of polling (the pass's Item 4 does).
//
// A status that fails is tried again before a poll only after a backoff (STATUS_PACE_FIRST_MS doubling to
// STATUS_PACE_CAP_MS), and the polls go on meanwhile (their own backoff covers a server that is down): never a pass
// that sends nothing but a failing status, round and round. Item 4 still tries after each poll, as it always did.
// Pure: host-tested (test_status_pace.c).
#include <stdbool.h>
#include <stdint.h>

#define STATUS_PACE_FIRST_MS 1000u
#define STATUS_PACE_CAP_MS   60000u

typedef struct {
    uint32_t at;        // a failed status: not tried before a poll until then
    uint32_t backoff;   // 0: the last one went (or none failed yet)
} status_pace_t;

static inline void status_pace_init(status_pace_t *p) {
    p->at = 0;
    p->backoff = 0;
}

// Before a poll: is a status to go first? owed: a report owed (the `rom` object); last_ms: the last status that went.
static inline bool status_pace_due(const status_pace_t *p, bool owed, uint32_t now, uint32_t last_ms, uint32_t period) {
    if (!owed && (uint32_t)(now - last_ms) < period) return false;
    return p->backoff == 0 || (int32_t)(now - p->at) >= 0;
}

// After that pass's status: sent or not.
static inline void status_pace_result(status_pace_t *p, bool sent, uint32_t now) {
    if (sent) {
        p->backoff = 0;
        return;
    }
    p->backoff = p->backoff == 0 ? STATUS_PACE_FIRST_MS
               : p->backoff >= STATUS_PACE_CAP_MS / 2 ? STATUS_PACE_CAP_MS : p->backoff * 2;
    p->at = now + p->backoff;
}

#endif
