// Runs webadf's ROM jobs on the adapters: see rom_jobs.h.
#include "rom_jobs.h"

#include <stdio.h>
#include <string.h>
#include "crc32.h"
#include "json_scan.h"
#include "sha256.h"

// The error words the web shows (src/lib/rom/board.ts stores them as the job's error).
#define ERR_BAD_JOB    "bad job"           // kind or args don't fit the wire contract
#define ERR_NO_MEMORY  "no memory"         // no image buffer (PSRAM missing)
#define ERR_DOWNLOAD   "download failed"
#define ERR_BAD_IMAGE  "bad image"         // not a WROM container of the size asked for
#define ERR_CRC        "crc mismatch"
#define ERR_SHA        "sha mismatch"      // a sound container, but not the ROM asked for
#define ERR_NO_ROOM    "no room"
#define ERR_WRONG_BUS  "wrong bus"         // the web thinks the board is the other width
#define ERR_NOT_FOUND  "not found"         // no such image on the adapter
#define ERR_NOT_32     "not on 32-bit"     // restart: a pair is never restarted from here
#define ERR_UPLOAD     "upload failed"     // fetch: rom-upload didn't take it

#define K256 262144u
#define K512 524288u

// ---------------------------------------------------------------------------------------------------------------
// Arguments

static bool rom_size(uint32_t s) { return s == K256 || s == K512; }

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// {crc: 8 hex (either case), size: 256 or 512 KB}
static bool parse_ref(const char *obj, link_ref_t *r) {
    char crc[16];
    uint32_t size, v = 0;
    if (!json_str(obj, "crc", crc, sizeof crc) || strlen(crc) != 8) return false;
    for (int i = 0; i < 8; i++) {
        int h = hexval(crc[i]);
        if (h < 0) return false;
        v = v << 4 | (uint32_t)h;
    }
    if (!json_u32_strict(obj, "size", &size) || !rom_size(size)) return false;
    r->crc = v;
    r->size = size;
    return true;
}

static const char *skip_ws(const char *p) {
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    return p;
}

// The value of "key" in obj (strings walked whole, so a key-shaped string value is never taken for a key), NULL if
// absent. Flat: the caller asks only for keys that are unique across the args' shape.
static const char *find_key(const char *obj, const char *key) {
    size_t kl = strlen(key);
    for (const char *p = obj; *p;) {
        if (*p != '"') { p++; continue; }
        const char *s = ++p;
        while (*p && *p != '"') p += p[0] == '\\' && p[1] ? 2 : 1;
        if (!*p) return NULL;
        const char *e = p++;
        const char *v = skip_ws(p);
        if (*v == ':' && (size_t)(e - s) == kl && !memcmp(s, key, kl)) return skip_ws(v + 1);
    }
    return NULL;
}

// The {...} starting at p (no nested objects in these args): a copy into out, *end just past it. False if it isn't
// one or doesn't fit.
static bool take_object(const char *p, char *out, size_t cap, const char **end) {
    if (*p != '{') return false;
    const char *q = p + 1;
    for (; *q && *q != '}'; q++) {
        if (*q == '{') return false;
        if (*q == '"')
            for (q++; *q && *q != '"'; q += q[0] == '\\' && q[1] ? 2 : 1) {}
        if (!*q) return false;
    }
    if (*q != '}' || (size_t)(q - p + 1) >= cap) return false;
    memcpy(out, p, (size_t)(q - p + 1));
    out[q - p + 1] = 0;
    *end = q + 1;
    return true;
}

static bool parse_arrange(const char *args, rom_job_args_t *a) {
    char obj[128];
    const char *p = find_key(args, "order");
    if (!p || *p != '[') return false;
    p = skip_ws(p + 1);
    a->n_order = 0;
    if (*p == ']') {
        p++;
    } else {
        for (;;) {
            if (a->n_order == LINK_MAX_IMAGES) return false;
            if (!take_object(p, obj, sizeof obj, &p) || !parse_ref(obj, &a->order[a->n_order])) return false;
            a->n_order++;
            p = skip_ws(p);
            if (*p == ']') break;
            if (*p != ',') return false;
            p = skip_ws(p + 1);
        }
    }
    const char *d = find_key(args, "default");
    if (!d) return false;
    if (!strncmp(d, "null", 4)) { a->has_default = false; return true; }
    a->has_default = true;
    return take_object(d, obj, sizeof obj, &d) && parse_ref(obj, &a->def);
}

bool rom_job_parse(const char *kind, const char *args, rom_job_args_t *a) {
    memset(a, 0, sizeof *a);
    if (!kind || !args) return false;
    if (!strcmp(kind, "add")) {
        a->kind = RJ_ADD;
        uint32_t size, bus;
        char sha[80];
        if (!json_str(args, "sha256", sha, sizeof sha) || strlen(sha) != 64) return false;
        for (int i = 0; i < 64; i++)
            if (hexval(sha[i]) < 0 || (sha[i] >= 'A' && sha[i] <= 'F')) return false;   // the web's lower case
        memcpy(a->sha256, sha, 65);
        if (!json_u32_strict(args, "size", &size) || !rom_size(size)) return false;
        if (!json_u32_strict(args, "bus", &bus) || (bus != 16 && bus != 32)) return false;
        a->size = size;
        a->bus = (int)bus;
        return true;
    }
    if (!strcmp(kind, "remove")) { a->kind = RJ_REMOVE; return parse_ref(args, &a->ref); }
    if (!strcmp(kind, "fetch")) { a->kind = RJ_FETCH; return parse_ref(args, &a->ref); }
    if (!strcmp(kind, "restart")) {
        a->kind = RJ_RESTART;
        if (json_has(args, "menu")) return json_bool(args, "menu", &a->menu) && a->menu;
        return parse_ref(args, &a->ref);
    }
    if (!strcmp(kind, "arrange")) { a->kind = RJ_ARRANGE; return parse_arrange(args, a); }
    return false;
}

// ---------------------------------------------------------------------------------------------------------------
// The adapters

static bool usable(const rom_port_t *p) {
    return p->powered && p->hello_st == LINK_OK && p->list_st == LINK_OK && p->hello.proto >= LINK_PROTO;
}
static bool role32(const rom_port_t *p) { return p->hello.role == 1 || p->hello.role == 2; }

int rom_job_targets(const rom_board_t *b, int *bus, int ports[LINK_PORTS], const char **why) {
    int powered = 0;
    bool pair = false;
    for (int p = 0; p < LINK_PORTS; p++) {
        powered += b->port[p].powered;
        pair |= usable(&b->port[p]) && role32(&b->port[p]);
    }
    *why = "adapter error";
    if (!powered) { *why = "amiga off"; return 0; }
    *bus = pair ? 32 : 16;
    if (!pair) {
        if (powered != 1) return 0;   // two adapters with no roles: neither is trusted (rom_report.c)
        int p = b->port[0].powered ? 0 : 1;
        if (!usable(&b->port[p])) return 0;
        ports[0] = p;
        return 1;
    }
    const rom_port_t *a = &b->port[0], *c = &b->port[1];
    if (!usable(a) || !usable(c) || !role32(a) || !role32(c) || a->hello.role == c->hello.role) return 0;
    ports[0] = LINK_PORT_A;
    ports[1] = LINK_PORT_B;
    return 2;
}

const char *rom_job_link_word(link_status_t s) {
    switch (s) {
    case LINK_E_SPACE: return ERR_NO_ROOM;
    case LINK_E_CRC: return ERR_CRC;
    case LINK_E_UNPOWERED: return "amiga off";
    case LINK_E_TIMEOUT: return "no answer";
    case LINK_E_ARGS: return "refused";
    case LINK_E_BUSY:
    case LINK_E_BUSY_LOCAL: return "busy";
    default: return "adapter error";
    }
}

int rom_list_find(const link_list_t *l, link_ref_t r) {
    for (int i = 0; i < l->count; i++)
        if (l->img[i].crc32 == r.crc && l->img[i].size == r.size) return i;
    return -1;
}

static rom_board_t s_scan;

// HELLO + LIST of both ports, now (the watch's view may be seconds old).
static void scan(void) {
    memset(&s_scan, 0, sizeof s_scan);
    for (int p = 0; p < LINK_PORTS; p++) {
        rom_port_t *q = &s_scan.port[p];
        q->powered = link_powered(p);
        if (!q->powered) continue;
        q->hello_st = link_hello(p, &q->hello);
        q->list_st = q->hello_st ? q->hello_st : link_list(p, &q->list);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// The jobs. Each returns NULL when done, else the error word; *index as the result's.

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

// The index of r in the next reported list (port's list, read now).
static int reported(int port, link_ref_t r) {
    static link_list_t l;
    if (link_list(port, &l)) return -1;
    return rom_reported_index(&l, rom_list_find(&l, r));
}

// The download took a while: look again. A port that holds it already (the job came again after a reboot that beat
// the ack) is left alone; every other one needs the room before anything is written.
static const char *add_write(const rom_job_args_t *a, const rom_job_env_t *env, const uint8_t *img, link_ref_t ref,
                             int *index) {
    int bus, ports[LINK_PORTS], n;
    const char *why;
    scan();
    if (!(n = rom_job_targets(&s_scan, &bus, ports, &why))) return why;
    if (bus != a->bus) return ERR_WRONG_BUS;
    bool need[LINK_PORTS] = {false};
    for (int k = 0; k < n; k++) {
        const rom_port_t *q = &s_scan.port[ports[k]];
        need[k] = rom_list_find(&q->list, ref) < 0;
        if (need[k] && q->hello.free < a->size) return ERR_NO_ROOM;
    }
    int at[LINK_PORTS] = {-1, -1};   // where each upload landed (WRITE_END)
    for (int k = 0; k < n; k++) {
        if (!need[k]) continue;
        link_status_t st = link_upload(ports[k], img, a->size, &at[k], NULL);
        if (st) {
            // A pair must hold the same images: take back the copies this job added on the other half, found by a
            // fresh LIST, else where its upload said it landed.
            for (int j = 0; j < k; j++) {
                if (!need[j]) continue;
                static link_list_t l;
                int i = link_list(ports[j], &l) ? at[j] : rom_list_find(&l, ref);
                link_status_t ds = i >= 0 ? link_delete(ports[j], i) : LINK_E_PROTOCOL;
                if (ds && env->note) {
                    char m[96];
                    snprintf(m, sizeof m, "add: taking back port %d's copy (index %d) failed: %s", ports[j], i,
                             rom_job_link_word(ds));
                    env->note(env->ctx, m);
                }
            }
            return rom_job_link_word(st);
        }
    }
    *index = reported(ports[0], ref);
    return NULL;
}

static const char *job_add(const rom_job_args_t *a, const rom_job_env_t *env, int *index) {
    if (!env->buf || env->cap < ROM_WROM_MAX) return ERR_NO_MEMORY;
    int bus, ports[LINK_PORTS], n;
    const char *why;
    scan();
    if (!(n = rom_job_targets(&s_scan, &bus, ports, &why))) return why;
    if (bus != a->bus) return ERR_WRONG_BUS;

    uint32_t len = 0;
    if (!env->download(env->ctx, a->sha256, env->buf, env->cap, &len)) return ERR_DOWNLOAD;
    const uint8_t *h = env->buf, *img = env->buf + WROM_HEADER;
    if (len < WROM_HEADER || le32(h) != WROM_MAGIC || le32(h + 4) != WROM_VERSION || le32(h + 8) != a->size ||
        len != WROM_HEADER + a->size)
        return ERR_BAD_IMAGE;
    link_ref_t ref = {le32(h + 12), a->size};
    if (crc32_update(0, img, a->size) != ref.crc) return ERR_CRC;
    sha256_t s;
    uint8_t d[32];
    char hex[65];
    sha256_init(&s);
    sha256_update(&s, img, a->size);
    sha256_final(&s, d);
    sha256_hex(d, hex);
    if (strcmp(hex, a->sha256)) return ERR_SHA;

    link_lock(UINT32_MAX);   // from the look below to the last write: the console waits
    const char *err = add_write(a, env, img, ref, index);
    link_unlock();
    return err;
}

static const char *job_remove(const rom_job_args_t *a, int n, const int *ports) {
    for (int k = 0; k < n; k++) {
        int i = rom_list_find(&s_scan.port[ports[k]].list, a->ref);
        if (i < 0) continue;   // not there (gone already): nothing to do
        link_status_t st = link_delete(ports[k], i);
        if (st) return rom_job_link_word(st);
    }
    return NULL;
}

static const char *job_arrange(const rom_job_args_t *a, int n, const int *ports) {
    for (int k = 0; k < n; k++) {
        link_status_t st = link_arrange(ports[k], a->order, a->n_order, a->has_default ? &a->def : NULL);
        if (st) return rom_job_link_word(st);
    }
    return NULL;
}

static const char *job_restart(const rom_job_args_t *a, int bus, int port) {
    if (bus != 16) return ERR_NOT_32;
    int i = -1;
    if (!a->menu && (i = rom_list_find(&s_scan.port[port].list, a->ref)) < 0) return ERR_NOT_FOUND;
    link_status_t st = link_restart(port, i);
    return st ? rom_job_link_word(st) : NULL;
}

static const char *job_fetch(const rom_job_args_t *a, const rom_job_env_t *env, int port, int *index) {
    if (!env->buf || env->cap < WROM_HEADER + a->ref.size) return ERR_NO_MEMORY;
    const link_list_t *l = &s_scan.port[port].list;
    int i = rom_list_find(l, a->ref);
    if (i < 0) return ERR_NOT_FOUND;
    uint8_t *img = env->buf + WROM_HEADER;
    for (uint32_t pos = 0; pos < a->ref.size; pos += LINK_READ_MAX) {
        uint32_t k = a->ref.size - pos < LINK_READ_MAX ? a->ref.size - pos : LINK_READ_MAX;
        link_status_t st = link_read(port, a->ref, pos, img + pos, (uint16_t)k);
        if (st) return rom_job_link_word(st);
    }
    if (crc32_update(0, img, a->ref.size) != a->ref.crc) return ERR_CRC;
    put_le32(env->buf, WROM_MAGIC);
    put_le32(env->buf + 4, WROM_VERSION);
    put_le32(env->buf + 8, a->ref.size);
    put_le32(env->buf + 12, a->ref.crc);
    *index = rom_reported_index(l, i);
    link_unlock();   // the upload is network only: give the console the link meanwhile
    bool ok = env->upload(env->ctx, env->buf, WROM_HEADER + a->ref.size);
    link_lock(UINT32_MAX);
    if (!ok) { *index = -1; return ERR_UPLOAD; }
    return NULL;
}

rc_job_result_t rom_job_run(const rc_job_t *j, const rom_job_env_t *env) {
    static rom_job_args_t a;
    rc_job_result_t r;
    memset(&r, 0, sizeof r);
    r.seq = j->seq > 0 ? (uint32_t)j->seq : 0;
    r.index = -1;
    const char *err = NULL;
    int index = -1;
    if (!j->kind[0] || !rom_job_parse(j->kind, j->args, &a)) {
        err = ERR_BAD_JOB;
    } else {
        // A job holds the link while it works on the adapters (the console waits; the watch doesn't run while a job
        // does). An add doesn't hold it through its download, a fetch not through its upload.
        if (a.kind == RJ_ADD) {
            err = job_add(&a, env, &index);
        } else {
            link_lock(UINT32_MAX);
            int bus, ports[LINK_PORTS], n;
            scan();
            if (!(n = rom_job_targets(&s_scan, &bus, ports, &err))) {
                // err says why
            } else if (a.kind == RJ_REMOVE) {
                err = job_remove(&a, n, ports);
            } else if (a.kind == RJ_ARRANGE) {
                err = job_arrange(&a, n, ports);
            } else if (a.kind == RJ_RESTART) {
                err = job_restart(&a, bus, ports[0]);
            } else {
                err = job_fetch(&a, env, ports[0], &index);
            }
            link_unlock();
        }
    }
    r.ok = err == NULL;
    if (err) snprintf(r.error, sizeof r.error, "%s", err);
    else r.index = index;
    return r;
}
