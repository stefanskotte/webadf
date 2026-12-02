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

// FW_INFO (proto 7): is this board's image staged (or staged and reverted) in the idle slot? 1 staged, 2 reverted, 0
// neither (another image, none); <0 the link's failure (-status).
static int staged_ours(const au_env_t *env, int p, uint32_t busy_ms) {
    uint8_t a[38];   // (and the attempts used: not needed here)
    size_t got = 0;
    uint8_t req = 0x17;
    link_status_t s = env->call(env->ctx, p, &req, 1, a, sizeof a, &got, busy_ms);
    if (s) return -(int)s;
    if (got < 37 || (a[0] != 1 && a[0] != 2)) return 0;
    uint32_t size = a[1] | a[2] << 8 | a[3] << 16 | (uint32_t)a[4] << 24;
    if (size != env->len || memcmp(a + 5, env->sha256, 32)) return 0;
    return a[0];
}

// The upload: FW_BEGIN, FW_DATA, FW_END, under the lock (held by the caller), each frame waiting busy_ms at most for the
// banner or menu. LINK_OK, or the status that ended it.
static link_status_t upload(au_t *u, const au_env_t *env, int p, uint32_t busy_ms) {
    au_port_t *q = &u->port[p];
    static ROM_PSRAM_COMBO("aureq") uint8_t req[LINK_UPLOAD_FRAME];   // (built before each send)
    uint8_t ans[8];
    size_t got;
    q->kind = AU_UPDATING;
    set_pct(q, env, p, 0);
    link_status_t s = env->call(env->ctx, p, req, link_frame_fw_begin(req, env->len, env->sha256), ans, sizeof ans, &got,
                                busy_ms);
    if (s) return s;
    for (uint32_t pos = 0; pos < env->len; pos += LINK_UPLOAD_BLOCK) {
        uint32_t n = env->len - pos < LINK_UPLOAD_BLOCK ? env->len - pos : LINK_UPLOAD_BLOCK;
        if ((s = env->call(env->ctx, p, req, link_frame_fw_data(req, pos, env->img + pos, n), NULL, 0, NULL, busy_ms)))
            return s;
        uint8_t pct = (uint8_t)((uint64_t)(pos + n) * 100 / env->len);
        if (pct / 10 != q->pct / 10) set_pct(q, env, p, pct);
    }
    req[0] = 0x15;   // FW_END: the SHA-256 over the adapter's flash; proto 7: and staged
    return env->call(env->ctx, p, req, 1, NULL, 0, NULL, busy_ms);
}

// One adapter, whole. Expects the lock not held.
static const char *run_port(au_t *u, const au_env_t *env, int p, bool forced) {
    au_port_t *q = &u->port[p];
    link_hello_t h;
    link_status_t s = env->hello(env->ctx, p, &h);
    if (s) return fail_soft(u, env, p, s);
    char ver[FW_VERSION_MAX];
    au_kind_t k = classify(u, p, &h, ver);
    copy(q->ver, sizeof q->ver, ver);
    if (k == AU_CURRENT) { q->kind = AU_CURRENT; rec_clear(u, p); return NULL; }
    if (k == AU_NEEDS_SWD) { q->kind = AU_NEEDS_SWD; return AU_ERR_SWD; }
    if (k == AU_FAILED && !forced) { q->kind = AU_FAILED; copy(q->why, sizeof q->why, u->rec.why[p]); return q->why; }
    bool stage = h.proto >= LINK_PROTO_STAGE;
    if (!stage && !forced) { q->kind = AU_DUE; return NULL; }   // no staging: the job only

    env->lock(env->ctx);
    int mine = 0;
    if (stage && (h.fw_staged || h.fw_reverted)) {
        mine = staged_ours(env, p, forced ? AU_JOB_BUSY_MS : 0);
        if (mine == -(int)LINK_E_BUSY_MENU && !forced) { env->unlock(env->ctx); return menu_retry(u, env, p); }
        if (mine < 0) { env->unlock(env->ctx); return fail_soft(u, env, p, (link_status_t)-mine); }
        if (mine == 2 && !forced) { env->unlock(env->ctx); return fail_hard(u, p, AU_ERR_REVERTED); }
    }
    if (mine != 1) {
        note(env, "adapter %c: firmware %s: uploading the new one", p, ver[0] ? ver : "(unknown)");
        s = upload(u, env, p, forced ? AU_JOB_BUSY_MS : 0);
        if (s == LINK_E_FLASH && forced) {
            // FW_END's 6: either its staged marker didn't program (the image is there: HELLO's bit 3, FW_BOOT starts
            // it) or the copy of its first sector failed (no image: a flash failure, as anywhere else)
            link_hello_t r;
            if (env->hello(env->ctx, p, &r) == LINK_OK && r.fw_known && r.fw_ready) s = LINK_OK;
        }
        if (s == LINK_E_UNKNOWN) { env->unlock(env->ctx); q->kind = AU_NEEDS_SWD; q->no_fw = true; return AU_ERR_SWD; }
        if (s == LINK_E_SPACE || s == LINK_E_ARGS) { env->unlock(env->ctx); return fail_hard(u, p, AU_ERR_REFUSED); }
        if (s == LINK_E_BUSY_MENU && !forced) { env->unlock(env->ctx); return menu_retry(u, env, p); }
        if (s) { env->unlock(env->ctx); return fail_soft(u, env, p, s); }
        set_pct(q, env, p, 100);
    }
    if (!forced) {   // staged: the adapter takes it at its next power-on, by itself
        env->unlock(env->ctx);
        q->kind = AU_STAGED;
        q->tries = q->backoffs = 0;
        q->retry = false;
        note(env, "adapter %c: %s: staged (taken at the next power-on)", p, u->target);
        return NULL;
    }
    uint8_t req = 0x16;   // FW_BOOT: answered, then the adapter restarts into the idle slot on trial
    q->kind = AU_UPDATING;
    q->pct = 100;
    s = env->call(env->ctx, p, &req, 1, NULL, 0, NULL, AU_JOB_BUSY_MS);
    env->unlock(env->ctx);
    if (s == LINK_E_UNKNOWN) { q->kind = AU_NEEDS_SWD; q->no_fw = true; return AU_ERR_SWD; }
    // a lost answer (no READY, garbled) may still have restarted it: the HELLOs below tell
    if (s && s != LINK_E_TIMEOUT && s != LINK_E_PROTOCOL) return fail_soft(u, env, p, s);
    note(env, "adapter %c: %s: waiting for the new firmware", p, "restarted");

    // The new firmware's HELLO: its first one answered makes it keep itself; then no longer on trial.
    uint32_t t0 = env->now(env->ctx);
    bool seen_new = false, stayed = false;   // stayed: the last answer was the old firmware, not gone yet
    while (env->now(env->ctx) - t0 < AU_BOOT_WAIT_MS) {
        env->sleep(env->ctx, AU_HELLO_MS);
        link_hello_t n;
        if (env->hello(env->ctx, p, &n)) { stayed = false; continue; }   // restarting (or gone)
        char v[FW_VERSION_MAX];
        if (!fw_adapter_version(n.fw, v, sizeof v)) v[0] = 0;
        if (!strcmp(v, u->target)) {
            seen_new = true;
            if (n.fw_known && !n.fw_trial) {
                q->kind = AU_CURRENT;
                copy(q->ver, sizeof q->ver, v);
                q->tries = q->backoffs = 0;
                q->retry = false;
                rec_clear(u, p);
                note(env, "adapter %c: firmware %s: kept", p, v);
                return NULL;
            }
            continue;   // on trial: it buys from its main loop, at once
        }
        // the old firmware: with its image still waiting (FW_BOOT keeps HELLO's bit 3 up) it hasn't gone yet (FW_BOOT's
        // 2 s fallback); without, it went and came back on the old slot (the boot ROM's revert)
        if (n.fw_known && n.fw_ready) { stayed = true; continue; }
        return fail_hard(u, p, AU_ERR_REVERTED);
    }
    return fail_hard(u, p, seen_new ? AU_ERR_NOT_KEPT : stayed ? AU_ERR_NO_GO : AU_ERR_NO_ANSWER);
}

const char *au_run(au_t *u, const au_env_t *env, const int *ports, int n, bool forced) {
    for (int k = 0; k < n; k++) {
        const char *why = run_port(u, env, ports[k], forced);
        if (why == AU_MENU_WAIT) {
            note(env, "adapter %c: %s: waiting for the boot menu to close", ports[k], "staging given up");
            for (int j = k + 1; j < n; j++)
                if (u->port[ports[j]].kind == AU_UPDATING) u->port[ports[j]].kind = AU_DUE;
            return why;
        }
        if (why) {
            note(env, "adapter %c: firmware update failed: %s", ports[k], why);
            for (int j = k + 1; j < n; j++)   // the rest wait for the next pass (or job)
                if (u->port[ports[j]].kind == AU_UPDATING) u->port[ports[j]].kind = AU_DUE;
            return why;
        }
    }
    return NULL;
}

const char *au_job(au_t *u, const au_env_t *env, int port) {
    int ports[LINK_PORTS], n = 0;
    const char *last = "amiga off";
    for (int p = LINK_PORTS - 1; p >= 0; p--) {   // B first
        if (port >= 0 && p != port) continue;
        link_hello_t h;
        link_status_t s = env->hello(env->ctx, p, &h);
        if (s == LINK_E_UNPOWERED && port < 0) continue;   // no adapter on that port (a 16-bit board's other one)
        if (s) return link_word(s);   // one that can't be asked: nothing done
        last = NULL;
        char ver[FW_VERSION_MAX];
        rec_clear(u, p);   // the job asks: what failed before is tried again
        u->port[p].no_fw = false;
        au_kind_t k = classify(u, p, &h, ver);
        copy(u->port[p].ver, sizeof u->port[p].ver, ver);
        if (k == AU_CURRENT) { u->port[p].kind = AU_CURRENT; continue; }
        u->port[p].tries = 0;
        u->port[p].retry = false;
        ports[n++] = p;
    }
    if (!n) return last;   // none powered or answering: why; else all current already: done
    return au_run(u, env, ports, n, true);
}
