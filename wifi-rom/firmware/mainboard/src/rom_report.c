// See rom_report.h.
#include "rom_report.h"
#include "fw_version.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

enum { A_OK, A_ABSENT, A_UNPOWERED, A_ERROR };
static const char *const A_NAME[] = {"ok", "absent", "unpowered", "error"};

// Answered HELLO and LIST: its list can be shown.
static bool usable(const rom_port_t *p) { return p->powered && p->hello_st == LINK_OK && p->list_st == LINK_OK; }
static bool role32(const rom_port_t *p) { return p->hello.role == 1 || p->hello.role == 2; }

bool rom_list_needed(const rom_port_t *last, const link_hello_t *h) {
    if (!usable(last)) return true;
    const link_hello_t *o = &last->hello;
    return o->count != h->count || o->current != h->current || o->selected != h->selected ||
           o->serving_crc != h->serving_crc || o->free != h->free || o->proto != h->proto || o->role != h->role;
}

int rom_board_bus(const rom_board_t *b) {
    bool any = false;
    for (int i = 0; i < LINK_PORTS; i++) {
        if (!usable(&b->port[i])) continue;
        if (role32(&b->port[i])) return 32;
        any = true;
    }
    if (any) return 16;
    return b->last_bus == 32 ? 32 : 16;
}

// Same images in the same order, and the same default.
static bool same_list(const link_list_t *a, const link_list_t *b) {
    if (a->count != b->count || a->selected != b->selected) return false;
    for (int i = 0; i < a->count; i++)
        if (a->img[i].crc32 != b->img[i].crc32 || a->img[i].size != b->img[i].size) return false;
    return true;
}

static bool web_size(uint32_t s) { return s == 262144u || s == 524288u; }

int rom_reported_index(const link_list_t *l, int i) {
    if (i < 0 || i >= l->count || !web_size(l->img[i].size)) return -1;
    int k = 0;
    for (int j = 0; j < i; j++) k += web_size(l->img[j].size);
    return k;
}

typedef struct {
    char *p;
    int left;
    bool over;
} out_t;

static void put(out_t *o, const char *fmt, ...) {
    if (o->over) return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(o->p, (size_t)o->left, fmt, ap);
    va_end(ap);
    if (n < 0 || n >= o->left) { o->over = true; return; }
    o->p += n;
    o->left -= n;
}

static void put_string(out_t *o, const char *s) {
    put(o, "\"");
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') put(o, "\\%c", c);
        else if (c < 0x20) put(o, "\\u%04x", c);
        else put(o, "%c", c);
    }
    put(o, "\"");
}

int rom_report_json(char *out, int cap, const rom_board_t *b, uint32_t job_ack, const rc_job_result_t *res) {
    if (cap <= 0) return -1;
    int bus = rom_board_bus(b);
    int st[LINK_PORTS], pi[LINK_PORTS], n = 0;   // pi: the port a slot reports
    const rom_port_t *src = NULL;   // whose list is reported
    bool any_powered = false;
    for (int i = 0; i < LINK_PORTS; i++) any_powered |= b->port[i].powered;

    if (bus == 16) {
        // The one adapter: every powered port (two would be a pair with no roles set: neither is trusted).
        for (int i = 0; i < LINK_PORTS; i++) {
            const rom_port_t *p = &b->port[i];
            if (!p->powered) continue;
            pi[n] = i;
            st[n++] = usable(p) && p->hello.proto >= LINK_PROTO ? A_OK : A_ERROR;
            if (!src && usable(p)) src = p;
        }
        if (n > 1) for (int i = 0; i < n; i++) st[i] = A_ERROR;
        if (n == 0) { pi[0] = 0; st[n++] = A_UNPOWERED; }
    } else {
        for (int i = 0; i < LINK_PORTS; i++) {
            const rom_port_t *p = &b->port[i];
            pi[n] = i;
            if (!p->powered) st[n++] = any_powered ? A_ABSENT : A_UNPOWERED;
            else st[n++] = usable(p) && role32(p) && p->hello.proto >= LINK_PROTO ? A_OK : A_ERROR;
            if (!src && usable(p) && role32(p)) src = p;
        }
        // Both halves answered: they must be the two halves and hold the same list.
        const rom_port_t *a = &b->port[0], *c = &b->port[1];
        if (st[0] == A_OK && st[1] == A_OK &&
            (a->hello.role == c->hello.role || !same_list(&a->list, &c->list)))
            st[0] = st[1] = A_ERROR;
    }

    uint32_t free = 0;
    if (src) {
        free = src->hello.free;
        if (bus == 32)
            for (int i = 0; i < LINK_PORTS; i++)
                if (usable(&b->port[i]) && role32(&b->port[i]) && b->port[i].hello.free < free)
                    free = b->port[i].hello.free;
    }

    out_t o = {out, cap, false};
    put(&o, "{\"bus\":%d,\"adapters\":[", bus);
    for (int i = 0; i < n; i++) put(&o, "%s\"%s\"", i ? "," : "", A_NAME[st[i]]);
    put(&o, "]");
    // adapterFw: each slot's firmware version (null when not known: unpowered, no answer, an adapter from before the
    // version in its HELLO string); the whole key is left out when none is known.
    char fwv[LINK_PORTS][FW_VERSION_MAX];
    bool any_fw = false;
    for (int i = 0; i < n; i++) {
        const rom_port_t *p = &b->port[pi[i]];
        bool k = p->powered && p->hello_st == LINK_OK && fw_adapter_version(p->hello.fw, fwv[i], sizeof fwv[i]);
        if (!k) fwv[i][0] = 0;
        any_fw |= k;
    }
    if (any_fw) {
        put(&o, ",\"adapterFw\":[");
        for (int i = 0; i < n; i++) {
            if (i) put(&o, ",");
            if (fwv[i][0]) put(&o, "\"%s\"", fwv[i]);   // x.y.z and [0-9A-Za-z.+-] only: nothing to escape
            else put(&o, "null");
        }
        put(&o, "]");
    }
    // adapterFwState: each slot's firmware update (adapter_update.h), null where there is nothing to say; left out when
    // no slot has a word. Printable ASCII only (au_state_text), escaped anyway.
    bool any_st = false;
    for (int i = 0; i < n; i++) any_st |= b->fw_state[pi[i]][0] != 0;
    if (any_st) {
        put(&o, ",\"adapterFwState\":[");
        for (int i = 0; i < n; i++) {
            if (i) put(&o, ",");
            char w[ROM_FW_STATE_MAX];
            snprintf(w, sizeof w, "%s", b->fw_state[pi[i]]);   // NUL-terminated whatever the caller left
            if (w[0]) put_string(&o, w);
            else put(&o, "null");
        }
        put(&o, "]");
    }
    put(&o, ",\"free\":%lu,\"running\":%d,\"default\":%d,\"images\":[", (unsigned long)free,
        src ? rom_reported_index(&src->list, src->list.current) : -1,
        src ? rom_reported_index(&src->list, src->list.selected) : -1);
    if (src) {
        bool first = true;
        for (int i = 0; i < src->list.count && i < LINK_MAX_IMAGES; i++) {
            const link_image_t *m = &src->list.img[i];
            if (!web_size(m->size)) continue;
            put(&o, "%s{\"size\":%lu,\"crc\":\"%08lx\",", first ? "" : ",", (unsigned long)m->size,
                (unsigned long)m->crc32);
            if (m->kick) put(&o, "\"ver\":%u,\"rev\":%u", m->ver, m->rev);
            else put(&o, "\"ver\":null,\"rev\":null");
            if (m->once) put(&o, ",\"o\":1");   // a once image (Boot once); left out otherwise, as before
            put(&o, "}");
            first = false;
        }
    }
    put(&o, "],\"jobAck\":%lu,\"job\":", (unsigned long)job_ack);
    if (!res) {
        put(&o, "null");
    } else {
        put(&o, "{\"seq\":%lu,\"ok\":%s,\"error\":", (unsigned long)res->seq, res->ok ? "true" : "false");
        if (res->ok || !res->error[0]) put(&o, "null");
        else put_string(&o, res->error);
        if (res->index < 0) put(&o, ",\"index\":null}");
        else put(&o, ",\"index\":%d}", res->index);
    }
    put(&o, "}");
    return o.over ? -1 : cap - o.left;
}

int rom_poll_path(char *out, int cap, uint32_t since, uint32_t rom_ack, uint32_t boot, const rom_poll_xfer_t *x) {
    int n = rom_ack == ROM_ACK_NONE
                ? snprintf(out, (size_t)cap, "/api/device/poll?since=%lu", (unsigned long)since)
                : snprintf(out, (size_t)cap, "/api/device/poll?since=%lu&romAck=%lu&romBoot=%08lx", (unsigned long)since,
                           (unsigned long)rom_ack, (unsigned long)boot);
    if (n < 0 || n >= cap) return -1;
    if (x) {
        char rx = x->rx == 'c' || x->rx == 'r' || x->rx == 'u' ? x->rx : '-';
        n += snprintf(out + n, (size_t)(cap - n), "&xferAck=%lu&rx=%c&xferStandby=%u", (unsigned long)x->xfer_ack, rx,
                      x->standby ? 1u : 0u);
        if (n < cap && x->req_on) {
            n += snprintf(out + n, (size_t)(cap - n), "&reqAck=%lu", (unsigned long)x->req_ack);
            if (n < cap && x->proto >= 2)
                n += snprintf(out + n, (size_t)(cap - n), "&rxv=%u&browse=%u&write=%u", x->proto > 255 ? 255u : x->proto,
                              x->browse ? 1u : 0u, x->write ? 1u : 0u);
        }
        if (n >= cap) return -1;
    }
    return n;
}
