// Runs webadf's ROM jobs on the adapters: see rom_jobs.h.
#include "rom_jobs.h"
#include "rom_psram.h"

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
#define ERR_BUSY       "busy: the adapter is busy, try again"
#define ERR_BUSY_MENU  "busy: the Amiga is in the boot menu or ROM switch"   // the banner, the start-up check too
#define ERR_MENU_OLD   "the adapter's firmware is too old for the boot menu"   // it answered "unknown command"
#define ERR_MENU_FIT   "the menu settings don't fit"                            // the blob is too big
#define ERR_BOOT_32    "restart on 32-bit boards comes later"                   // boot: the web's restart_32_later
#define ERR_BOOT_OLD   "the adapter's firmware is too old for Boot once"        // boot: an adapter below proto 3
// The boot menu's fetch (the log's words only: no job, no web)
#define ERR_WANT_GONE  "the boot menu no longer wants it"   // Esc on the Amiga, a reset, or the menu's timeout
#define ERR_ON_BOARD   "on the adapter already"             // the menu lists library ROMs not on the board: a race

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

// --- the menu job: {t, c, k, r, L, S, P, i:[{c, s, n, o, h, l, f}]} -> a menu_config_t (the limits are the blob's:
// menu_config.h) ---

// The value of `key` among the members of the object obj itself (depth 1: the items' own c, n, ... aren't seen from
// the top), NULL if absent.
static const char *find_top(const char *obj, const char *key) {
    size_t kl = strlen(key);
    int depth = 0;
    for (const char *p = obj; *p;) {
        if (*p == '"') {
            const char *s = ++p;
            while (*p && *p != '"') p += p[0] == '\\' && p[1] ? 2 : 1;
            if (!*p) return NULL;
            const char *e = p++;
            const char *v = skip_ws(p);
            if (depth == 1 && *v == ':' && (size_t)(e - s) == kl && !memcmp(s, key, kl)) return skip_ws(v + 1);
            continue;
        }
        if (*p == '{' || *p == '[') depth++;
        else if (*p == '}' || *p == ']') depth--;
        p++;
    }
    return NULL;
}

// A JSON string at p into out (a C string of at most cap-1 bytes, Latin-1: the blob's text). Reads the escapes
// (\uXXXX only up to U+00FF) and UTF-8 (the web sends the characters whole). False for anything else, a control, or
// one that doesn't fit; *end just past the closing quote.
static bool read_string(const char *p, char *out, size_t cap, const char **end) {
    if (*p != '"') return false;
    size_t n = 0;
    for (p++; *p != '"'; p++) {
        uint32_t cp;
        unsigned char c = (unsigned char)*p;
        if (!c) return false;
        if (c == '\\') {
            c = (unsigned char)*++p;
            switch (c) {
            case '"': case '\\': case '/': cp = c; break;
            case 'u': {
                cp = 0;
                for (int i = 0; i < 4; i++) {
                    int h = hexval(*++p);
                    if (h < 0) return false;
                    cp = cp << 4 | (uint32_t)h;
                }
                break;
            }
            default: return false;   // \n and the like are controls
            }
        } else if (c < 0x80) {
            cp = c;
        } else if ((c & 0xE0) == 0xC0 && c >= 0xC2 && ((unsigned char)p[1] & 0xC0) == 0x80) {
            cp = (uint32_t)(c & 0x1F) << 6 | ((unsigned char)p[1] & 0x3F);
            p++;
        } else {
            return false;   // beyond Latin-1 (or not UTF-8)
        }
        if (!((cp >= 0x20 && cp <= 0x7E) || (cp >= 0xA0 && cp <= 0xFF)) || n + 1 >= cap) return false;
        out[n++] = (char)cp;
    }
    out[n] = 0;
    *end = p + 1;
    return true;
}

static bool read_u32(const char *p, uint32_t *v) {
    if (*p < '0' || *p > '9') return false;
    uint64_t x = 0;
    for (; *p >= '0' && *p <= '9'; p++)
        if ((x = x * 10 + (uint64_t)(*p - '0')) > 0xFFFFFFFFu) return false;
    p = skip_ws(p);
    if (*p != ',' && *p != '}' && *p != ']' && *p) return false;   // "7.9", "7e2": not a whole number
    *v = (uint32_t)x;
    return true;
}

static bool parse_menu_item(const char *obj, menu_item_t *it) {
    const char *p;
    uint32_t v;
    char crc[16];
    if (!(p = find_top(obj, "c")) || !read_string(p, crc, sizeof crc, &p) || strlen(crc) != 8) return false;
    uint32_t c = 0;
    for (int i = 0; i < 8; i++) {
        int h = hexval(crc[i]);
        if (h < 0) return false;
        c = c << 4 | (uint32_t)h;
    }
    if (!(p = find_top(obj, "s")) || !read_u32(p, &v) || !rom_size(v)) return false;
    it->crc = c;
    it->size = v;
    if (!(p = find_top(obj, "h")) || !read_u32(p, &v) || v > 1) return false;
    it->flags = v ? MENU_FLAG_HIDDEN : 0;
    // l (optional: a web from before the library rows sends none): 1 = a ROM: library item, fetched over Wi-Fi
    if ((p = find_top(obj, "l"))) {
        if (!read_u32(p, &v) || v > 1) return false;
        if (v) it->flags |= MENU_FLAG_LIBRARY;
    }
    // f (optional): the start-up key, 0 none, 1-10 F1-F10, into the flags' bits 4-7
    if ((p = find_top(obj, "f"))) {
        if (!read_u32(p, &v) || v > MENU_KEY_MAX) return false;
        it->flags |= (uint8_t)(v << MENU_FLAG_KEY_SHIFT);
    }
    if (!(p = find_top(obj, "n")) || !read_string(p, it->name, MENU_NAME_MAX + 1, &p)) return false;
    return (p = find_top(obj, "o")) && read_string(p, it->note, MENU_NOTE_MAX + 1, &p);
}

static bool parse_menu(const char *args, menu_config_t *m) {
    const char *p;
    uint32_t v;
    menu_config_defaults(m);
    if (!(p = find_top(args, "t")) || !read_string(p, m->title, MENU_TITLE_MAX + 1, &p)) return false;
    if (!(p = find_top(args, "c")) || !read_u32(p, &v) || v > 255) return false;
    m->countdown = (uint8_t)v;
    if (!(p = find_top(args, "k")) || !read_u32(p, &v) || v > MENU_TRIGGER_ALL) return false;
    m->trigger = (uint8_t)v;
    // r (optional): the long reset's hold, tenths of a second (MENU_HOLD_MIN..MAX); absent: the default (1.5 s)
    if ((p = find_top(args, "r"))) {
        if (!read_u32(p, &v) || v < MENU_HOLD_MIN || v > MENU_HOLD_MAX) return false;
        m->hold = (uint8_t)v;
    }
    // The look (optional, each part; absent: the default's): L the layout (0 the list, 1 the icons), S the show bits
    // (bit 0 the notes column, bit 1 the key hints line), P the four colours [background, text, light, accent], each
    // the Amiga's 12-bit $RGB as a number 0-4095.
    if ((p = find_top(args, "L"))) {
        if (!read_u32(p, &v) || v > MENU_LAYOUT_MAX) return false;
        m->look.layout = (uint8_t)v;
    }
    if ((p = find_top(args, "S"))) {
        if (!read_u32(p, &v) || v > MENU_SHOW_ALL) return false;
        menu_look_set_shows(&m->look, (uint8_t)v);
    }
    if ((p = find_top(args, "P"))) {
        if (*p != '[') return false;
        p = skip_ws(p + 1);
        for (int i = 0; i < MENU_COLOURS; i++) {
            if (!read_u32(p, &v) || v > MENU_COLOUR_MAX) return false;
            menu_look_set_colour(&m->look, i, (uint16_t)v);
            while (*p >= '0' && *p <= '9') p++;
            p = skip_ws(p);
            if (*p != (i < MENU_COLOURS - 1 ? ',' : ']')) return false;
            p = skip_ws(p + 1);
        }
    }
    if (!(p = find_top(args, "i")) || *p != '[') return false;
    static ROM_PSRAM_COMBO("rjobj1") char obj[768];   // (static: core0's stack is 16 KB) an item at its longest, every character escaped as \u00XX: ~ 6 x (32 + 24) + the rest
    p = skip_ws(p + 1);
    m->n = 0;
    if (*p == ']') return true;
    for (;;) {
        if (m->n == MENU_ITEMS_MAX) return false;
        if (!take_object(p, obj, sizeof obj, &p) || !parse_menu_item(obj, &m->item[m->n])) return false;
        m->n++;
        p = skip_ws(p);
        if (*p == ']') return true;
        if (*p != ',') return false;
        p = skip_ws(p + 1);
    }
}

bool rom_job_parse(const char *kind, const char *args, rom_job_args_t *a) {
    memset(a, 0, sizeof *a);
    if (!kind || !args) return false;
    if (!strcmp(kind, "add") || !strcmp(kind, "boot")) {
        a->kind = kind[0] == 'a' ? RJ_ADD : RJ_BOOT;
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
        if (a->kind == RJ_BOOT && json_has(args, "crc")) {   // optional: the image's crc32, 8 lower-case hex digits
            char crc[16];
            if (!json_str(args, "crc", crc, sizeof crc) || strlen(crc) != 8) return false;
            uint32_t v = 0;
            for (int i = 0; i < 8; i++) {
                if (hexval(crc[i]) < 0 || (crc[i] >= 'A' && crc[i] <= 'F')) return false;
                v = v << 4 | (uint32_t)hexval(crc[i]);
            }
            a->has_crc = true;
            a->ref = (link_ref_t){v, size};
        }
        return true;
    }
    if (!strcmp(kind, "remove")) { a->kind = RJ_REMOVE; return parse_ref(args, &a->ref); }
    if (!strcmp(kind, "fetch")) { a->kind = RJ_FETCH; return parse_ref(args, &a->ref); }
    if (!strcmp(kind, "restart")) {
        a->kind = RJ_RESTART;
        if (json_has(args, "menu")) return json_bool(args, "menu", &a->menu) && a->menu;
        return parse_ref(args, &a->ref);
    }
    if (!strcmp(kind, "menu")) {
        a->kind = RJ_MENU;
        // Built once here as the check (a character the blob can't hold, say), and again by job_menu to write.
        static ROM_PSRAM_COMBO("rjscratch") uint8_t scratch[MENU_BUF_SIZE];   // (PSRAM: an output only)
        return parse_menu(args, &a->cfg) && menu_config_build(&a->cfg, scratch, sizeof scratch) > 0;
    }
    if (!strcmp(kind, "arrange")) { a->kind = RJ_ARRANGE; return parse_arrange(args, a); }
    if (!strcmp(kind, "rescue")) {   // {"port": "a" | "b"}: one adapter, named
        a->kind = RJ_RESCUE;
        char port[4];
        if (!json_str(args, "port", port, sizeof port)) return false;
        if (!strcmp(port, "a")) a->port = LINK_PORT_A;
        else if (!strcmp(port, "b")) a->port = LINK_PORT_B;
        else return false;
        return true;
    }
    if (!strcmp(kind, "fwadapter")) {   // {} or {"port": "a" | "b"}
        a->kind = RJ_FWADAPTER;
        a->port = -1;
        if (!json_has(args, "port")) return true;
        char port[4];
        if (!json_str(args, "port", port, sizeof port)) return false;
        if (!strcmp(port, "a")) a->port = LINK_PORT_A;
        else if (!strcmp(port, "b")) a->port = LINK_PORT_B;
        else return false;
        return true;
    }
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
    case LINK_E_BUSY: return ERR_BUSY;             // BUSY with the menu not up: compacting that never ends
    case LINK_E_BUSY_MENU: return ERR_BUSY_MENU;   // the wait for the banner or menu ran out (link_retry.h)
    case LINK_E_BUSY_LOCAL: return "busy";
    default: return "adapter error";
    }
}

int rom_list_find(const link_list_t *l, link_ref_t r) {
    for (int i = 0; i < l->count; i++)
        if (l->img[i].crc32 == r.crc && l->img[i].size == r.size) return i;
    return -1;
}

static ROM_PSRAM_COMBO("rjscan") rom_board_t s_scan;   // (scan clears it)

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
    static ROM_PSRAM_COMBO("rjl1") link_list_t l;   // (link_list fills it)
    if (link_list(port, &l)) return -1;
    return rom_reported_index(&l, rom_list_find(&l, r));
}

// Why a boot job can't run on this board (NULL: it can): restart into an image is 16-bit only for now, and the
// adapter must know once images (proto 3). Before the bus check: a 32-bit board refuses whatever the ROM.
static const char *boot_refused(int bus, const int *ports) {
    if (bus != 16) return ERR_BOOT_32;
    if (s_scan.port[ports[0]].hello.proto < LINK_PROTO_ONCE) return ERR_BOOT_OLD;
    return NULL;
}

// Can a port take an upload of size? HELLO's free (the largest image it can add, 0 with its table full). A once upload
// also gets the room of the once images the adapter deletes first (all but the running one: link.c WRITE_BEGIN, which
// deletes them before its full and space checks); with the table full, free says nothing about the space, so the
// adapter decides then (no space: "no room").
static bool has_room(const rom_port_t *q, uint32_t size, uint8_t flags) {
    if (q->hello.free >= size) return true;
    if (!(flags & LINK_UPLOAD_ONCE)) return false;
    uint32_t dropped = 0;
    int n = 0;
    for (int i = 0; i < q->list.count; i++)
        if (q->list.img[i].once && i != q->list.current) { dropped += q->list.img[i].size; n++; }
    if (!n) return false;
    return q->list.count >= LINK_MAX_IMAGES || (uint64_t)q->hello.free + dropped >= size;
}

// The download took a while: look again. A port that holds it already (the job came again after a reboot that beat
// the ack) is left alone; every other one needs the room before anything is written.
//
// A boot job (flags LINK_UPLOAD_ONCE) adds it as a once image, and only where the board can boot it (boot_refused).
// The boot menu's fetch (fetch: flags LINK_UPLOAD_ONCE too) only while the menu still wants ref, through
// link_upload_fetch, and the index isn't looked up (the menu is booting it: no LIST in its way).
static bool still_wanted(link_ref_t want);
static const char *add_write(const rom_job_args_t *a, const rom_job_env_t *env, const uint8_t *img, link_ref_t ref,
                             uint8_t flags, bool fetch, int *index) {
    int bus, ports[LINK_PORTS], n;
    const char *why;
    scan();
    if (!(n = rom_job_targets(&s_scan, &bus, ports, &why))) return why;
    if ((flags & LINK_UPLOAD_ONCE) && (why = boot_refused(bus, ports))) return why;
    if (bus != a->bus) return ERR_WRONG_BUS;
    if (fetch && !still_wanted(ref)) return ERR_WANT_GONE;
    if (fetch && rom_list_find(&s_scan.port[ports[0]].list, ref) >= 0) return ERR_ON_BOARD;
    bool need[LINK_PORTS] = {false};
    for (int k = 0; k < n; k++) {
        const rom_port_t *q = &s_scan.port[ports[k]];
        need[k] = rom_list_find(&q->list, ref) < 0;
        if (need[k] && !has_room(q, a->size, flags)) return ERR_NO_ROOM;
    }
    int at[LINK_PORTS] = {-1, -1};   // where each upload landed (WRITE_END)
    for (int k = 0; k < n; k++) {
        if (!need[k]) continue;
        link_status_t st = fetch ? link_upload_fetch(ports[k], img, a->size, &at[k], NULL)
                                 : link_upload_flags(ports[k], img, a->size, flags, &at[k], NULL);
        if (st && fetch) return st == LINK_E_BUSY ? ERR_WANT_GONE : rom_job_link_word(st);   // one adapter: no take-back
        if (st) {
            // A pair must hold the same images: take back the copies this job added on the other half, found by a
            // fresh LIST, else where its upload said it landed.
            for (int j = 0; j < k; j++) {
                if (!need[j]) continue;
                static ROM_PSRAM_COMBO("rjl2") link_list_t l;
                int i = link_list(ports[j], &l) ? at[j] : rom_list_find(&l, ref);
                link_status_t ds = i >= 0 ? link_delete(ports[j], i) : LINK_E_PROTOCOL;
                if (ds && env->note) {
                    char m[128];
                    snprintf(m, sizeof m, "add: taking back port %d's copy (index %d) failed: %s", ports[j], i,
                             rom_job_link_word(ds));
                    env->note(env->ctx, m);
                }
            }
            return rom_job_link_word(st);
        }
    }
    *index = fetch ? -1 : reported(ports[0], ref);
    return NULL;
}

// Is the WROM container in env->buf (len bytes) the ROM a asks for: header, size, payload crc, sha256 (a->sha256)?
// NULL with *ref its identity (the payload at env->buf + WROM_HEADER), else the error word.
static const char *wrom_checked(const rom_job_args_t *a, const rom_job_env_t *env, uint32_t len, link_ref_t *ref) {
    const uint8_t *h = env->buf, *img = env->buf + WROM_HEADER;
    if (len < WROM_HEADER || le32(h) != WROM_MAGIC || le32(h + 4) != WROM_VERSION || le32(h + 8) != a->size ||
        len != WROM_HEADER + a->size)
        return ERR_BAD_IMAGE;
    *ref = (link_ref_t){le32(h + 12), a->size};
    if (crc32_update(0, img, a->size) != ref->crc) return ERR_CRC;
    sha256_t s;
    uint8_t d[32];
    char hex[65];
    sha256_init(&s);
    sha256_update(&s, img, a->size);
    sha256_final(&s, d);
    sha256_hex(d, hex);
    if (strcmp(hex, a->sha256)) return ERR_SHA;
    return NULL;
}

// Download a's WROM container (by its sha256) into env->buf and check it (wrom_checked).
static const char *download_checked(const rom_job_args_t *a, const rom_job_env_t *env, link_ref_t *ref) {
    uint32_t len = 0;
    if (!env->download(env->ctx, a->sha256, env->buf, env->cap, &len)) return ERR_DOWNLOAD;
    return wrom_checked(a, env, len, ref);
}

// Boot once's last step, the link held since the write: restart the board's one adapter into ref, found by a fresh LIST
// (a once upload deletes the adapter's other once images: the indices move). *index: where it is in the next report.
static const char *boot_restart(link_ref_t ref, int *index) {
    int bus, ports[LINK_PORTS];
    const char *why;
    if (!rom_job_targets(&s_scan, &bus, ports, &why)) return why;   // add_write's look
    static ROM_PSRAM_COMBO("rjl3") link_list_t l;
    link_status_t st = link_list(ports[0], &l);
    if (st) return rom_job_link_word(st);
    int i = rom_list_find(&l, ref);
    if (i < 0) return ERR_NOT_FOUND;
    if ((st = link_restart(ports[0], i))) return rom_job_link_word(st);
    *index = rom_reported_index(&l, i);
    return NULL;
}

// add (flags 0) and boot (LINK_UPLOAD_ONCE): a first look at the board (so a job that can't be done isn't downloaded
// for nothing), the download and its checks, then the write (add_write looks again). A boot job given its crc that
// finds the image there already only restarts into it: no download.
static const char *add_image(const rom_job_args_t *a, const rom_job_env_t *env, uint8_t flags, int *index) {
    if (!env->buf || env->cap < ROM_WROM_MAX) return ERR_NO_MEMORY;
    int bus, ports[LINK_PORTS], n;
    const char *why;
    scan();
    if (!(n = rom_job_targets(&s_scan, &bus, ports, &why))) return why;
    if ((flags & LINK_UPLOAD_ONCE) && (why = boot_refused(bus, ports))) return why;
    if (bus != a->bus) return ERR_WRONG_BUS;
    const char *err;
    if (a->has_crc && rom_list_find(&s_scan.port[ports[0]].list, a->ref) >= 0) {
        link_lock(UINT32_MAX);
        err = boot_restart(a->ref, index);   // a fresh LIST: not there any more is "not found"
        link_unlock();
        if (err) *index = -1;
        return err;
    }
    link_ref_t ref;
    if ((why = download_checked(a, env, &ref))) return why;
    if (a->has_crc && ref.crc != a->ref.crc) return ERR_CRC;   // the web's crc isn't the ROM's

    link_lock(UINT32_MAX);   // from the look below to the last write (boot: the restart): the console waits
    err = add_write(a, env, env->buf + WROM_HEADER, ref, flags, false, index);
    if (!err && (flags & LINK_UPLOAD_ONCE)) err = boot_restart(ref, index);
    link_unlock();
    if (err) *index = -1;
    return err;
}

static const char *job_add(const rom_job_args_t *a, const rom_job_env_t *env, int *index) {
    return add_image(a, env, 0, index);
}

// Boot once: the ROM onto the board's one adapter as a once image unless it holds it already (once or kept: then
// nothing is written), then the Amiga restarted into it (boot_restart). With the optional crc arg an image already
// there is found without the download; without it the crc comes with the download (then left alone if there).
static const char *job_boot(const rom_job_args_t *a, const rom_job_env_t *env, int *index) {
    return add_image(a, env, LINK_UPLOAD_ONCE, index);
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

// The settings to every adapter of the board (both of a pair: they must answer alike). A pair is written A then B;
// if B fails A already has the new settings: the job fails and the web asks again (the write is idempotent).
static const char *job_menu(const rom_job_args_t *a, const rom_job_env_t *env, int n, const int *ports) {
    static ROM_PSRAM_COMBO("rjblob") uint8_t blob[MENU_BUF_SIZE];   // (PSRAM: an output only)
    uint32_t len = menu_config_build(&a->cfg, blob, sizeof blob);
    if (!len) return ERR_MENU_FIT;
    for (int k = 0; k < n; k++) {
        link_status_t st = link_menu_set(ports[k], blob, (uint16_t)len);
        if (!st) continue;
        if (k > 0 && env->note) env->note(env->ctx, "menu: the second adapter refused: the pair's settings differ");
        if (st == LINK_E_UNKNOWN) return ERR_MENU_OLD;   // no such command: firmware from before the menu
        if (st == LINK_E_ARGS) return ERR_MENU_FIT;      // the adapter takes less than that
        return st == LINK_E_FLASH ? "adapter error" : rom_job_link_word(st);
    }
    return NULL;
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

// ---------------------------------------------------------------------------------------------------------------
// The boot menu's fetch

// The want of one port's last answers, if it names an image of a ROM size (proto 4 only).
static bool port_want(const rom_port_t *q, link_ref_t *w) {
    if (q->hello.proto < LINK_PROTO_WANT || !q->hello.want_size || !rom_size(q->hello.want_size)) return false;
    *w = (link_ref_t){q->hello.want_crc, q->hello.want_size};
    return true;
}

bool rom_fetch_wanted(const rom_board_t *b, link_ref_t *want) {
    int bus, ports[LINK_PORTS];
    const char *why;
    if (rom_job_targets(b, &bus, ports, &why) != 1 || bus != 16) return false;   // Boot once's rule: 16-bit only
    return port_want(&b->port[ports[0]], want);
}

// The fresh look (s_scan) still names want.
static bool still_wanted(link_ref_t want) {
    link_ref_t w;
    return rom_fetch_wanted(&s_scan, &w) && w.crc == want.crc && w.size == want.size;
}

bool rom_fetch_due(rom_fetch_gate_t *g, const rom_board_t *b, uint32_t now_ms, link_ref_t *want) {
    link_ref_t w;
    if (!rom_fetch_wanted(b, &w)) { g->seen = g->tried = false; return false; }   // gone: the next one is a new choice
    if (!g->seen || w.crc != g->want.crc || w.size != g->want.size) {
        g->seen = true;
        g->tried = false;
        g->want = w;
        g->seen_ms = now_ms;
    } else if (g->tried && now_ms - g->seen_ms >= ROM_FETCH_AGAIN_MS) {
        g->tried = false;   // never seen gone, but the old choice has timed out on the Amiga: chosen again
        g->seen_ms = now_ms;
    }
    if (g->tried) return false;
    *want = w;
    return true;
}

void rom_fetch_tried(rom_fetch_gate_t *g, link_ref_t want, uint32_t now_ms) {
    if (!g->seen || want.crc != g->want.crc || want.size != g->want.size) {
        g->seen = true;
        g->want = want;
        g->seen_ms = now_ms;
    }
    g->tried = true;
}

static bool sha_hex_ok(const char *s) {
    if (strlen(s) != 64) return false;
    for (int i = 0; i < 64; i++)
        if (hexval(s[i]) < 0 || (s[i] >= 'A' && s[i] <= 'F')) return false;   // the web's lower case
    return true;
}

const char *rom_fetch_run(link_ref_t want, const rom_job_env_t *env) {
    if (!env->buf || env->cap < ROM_WROM_MAX) return ERR_NO_MEMORY;
    if (!env->download_ref) return ERR_DOWNLOAD;
    if (!rom_size(want.size)) return ERR_BAD_IMAGE;
    // as a boot job of this ROM would be: a once image, 16-bit, its crc known
    static ROM_PSRAM_COMBO("rjfetch") rom_job_args_t a;   // (PSRAM, not zeroed: cleared below)
    memset(&a, 0, sizeof a);
    a.kind = RJ_BOOT;
    a.size = want.size;
    a.bus = 16;
    a.has_crc = true;
    a.ref = want;
    int bus, ports[LINK_PORTS], index = -1;
    const char *why;
    link_lock(UINT32_MAX);
    scan();
    link_unlock();
    if (!rom_job_targets(&s_scan, &bus, ports, &why)) return why;
    if ((why = boot_refused(bus, ports))) return why;
    if (!still_wanted(want)) return ERR_WANT_GONE;
    char sha[65] = "";
    uint32_t len = 0;
    if (!env->download_ref(env->ctx, want, env->buf, env->cap, &len, sha)) return ERR_DOWNLOAD;
    if (!sha_hex_ok(sha)) return ERR_BAD_IMAGE;   // no X-Rom-Sha256 to check it by
    memcpy(a.sha256, sha, 65);
    link_ref_t ref;
    if ((why = wrom_checked(&a, env, len, &ref))) return why;
    if (ref.crc != want.crc) return ERR_CRC;   // the library's answer isn't the ROM the menu asked for
    link_lock(UINT32_MAX);   // from the look to the last frame: the console waits
    why = add_write(&a, env, env->buf + WROM_HEADER, ref, LINK_UPLOAD_ONCE, true, &index);
    link_unlock();
    return why;
}

rc_job_result_t rom_job_run(const rc_job_t *j, const rom_job_env_t *env) {
    static ROM_PSRAM_COMBO("rjargs") rom_job_args_t a;   // (PSRAM, not zeroed: rom_job_parse clears it first)
    rc_job_result_t r;
    memset(&r, 0, sizeof r);
    r.seq = j->seq > 0 ? (uint32_t)j->seq : 0;
    r.index = -1;
    const char *err = NULL;
    int index = -1;
    if (j->args_too_big && !strcmp(j->kind, "menu")) {
        err = ERR_MENU_FIT;   // rc_poll couldn't take the args whole: more than a valid menu can be
    } else if (!j->kind[0] || !rom_job_parse(j->kind, j->args, &a)) {
        err = ERR_BAD_JOB;
    } else {
        // A job holds the link while it works on the adapters (the console waits; the watch doesn't run while a job
        // does). An add doesn't hold it through its download, a fetch not through its upload.
        if (a.kind == RJ_ADD) {
            err = job_add(&a, env, &index);
        } else if (a.kind == RJ_BOOT) {
            err = job_boot(&a, env, &index);
        } else if (a.kind == RJ_RESCUE) {
            // its own locking (the link held for the whole rescue: the adapter is halted, then reset)
            err = env->rescue ? env->rescue(env->ctx, a.port) : ROM_JOB_ERR_NO_SWD;
        } else if (a.kind == RJ_FWADAPTER) {
            // its own look at the adapters and its own locking (the link held for each upload, not the restarts' wait)
            err = env->fw_adapter ? env->fw_adapter(env->ctx, a.port) : ERR_BAD_JOB;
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
            } else if (a.kind == RJ_MENU) {
                err = job_menu(&a, env, n, ports);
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

// ---------------------------------------------------------------------------------------------------------------
// The boot menu's ROM: folder: a page of the library

#define ERR_PAGE_BAD   "the server's page doesn't parse"

bool rom_page_wanted(const rom_board_t *b, rom_page_want_t *want) {
    int bus, ports[LINK_PORTS];
    const char *why;
    if (rom_job_targets(b, &bus, ports, &why) != 1 || bus != 16) return false;   // the folder: 16-bit boards only
    const link_hello_t *h = &b->port[ports[0]].hello;
    if (h->proto < LINK_PROTO_PAGE || !h->want_page || !h->want_limit) return false;
    *want = (rom_page_want_t){ports[0], h->want_offset, h->want_limit};
    return true;
}

// The gate's key for a page want: {offset, limit} (and the port, folded in: one adapter of a 16-bit board).
static link_ref_t page_key(rom_page_want_t w) { return (link_ref_t){w.offset, (uint32_t)w.limit | (uint32_t)w.port << 8}; }

bool rom_page_due(rom_fetch_gate_t *g, const rom_board_t *b, uint32_t now_ms, rom_page_want_t *want) {
    rom_page_want_t w;
    if (!rom_page_wanted(b, &w)) { g->seen = g->tried = false; g->fails = 0; return false; }
    link_ref_t k = page_key(w);
    if (!g->seen || k.crc != g->want.crc || k.size != g->want.size) {
        g->seen = true;
        g->tried = false;
        g->fails = 0;
        g->want = k;
        g->seen_ms = now_ms;
    } else if (g->tried && g->fails <= ROM_PAGE_RETRIES && now_ms - g->tried_ms >= ROM_PAGE_RETRY_MS) {
        g->tried = false;   // a quick retry: the adapter still waits for it
    } else if (g->tried && now_ms - g->seen_ms >= ROM_FETCH_AGAIN_MS) {
        g->tried = false;   // the adapter's 60 s no-progress rule has ended the old request: a retry (Return) stands
        g->fails = 0;
        g->seen_ms = now_ms;
    }
    if (g->tried) return false;
    *want = w;
    return true;
}

void rom_page_tried(rom_fetch_gate_t *g, rom_page_want_t want, bool ok, uint32_t now_ms) {
    if (ok) { g->seen = g->tried = false; g->fails = 0; return; }   // taken: the same offset asked again is new
    link_ref_t k = page_key(want);
    if (!g->seen || k.crc != g->want.crc || k.size != g->want.size) {
        g->seen = true;
        g->want = k;
        g->seen_ms = now_ms;
        g->fails = 0;
    }
    g->tried = true;
    if (g->fails < 255) g->fails++;
    g->tried_ms = now_ms;
}

// A UTF-8 sequence's code point at p (*len its bytes), or -1 for a malformed one (*len 1: the byte skipped).
static int32_t utf8_at(const char *p, int *len) {
    const unsigned char *u = (const unsigned char *)p;
    int n = u[0] >= 0xC2 && u[0] <= 0xDF ? 2 : u[0] >= 0xE0 && u[0] <= 0xEF ? 3 : u[0] >= 0xF0 && u[0] <= 0xF4 ? 4 : 0;
    *len = 1;
    if (!n) return -1;
    int32_t cp = u[0] & (0x7F >> n);
    for (int i = 1; i < n; i++) {
        if ((u[i] & 0xC0) != 0x80) return -1;
        cp = cp << 6 | (u[i] & 0x3F);
    }
    *len = n;
    return cp;
}

// A library name: the JSON string at p into out as Latin-1 bytes (*len, at most LINK_LIB_NAME_MAX: the rest cut),
// every character that isn't printable Latin-1 (beyond U+00FF, a control, a broken sequence) as '?'. *end just past
// the closing quote. False only if it isn't a whole JSON string.
static bool read_name(const char *p, char *out, uint8_t *len, const char **end) {
    if (*p != '"') return false;
    int n = 0;
    for (p++; *p != '"';) {
        int32_t cp;
        unsigned char c = (unsigned char)*p;
        if (!c) return false;
        if (c == '\\') {
            c = (unsigned char)p[1];
            if (!c) return false;
            if (c == 'u') {
                cp = 0;
                for (int i = 0; i < 4; i++) {
                    int h = hexval(p[2 + i]);
                    if (h < 0) return false;
                    cp = cp << 4 | h;
                }
                p += 6;
                if (cp >= 0xD800 && cp < 0xDC00 && p[0] == '\\' && p[1] == 'u') {   // a surrogate pair: one '?'
                    int lo = 0, ok = 1;
                    for (int i = 0; i < 4; i++) {
                        int h = hexval(p[2 + i]);
                        if (h < 0) { ok = 0; break; }
                        lo = lo << 4 | h;
                    }
                    if (ok && lo >= 0xDC00 && lo < 0xE000) p += 6;
                }
            } else {
                cp = c == '"' || c == '\\' || c == '/' ? c : -1;   // \n, \t and the like: controls
                p += 2;
            }
        } else if (c < 0x80) {
            cp = c;
            p++;
        } else {
            int k;
            cp = utf8_at(p, &k);
            p += k;
        }
        if (!((cp >= 0x20 && cp <= 0x7E) || (cp >= 0xA0 && cp <= 0xFF))) cp = '?';
        if (n < LINK_LIB_NAME_MAX) out[n++] = (char)cp;
    }
    *len = (uint8_t)n;
    *end = p + 1;
    return true;
}

// The {...} starting at p, nested objects and arrays inside it too (strings walked whole): a copy into out, *end just
// past it. False if it isn't one, isn't closed, or doesn't fit.
static bool take_item(const char *p, char *out, size_t cap, const char **end) {
    if (*p != '{') return false;
    const char *q = p;
    int depth = 0;
    for (; *q; q++) {
        if (*q == '"') {
            for (q++; *q && *q != '"'; q += q[0] == '\\' && q[1] ? 2 : 1) {}
            if (!*q) return false;
        } else if (*q == '{' || *q == '[') {
            depth++;
        } else if (*q == '}' || *q == ']') {
            if (--depth == 0) break;
        }
    }
    if (*q != '}' || (size_t)(q - p + 1) >= cap) return false;
    memcpy(out, p, (size_t)(q - p + 1));
    out[q - p + 1] = 0;
    *end = q + 1;
    return true;
}

static bool parse_lib_item(const char *obj, link_lib_entry_t *e) {
    const char *p;
    char crc[16];
    uint32_t v = 0, size;
    if (!(p = find_top(obj, "c")) || !read_string(p, crc, sizeof crc, &p) || strlen(crc) != 8) return false;
    for (int i = 0; i < 8; i++) {
        int h = hexval(crc[i]);
        if (h < 0) return false;
        v = v << 4 | (uint32_t)h;
    }
    if (!(p = find_top(obj, "s")) || !read_u32(p, &size)) return false;
    e->crc = v;
    e->size = size;   // any: the adapter skips a size it can't serve (it still counts for the offsets)
    return (p = find_top(obj, "n")) && read_name(p, e->name, &e->len, &p);
}

bool rom_lib_parse(const char *json, uint8_t limit, rom_lib_page_t *page) {
    const char *p;
    memset(page, 0, sizeof *page);
    if (!(p = find_top(json, "total")) || !read_u32(p, &page->total)) return false;
    if (!(p = find_top(json, "items")) || *p != '[') return false;
    int max = limit < LINK_LIB_PAGE_MAX ? limit : LINK_LIB_PAGE_MAX;
    static ROM_PSRAM_COMBO("rjobj2") char obj[768];   // (static: core0's stack) an item at its longest: a long name, every character \u-escaped
    static ROM_PSRAM_COMBO("rjent") link_lib_entry_t e;
    p = skip_ws(p + 1);
    if (*p == ']') return true;
    for (;;) {
        if (!take_item(p, obj, sizeof obj, &p) || !parse_lib_item(obj, &e)) return false;
        if (page->n < max) page->e[page->n++] = e;   // more than asked: the first ones (still from offset on)
        p = skip_ws(p);
        if (*p == ']') return true;
        if (*p != ',') return false;
        p = skip_ws(p + 1);
    }
}

const char *rom_page_run(rom_page_want_t want, const rom_job_env_t *env) {
    if (!env->library) return ERR_DOWNLOAD;
    static ROM_PSRAM_COMBO("rjhello") link_hello_t h;
    link_status_t st = link_hello(want.port, &h);   // a fresh look (HELLO only: no LIST, ~1 ms)
    if (st) return rom_job_link_word(st);
    if (h.proto < LINK_PROTO_PAGE || !h.want_page || h.want_offset != want.offset || h.want_limit != want.limit)
        return ERR_WANT_GONE;
    uint8_t ask = want.limit < LINK_LIB_PAGE_MAX ? want.limit : LINK_LIB_PAGE_MAX;
    const char *body = env->library(env->ctx, want.offset, ask);   // parsed where it lies (the client's buffer)
    if (!body) return ERR_DOWNLOAD;
    static ROM_PSRAM_COMBO("rjpage") rom_lib_page_t page;   // (rom_lib_parse clears it)
    if (!rom_lib_parse(body, ask, &page)) return ERR_PAGE_BAD;
    st = link_lib_page(want.port, page.total, want.offset, page.e, page.n);
    if (st == LINK_E_BUSY) return ERR_WANT_GONE;   // the menu waits for another offset now, or has left the folder
    return st ? rom_job_link_word(st) : NULL;
}
