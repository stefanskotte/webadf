// The adapters' own firmware over the link: see adapter_update.h.
#include "adapter_update.h"
#include "rom_psram.h"

#include <stdio.h>
#include <string.h>
#include "crc32.h"
#include "link_frames.h"

const char AU_MENU_WAIT[] = "busy: the Amiga is in the boot menu or ROM switch";

#define AU_REC_MAGIC 0x31465541u   // 'AUF1', little-endian

// The link's failures in the job's words (as rom_jobs.c rom_job_link_word says them: the web maps these).
static const char *link_word(link_status_t s) {
    switch (s) {
    case LINK_E_UNPOWERED: return "amiga off";
    case LINK_E_TIMEOUT: return "no answer";
    case LINK_E_ARGS: return "refused";
    case LINK_E_CRC: return AU_ERR_DAMAGED;
    case LINK_E_BUSY: return "busy: the adapter is busy, try again";
    case LINK_E_BUSY_MENU: return "busy: the Amiga is in the boot menu or ROM switch";
    case LINK_E_BUSY_LOCAL: return "busy";
    default: return "adapter error";
    }
}

// Failures of the moment that don't count towards AU_TRIES: the adapter or its menu busy, no answer, no power.
static bool counts(link_status_t s) {
    return !(s == LINK_E_BUSY || s == LINK_E_BUSY_MENU || s == LINK_E_BUSY_LOCAL || s == LINK_E_TIMEOUT ||
             s == LINK_E_UNPOWERED);
}

// src cut to cap - 1 bytes (a byte loop: src may be one of u's own strings)
static void copy(char *dst, size_t cap, const char *src) {
    if (!cap) return;
    size_t i = 0;
    for (; src && src[i] && i + 1 < cap; i++) dst[i] = src[i];
    dst[i] = 0;
}

static void note(const au_env_t *env, const char *fmt, int port, const char *what) {
    if (!env->note) return;
    char m[160];
    snprintf(m, sizeof m, fmt, 'A' + port, what);
    env->note(env->ctx, m);
}

// --- the record ---

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

#define REC_TARGET 4
#define REC_FROM   (REC_TARGET + FW_VERSION_MAX)
#define REC_WHY    (REC_FROM + LINK_PORTS * FW_VERSION_MAX)
#define REC_CRC    (REC_WHY + LINK_PORTS * AU_WHY_MAX)
_Static_assert(REC_CRC + 4 <= AU_REC_BYTES, "the record must fit its page");

void au_rec_encode(const au_rec_t *r, uint8_t out[AU_REC_BYTES]) {
    memset(out, 0xff, AU_REC_BYTES);
    memset(out, 0, REC_CRC);
    put32(out, AU_REC_MAGIC);
    memcpy(out + REC_TARGET, r->target, FW_VERSION_MAX);
    for (int p = 0; p < LINK_PORTS; p++) {
        memcpy(out + REC_FROM + p * FW_VERSION_MAX, r->from[p], FW_VERSION_MAX);
        memcpy(out + REC_WHY + p * AU_WHY_MAX, r->why[p], AU_WHY_MAX);
    }
    out[REC_TARGET + FW_VERSION_MAX - 1] = 0;
    for (int p = 0; p < LINK_PORTS; p++) {
        out[REC_FROM + p * FW_VERSION_MAX + FW_VERSION_MAX - 1] = 0;
        out[REC_WHY + p * AU_WHY_MAX + AU_WHY_MAX - 1] = 0;
    }
    put32(out + REC_CRC, crc32_update(0, out, REC_CRC));
}

static bool terminated(const uint8_t *s, size_t cap) { return memchr(s, 0, cap) != NULL; }

bool au_rec_decode(const uint8_t in[AU_REC_BYTES], au_rec_t *r) {
    memset(r, 0, sizeof *r);
    if (le32(in) != AU_REC_MAGIC || le32(in + REC_CRC) != crc32_update(0, in, REC_CRC)) return false;
    if (!terminated(in + REC_TARGET, FW_VERSION_MAX)) return false;
    for (int p = 0; p < LINK_PORTS; p++)
        if (!terminated(in + REC_FROM + p * FW_VERSION_MAX, FW_VERSION_MAX) ||
            !terminated(in + REC_WHY + p * AU_WHY_MAX, AU_WHY_MAX))
            return false;
    memcpy(r->target, in + REC_TARGET, FW_VERSION_MAX);
    for (int p = 0; p < LINK_PORTS; p++) {
        memcpy(r->from[p], in + REC_FROM + p * FW_VERSION_MAX, FW_VERSION_MAX);
        memcpy(r->why[p], in + REC_WHY + p * AU_WHY_MAX, AU_WHY_MAX);
    }
    return true;
}

// --- the states ---

void au_init(au_t *u, const char *target, const au_rec_t *saved) {
    memset(u, 0, sizeof *u);
    u->target = target;
    if (saved && !strcmp(saved->target, target)) u->rec = *saved;
    else copy(u->rec.target, sizeof u->rec.target, target);
}

static void rec_clear(au_t *u, int p) {
    if (!u->rec.from[p][0] && !u->rec.why[p][0]) return;
    u->rec.from[p][0] = 0;
    u->rec.why[p][0] = 0;
    u->rec_dirty = true;
}

// The version of this HELLO into ver ("" unknown); what it is to the board (CURRENT, NEEDS_SWD, FAILED or DUE).
static au_kind_t classify(const au_t *u, int p, const link_hello_t *h, char ver[FW_VERSION_MAX]) {
    if (!fw_adapter_version(h->fw, ver, FW_VERSION_MAX)) ver[0] = 0;
    if (ver[0] && !strcmp(ver, u->target)) return AU_CURRENT;
    if (h->proto < LINK_PROTO_FW || (h->fw_known && h->fw_slot == 3)) return AU_NEEDS_SWD;
    if (u->port[p].no_fw && !strcmp(u->port[p].ver, ver)) return AU_NEEDS_SWD;
    if (u->rec.from[p][0] && !strcmp(u->rec.from[p], ver)) return AU_FAILED;
    return AU_DUE;
}

static const char *fail_hard(au_t *u, int p, const char *why);

void au_observe(au_t *u, const rom_board_t *b, uint32_t now) {
    (void)now;
    for (int p = 0; p < LINK_PORTS; p++) {
        const rom_port_t *r = &b->port[p];
        au_port_t *q = &u->port[p];
        if (!r->powered) {   // no adapter, or the Amiga switched off: it starts over when it is back
            memset(q, 0, sizeof *q);
            continue;
        }
        if (r->hello_st != LINK_OK) continue;   // the state as it was
        char ver[FW_VERSION_MAX];
        au_kind_t k = classify(u, p, &r->hello, ver);
        bool same = !strcmp(ver, q->ver);
        if (!same) { q->tries = q->backoffs = 0; q->retry = q->no_fw = false; }   // another adapter, or updated
        copy(q->ver, sizeof q->ver, ver);
        q->proto = r->hello.proto;
        q->phase = r->hello.phase;
        if (k == AU_CURRENT) { q->tries = q->backoffs = 0; q->retry = false; rec_clear(u, p); }
        if (k == AU_FAILED) copy(q->why, sizeof q->why, u->rec.why[p]);
        if (k == AU_DUE && same && q->kind == AU_STAGED) {
            // staged by this board: still waiting for the power-on, or taken and come back (reverted: for good)
            if (r->hello.fw_staged) continue;
            if (r->hello.fw_reverted) { fail_hard(u, p, AU_ERR_REVERTED); continue; }
        }
        q->kind = k;
    }
}

int au_begin(au_t *u, uint32_t now, int ports[LINK_PORTS]) {
    int n = 0;
    for (int p = LINK_PORTS - 1; p >= 0; p--) {   // B first
        au_port_t *q = &u->port[p];
        if (q->kind != AU_DUE || q->proto < LINK_PROTO_STAGE || q->phase != 0 ||
            (q->retry && (int32_t)(now - q->retry_at) < 0))
            continue;
        q->kind = AU_UPDATING;
        q->pct = 0;
        ports[n++] = p;
    }
    return n;
}

void au_state_text(const au_t *u, int port, char *out, size_t cap) {
    const au_port_t *q = &u->port[port];
    switch (q->kind) {
    case AU_CURRENT: snprintf(out, cap, "current"); break;
    case AU_DUE: snprintf(out, cap, "due"); break;
    case AU_UPDATING: snprintf(out, cap, "updating %u%%", q->pct); break;
    case AU_STAGED: snprintf(out, cap, "staged %s", u->target); break;
    case AU_FAILED: snprintf(out, cap, "failed: %s", q->why[0] ? q->why : "?"); break;
    case AU_NEEDS_SWD: snprintf(out, cap, AU_ERR_SWD); break;
    default: if (cap) out[0] = 0;
    }
}

// --- the update ---

// This version fails on this adapter for good: saved, not tried again by itself.
static const char *fail_hard(au_t *u, int p, const char *why) {
    au_port_t *q = &u->port[p];
    q->kind = AU_FAILED;
    copy(q->why, sizeof q->why, why);
    copy(u->rec.target, sizeof u->rec.target, u->target);
    copy(u->rec.from[p], sizeof u->rec.from[p], q->ver[0] ? q->ver : "?");
    copy(u->rec.why[p], sizeof u->rec.why[p], why);
    u->rec_dirty = true;
    q->tries = q->backoffs = 0;
    q->retry = false;
    return why;
}

// A failure of the moment: tried again later (AU_RETRY_MS, doubling); one that counts, AU_TRIES in a row, for good.
static const char *fail_soft(au_t *u, const au_env_t *env, int p, link_status_t s) {
    au_port_t *q = &u->port[p];
    const char *why = link_word(s);
    if (counts(s) && ++q->tries >= AU_TRIES) return fail_hard(u, p, why);
    uint32_t wait = AU_RETRY_MS;
    for (int i = 0; i < q->backoffs && wait < AU_RETRY_MAX_MS; i++) wait *= 2;
    if (wait > AU_RETRY_MAX_MS) wait = AU_RETRY_MAX_MS;
    if (q->backoffs < 255) q->backoffs++;
    q->retry = true;
    q->retry_at = env->now(env->ctx) + wait;
    q->kind = AU_DUE;
    return why;
}

// Staging met the banner, the start-up check or the menu (BUSY, not waited for): given up there, the link freed for the
// menu's fetch and pages; tried again AU_MENU_RETRY_MS later (and only once HELLO's phase is 0). Not a failure.
static const char *menu_retry(au_t *u, const au_env_t *env, int p) {
    au_port_t *q = &u->port[p];
    q->kind = AU_DUE;
    q->retry = true;
    q->retry_at = env->now(env->ctx) + AU_MENU_RETRY_MS;
    return AU_MENU_WAIT;
}

static void set_pct(au_port_t *q, const au_env_t *env, int p, uint8_t pct) {
    q->pct = pct;
    if (env->progress) env->progress(env->ctx, p, pct);
}

// FW_INFO's answer (proto 7): is this board's image staged (or staged and reverted) in the idle slot? 1 staged, 2
// reverted, 0 neither (another image, none).
static int staged_ours(const au_env_t *env, const uint8_t *a, size_t got) {
    if (got < 37 || (a[0] != 1 && a[0] != 2)) return 0;
    uint32_t size = a[1] | a[2] << 8 | a[3] << 16 | (uint32_t)a[4] << 24;
    if (size != env->len || memcmp(a + 5, env->sha256, 32)) return 0;
    return a[0];
}

// The run's phases, per port (r->k): HELLO; FW_INFO (an image staged or reverted there); FW_BEGIN, FW_DATA..., FW_END
// (and HELLO after an FW_END's 6, the job's); FW_BOOT; the new firmware's HELLO every AU_HELLO_MS.
enum { S_HELLO, S_INFO, S_BEGIN, S_DATA, S_END, S_END_CHECK, S_BOOT, S_WAIT_NEW };

static void unlock(const au_env_t *env, au_run_t *r) {
    r->want_lock = false;
    if (r->locked) { env->unlock(env->ctx); r->locked = false; }
}

// A frame met BUSY (env->call's LINK_E_BUSY_MENU, LINK_E_BUSY_LOCAL): true when it is to be tried again (a timer set),
// false with *s final. The job waits for the banner or the menu AU_JOB_BUSY_MS a frame, one try a second; the automatic
// staging not at all (AU_MENU_WAIT: s stays LINK_E_BUSY_MENU); a romnet session a few ms (link_retry.h).
static bool busy_again(const au_env_t *env, au_run_t *r, link_status_t *s) {
    if (*s != LINK_E_BUSY_MENU && *s != LINK_E_BUSY_LOCAL) return false;
    uint32_t wait;
    link_status_t f = link_busy_next(&r->busy, *s == LINK_E_BUSY_LOCAL ? LINK_HELD_SESSION : LINK_HELD_MENU,
                                     r->forced ? AU_JOB_BUSY_MS : 0, &wait);
    if (f) {
        if (f == LINK_E_BUSY && *s == LINK_E_BUSY_LOCAL) f = LINK_E_BUSY;   // (a session that never ended)
        *s = f;
        memset(&r->busy, 0, sizeof r->busy);
        return false;
    }
    r->waiting = true;
    r->at = env->now(env->ctx) + wait;
    return true;
}

// The port's outcome: the next port, or the run's end (the rest wait for the next pass, or job).
static bool port_done(au_t *u, const au_env_t *env, au_run_t *r, const char *why, const char **out) {
    unlock(env, r);
    int p = r->ports[r->k];
    memset(&r->busy, 0, sizeof r->busy);
    r->waiting = false;
    if (why) {
        if (why == AU_MENU_WAIT) note(env, "adapter %c: %s: waiting for the boot menu to close", p, "staging given up");
        else note(env, "adapter %c: firmware update failed: %s", p, why);
        for (int j = r->k + 1; j < r->n; j++)
            if (u->port[r->ports[j]].kind == AU_UPDATING) u->port[r->ports[j]].kind = AU_DUE;
        r->k = r->n;
        *out = why;
        return true;
    }
    r->phase = S_HELLO;
    r->begun = false;
    if (++r->k < r->n) return false;
    *out = NULL;
    return true;
}

// The upload ended (FW_END answered, or it failed on the way): what that means for this port. NULL: on (staged, or the
// job's FW_BOOT next), else the port's outcome.
static const char *upload_end(au_t *u, const au_env_t *env, au_run_t *r, int p, link_status_t s, bool *on) {
    au_port_t *q = &u->port[p];
    *on = false;
    if (s == LINK_E_UNKNOWN) { q->kind = AU_NEEDS_SWD; q->no_fw = true; return AU_ERR_SWD; }
    if (s == LINK_E_SPACE || s == LINK_E_ARGS) return fail_hard(u, p, AU_ERR_REFUSED);
    if (s == LINK_E_BUSY_MENU && !r->forced) return menu_retry(u, env, p);
    if (s) return fail_soft(u, env, p, s);
    set_pct(q, env, p, 100);
    if (!r->forced) {   // staged: the adapter takes it at its next power-on, by itself
        q->kind = AU_STAGED;
        q->tries = q->backoffs = 0;
        q->retry = false;
        note(env, "adapter %c: %s: staged (taken at the next power-on)", p, u->target);
        return NULL;
    }
    *on = true;
    q->kind = AU_UPDATING;
    q->pct = 100;
    r->phase = S_BOOT;
    return NULL;
}

void au_run_begin(au_run_t *r, const int *ports, int n, bool forced) {
    memset(r, 0, sizeof *r);
    for (int k = 0; k < n && k < LINK_PORTS; k++) r->ports[k] = ports[k];
    r->n = n < LINK_PORTS ? n : LINK_PORTS;
    r->forced = forced;
    r->phase = S_HELLO;
}

bool au_run_wait(const au_run_t *r, uint32_t *at) {
    if (r->waiting && at) *at = r->at;
    return r->waiting;
}

// The job's look (au_job_begin): one port's HELLO a step. False: more to do (or its answer not in yet); true: over --
// with the ports behind made the run's (*why untouched: go on), or none (*out the run's end: NULL all current, else why).
static bool job_ask_step(au_t *u, const au_env_t *env, au_run_t *r, const char **out) {
    int p = r->ask[r->ai];
    link_hello_t h;
    link_status_t s = env->hello(env->ctx, p, &h);
    if (s == LINK_E_PENDING) return false;
    bool all = r->nask > 1;   // (no port named: every adapter)
    if (s == LINK_E_UNPOWERED && all) {
        // no adapter on that port (a 16-bit board's other one)
    } else if (s) {
        r->asking = false; r->n = 0; r->k = 0;   // one that can't be asked: nothing done
        *out = link_word(s);
        return true;
    } else {
        r->ask_last = NULL;
        char ver[FW_VERSION_MAX];
        rec_clear(u, p);   // the job asks: what failed before is tried again
        u->port[p].no_fw = false;
        au_kind_t k = classify(u, p, &h, ver);
        copy(u->port[p].ver, sizeof u->port[p].ver, ver);
        if (k == AU_CURRENT) u->port[p].kind = AU_CURRENT;
        else { u->port[p].tries = 0; u->port[p].retry = false; r->ports[r->n++] = p; }
    }
    if (++r->ai < r->nask) return false;
    r->asking = false;
    r->k = 0;
    if (!r->n) { *out = r->ask_last; return true; }   // none powered or answering: why; else all current already: done
    return false;
}

bool au_run_step(au_t *u, const au_env_t *env, au_run_t *r, const char **why) {
    if (r->asking) {
        const char *out = NULL;
        if (job_ask_step(u, env, r, &out)) { *why = out; return true; }
        return false;
    }
    if (r->k >= r->n) { *why = NULL; return true; }
    if (r->waiting && (int32_t)(env->now(env->ctx) - r->at) < 0) return false;
    r->waiting = false;
    if (r->want_lock && !r->locked) {
        if (!env->lock(env->ctx)) return false;   // the other core holds the link: next step
        r->locked = true;
        r->want_lock = false;
    }
    int p = r->ports[r->k];
    au_port_t *q = &u->port[p];
    static ROM_PSRAM_COMBO("aureq") uint8_t req[LINK_UPLOAD_FRAME];   // (built before each send)
    link_status_t s;
    switch (r->phase) {
    case S_HELLO: {
        link_hello_t h;
        if ((s = env->hello(env->ctx, p, &h)) == LINK_E_PENDING) return false;
        if (s) return port_done(u, env, r, fail_soft(u, env, p, s), why);
        char ver[FW_VERSION_MAX];
        au_kind_t k = classify(u, p, &h, ver);
        copy(q->ver, sizeof q->ver, ver);
        if (k == AU_CURRENT) { q->kind = AU_CURRENT; rec_clear(u, p); return port_done(u, env, r, NULL, why); }
        if (k == AU_NEEDS_SWD) { q->kind = AU_NEEDS_SWD; return port_done(u, env, r, AU_ERR_SWD, why); }
        if (k == AU_FAILED && !r->forced) {
            q->kind = AU_FAILED;
            copy(q->why, sizeof q->why, u->rec.why[p]);
            return port_done(u, env, r, q->why, why);
        }
        bool stage = h.proto >= LINK_PROTO_STAGE;
        if (!stage && !r->forced) { q->kind = AU_DUE; return port_done(u, env, r, NULL, why); }   // no staging: the job only
        r->want_lock = true;   // (taken at the next step's start: nothing goes before it)
        if (stage && (h.fw_staged || h.fw_reverted)) { r->phase = S_INFO; return false; }
        note(env, "adapter %c: firmware %s: uploading the new one", p, ver[0] ? ver : "(unknown)");
        r->phase = S_BEGIN;
        return false;
    }
    case S_INFO: {
        uint8_t a[38];   // (and the attempts used: not needed here)
        size_t got = 0;
        req[0] = 0x17;
        s = env->call(env->ctx, p, req, 1, a, sizeof a, &got);
        if (s == LINK_E_PENDING) return false;
        if (busy_again(env, r, &s)) return false;
        if (s == LINK_E_BUSY_MENU && !r->forced) return port_done(u, env, r, menu_retry(u, env, p), why);
        if (s) return port_done(u, env, r, fail_soft(u, env, p, s), why);
        int mine = staged_ours(env, a, got);
        if (mine == 2 && !r->forced) return port_done(u, env, r, fail_hard(u, p, AU_ERR_REVERTED), why);
        if (mine == 1) {   // staged already: no upload
            bool on;
            const char *w = upload_end(u, env, r, p, LINK_OK, &on);
            return on ? false : port_done(u, env, r, w, why);
        }
        note(env, "adapter %c: firmware %s: uploading the new one", p, q->ver[0] ? q->ver : "(unknown)");
        r->phase = S_BEGIN;
        return false;
    }
    case S_BEGIN: case S_DATA: case S_END: {
        if (r->phase == S_BEGIN && !r->begun) {
            r->begun = true;
            q->kind = AU_UPDATING;
            set_pct(q, env, p, 0);
        }
        size_t n;
        uint32_t piece = 0;
        uint8_t ans[8];
        size_t got = 0;
        if (r->phase == S_BEGIN) {
            n = link_frame_fw_begin(req, env->len, env->sha256);
        } else if (r->phase == S_DATA) {
            piece = env->len - r->pos < LINK_UPLOAD_BLOCK ? env->len - r->pos : LINK_UPLOAD_BLOCK;
            n = link_frame_fw_data(req, r->pos, env->img + r->pos, piece);
        } else {
            req[0] = 0x15;   // FW_END: the SHA-256 over the adapter's flash; proto 7: and staged
            n = 1;
        }
        s = env->call(env->ctx, p, req, n, r->phase == S_DATA ? NULL : ans, r->phase == S_DATA ? 0 : sizeof ans, &got);
        if (s == LINK_E_PENDING) return false;
        if (busy_again(env, r, &s)) return false;
        memset(&r->busy, 0, sizeof r->busy);
        if (!s && r->phase == S_BEGIN) { r->phase = S_DATA; r->pos = 0; return false; }
        if (!s && r->phase == S_DATA) {
            r->pos += piece;
            uint8_t pct = (uint8_t)((uint64_t)r->pos * 100 / env->len);
            if (pct / 10 != q->pct / 10) set_pct(q, env, p, pct);
            if (r->pos >= env->len) r->phase = S_END;
            return false;
        }
        if (s == LINK_E_FLASH && r->phase == S_END && r->forced) {
            // FW_END's 6: either its staged marker didn't program (the image is there: HELLO's bit 3, FW_BOOT starts
            // it) or the copy of its first sector failed (no image: a flash failure, as anywhere else): HELLO says
            r->phase = S_END_CHECK;
            return false;
        }
        bool on;
        const char *w = upload_end(u, env, r, p, s, &on);
        return on ? false : port_done(u, env, r, w, why);
    }
    case S_END_CHECK: {
        link_hello_t h;
        if ((s = env->hello(env->ctx, p, &h)) == LINK_E_PENDING) return false;
        s = s == LINK_OK && h.fw_known && h.fw_ready ? LINK_OK : LINK_E_FLASH;
        bool on;
        const char *w = upload_end(u, env, r, p, s, &on);
        return on ? false : port_done(u, env, r, w, why);
    }
    case S_BOOT: {
        req[0] = 0x16;   // FW_BOOT: answered, then the adapter restarts into the idle slot on trial
        s = env->call(env->ctx, p, req, 1, NULL, 0, NULL);
        if (s == LINK_E_PENDING) return false;
        if (busy_again(env, r, &s)) return false;
        unlock(env, r);
        if (s == LINK_E_UNKNOWN) { q->kind = AU_NEEDS_SWD; q->no_fw = true; return port_done(u, env, r, AU_ERR_SWD, why); }
        // a lost answer (no READY, garbled) may still have restarted it: the HELLOs below tell
        if (s && s != LINK_E_TIMEOUT && s != LINK_E_PROTOCOL) return port_done(u, env, r, fail_soft(u, env, p, s), why);
        note(env, "adapter %c: %s: waiting for the new firmware", p, "restarted");
        r->t0 = env->now(env->ctx);
        r->seen_new = r->stayed = false;   // stayed: the last answer was the old firmware, not gone yet
        r->phase = S_WAIT_NEW;
        r->waiting = true;
        r->at = r->t0 + AU_HELLO_MS;
        return false;
    }
    case S_WAIT_NEW: {
        // The new firmware's HELLO: its first one answered makes it keep itself; then no longer on trial.
        link_hello_t h;
        link_status_t hs = env->hello(env->ctx, p, &h);
        if (hs == LINK_E_PENDING) return false;
        if (!hs) {
            char v[FW_VERSION_MAX];
            if (!fw_adapter_version(h.fw, v, sizeof v)) v[0] = 0;
            if (!strcmp(v, u->target)) {
                r->seen_new = true;
                if (h.fw_known && !h.fw_trial) {
                    q->kind = AU_CURRENT;
                    copy(q->ver, sizeof q->ver, v);
                    q->tries = q->backoffs = 0;
                    q->retry = false;
                    rec_clear(u, p);
                    note(env, "adapter %c: firmware %s: kept", p, v);
                    return port_done(u, env, r, NULL, why);
                }
                // on trial: it buys from its main loop, at once
            } else if (h.fw_known && h.fw_ready) {
                // the old firmware with its image still waiting (FW_BOOT keeps HELLO's bit 3 up): it hasn't gone yet
                // (FW_BOOT's 2 s fallback)
                r->stayed = true;
            } else {
                // without: it went and came back on the old slot (the boot ROM's revert)
                return port_done(u, env, r, fail_hard(u, p, AU_ERR_REVERTED), why);
            }
        } else {
            r->stayed = false;   // restarting (or gone)
        }
        uint32_t t = env->now(env->ctx);
        if (t - r->t0 >= AU_BOOT_WAIT_MS)
            return port_done(u, env, r,
                             fail_hard(u, p, r->seen_new ? AU_ERR_NOT_KEPT : r->stayed ? AU_ERR_NO_GO : AU_ERR_NO_ANSWER),
                             why);
        r->waiting = true;
        r->at = t + AU_HELLO_MS;
        return false;
    }
    }
    return port_done(u, env, r, "adapter error", why);
}

void au_run_cancel(au_t *u, const au_env_t *env, au_run_t *r) {
    unlock(env, r);
    for (int k = r->k; k < r->n; k++)
        if (u->port[r->ports[k]].kind == AU_UPDATING) u->port[r->ports[k]].kind = AU_DUE;
    r->k = r->n;
    r->waiting = false;
}

// A run stepped to its end, its waits slept through.
static const char *run_to_end(au_t *u, const au_env_t *env, au_run_t *r) {
    const char *why = NULL;
    for (;;) {
        uint32_t at;
        if (au_run_wait(r, &at)) {
            int32_t left = (int32_t)(at - env->now(env->ctx));
            if (left > 0) env->sleep(env->ctx, (uint32_t)left);
        }
        if (au_run_step(u, env, r, &why)) return why;
    }
}

const char *au_run(au_t *u, const au_env_t *env, const int *ports, int n, bool forced) {
    static ROM_PSRAM_COMBO("aurun") au_run_t r;   // (au_run_begin clears it)
    au_run_begin(&r, ports, n, forced);
    return run_to_end(u, env, &r);
}

bool au_job_begin(au_t *u, const au_env_t *env, au_run_t *r, int port, const char **why) {
    (void)env;
    if (port >= LINK_PORTS) { *why = "adapter error"; return false; }
    au_run_begin(r, NULL, 0, true);
    r->asking = true;
    r->ask_last = "amiga off";
    for (int p = LINK_PORTS - 1; p >= 0; p--)   // B first
        if (port < 0 || p == port) r->ask[r->nask++] = p;
    (void)u;
    return true;
}

const char *au_job(au_t *u, const au_env_t *env, int port) {
    static ROM_PSRAM_COMBO("aujob") au_run_t r;   // (au_run_begin clears it)
    const char *why;
    if (!au_job_begin(u, env, &r, port, &why)) return why;
    return run_to_end(u, env, &r);
}
