// Runs webadf's ROM jobs on the adapters: see rom_jobs.h.
#include "rom_jobs.h"
#include "rom_psram.h"

#include <stdio.h>
#include <string.h>
#include "crc32.h"
#include "json_scan.h"
#include "link_frames.h"
#include "link_retry.h"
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

// The run's look at the adapters (and the boot menu fetch's: still_wanted).
static ROM_PSRAM_COMBO("rjscan") rom_board_t s_scan;   // (a look clears it)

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


static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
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

// ---------------------------------------------------------------------------------------------------------------
// The run (rom_jobs.h "the run"): a job or the boot menu's fetch, one bounded step at a time.

typedef enum {
    P_LOOK,        // HELLO + LIST of each port, one exchange a step, into s_scan; then after_look
    P_FIRST,       // add/boot: the first look's checks (a job that can't be done isn't downloaded for nothing)
    P_DOWNLOAD,    // NET: the WROM container, a ROM_PART_BYTES slice a step
    P_HASH,        // its header, then CRC-32 and SHA-256, ROM_HASH_SLICE bytes a step; the checks
    P_WRITE_LOOK,  // add/boot/fetch: the look under the sequence's hold: the checks, what each port needs
    P_UPLOAD,      // WRITE_BEGIN, WRITE_DATA..., WRITE_END to ports[k], a frame a step
    P_ROLLBACK,    // a pair's upload failed: the copies this run added on the other half taken back (LIST, DELETE)
    P_INDEX,       // add: where it is in the next reported list (LIST)
    P_BOOT_LIST,   // boot: a fresh LIST (a once upload moves the indices) ...
    P_BOOT_GO,     // ... and RESTART into it
    P_OTHER,       // remove, arrange, restart, menu, fetch (copy back): the look's checks, then the kind's phase
    P_REMOVE, P_ARRANGE, P_RESTART, P_MENU,
    P_READ,        // fetch (copy back): READ 512 bytes a step, the CRC-32 as they come
    P_POST_HASH,   // ... the container's SHA-256, ROM_HASH_SLICE a step (the parts' upload names it)
    P_POST,        // NET: ... and the POST to rom-upload, one ROM_POST_PART part a step (or the whole, without parts)
    P_FW,          // fwadapter: env->fw_step
    P_RESCUE,      // rescue: env->rescue_step
    P_DONE,
} phase_t;

typedef struct {
    bool fetch;                // the boot menu's fetch (else a job)
    phase_t phase, after_look;
    int look_port;
    bool look_list;            // the port's LIST next (its HELLO answered)
    rom_need_t need;
    uint32_t at;               // ROM_NEED_WAIT: when
    int seq;                   // the job's
    const char *err;
    int index;
    bool seq_held;             // link_seq_begin'd
    int bus, ports[LINK_PORTS], n, k, j;
    bool need_up[LINK_PORTS];
    int landed[LINK_PORTS];    // where each upload landed (WRITE_END)
    uint8_t flags;             // add 0, boot and fetch LINK_UPLOAD_ONCE
    link_ref_t ref;            // the image's identity (from the container, or the job's)
    int img_i;                 // remove/restart/fetch: its place; the rollback's: the copy to take back
    uint32_t total, got, hashed, crc;
    sha256_t sha;
    char sha_hdr[65];          // the fetch: X-Rom-Sha256
    uint8_t cmd;               // P_UPLOAD's frame next: 0x10, 0x11, 0x12
    uint32_t pos;              // WRITE_DATA's, READ's, MENU_SET's
    uint32_t blob_len;
    char post_sha[65];         // the copy back's container SHA-256 (hex)
    uint8_t post_tries;        // the part's failed requests so far
    link_busy_t busy;
    // The link without waiting (adapter_link.h link_x_*): the exchange in flight, if any (a step that finds its answer
    // not in yet returns, R.need unchanged: the caller steps again); a frame's BUSY asked about by a HELLO (fr_hello);
    // the look's HELLO a quick probe (a port with no 5 V sense, gone quiet: a timeout is "off").
    link_x_t x;
    bool fr_hello, look_probe;
    bool want_hold;            // the sequence wanted (hold): taken at a step's start once the other core lets it
} run_t;

// The run's state, and its own buffers: PSRAM on the combined board (ROM_PSRAM_COMBO: cleared at each start). Whether
// one runs is s_active, SRAM (zeroed at boot: read before any start).
static ROM_PSRAM_COMBO("rjrun") run_t R;
static ROM_PSRAM_COMBO("rjargs") rom_job_args_t A;
static ROM_PSRAM_COMBO("rjblob") uint8_t s_blob[MENU_BUF_SIZE];   // the menu job's blob
static ROM_PSRAM_COMBO("rjreq") uint8_t s_req[LINK_UPLOAD_FRAME];   // the frame being sent (the largest: WRITE_DATA)
static ROM_PSRAM_COMBO("rjlist") link_list_t s_list;
static bool s_active;

_Static_assert(LINK_MENU_SET_FRAME <= LINK_UPLOAD_FRAME && LINK_ARRANGE_FRAME_MAX <= LINK_UPLOAD_FRAME &&
               LINK_READ_FRAME <= LINK_UPLOAD_FRAME, "every frame of the run fits s_req");

static uint32_t now(const rom_job_env_t *env) { return env->now ? env->now(env->ctx) : 0; }

static void note(const rom_job_env_t *env, const char *msg) { if (env->note) env->note(env->ctx, msg); }

static void enter(phase_t p) {
    R.phase = p;
    R.need = p == P_DOWNLOAD || p == P_POST ? ROM_NEED_NET : ROM_NEED_LOCAL;
    R.cmd = 0;
    R.pos = 0;
    memset(&R.busy, 0, sizeof R.busy);
}

static void finish(const char *err) {
    link_x_cancel(&R.x);   // (an exchange given up in flight: its answer dropped before the port's next request)
    R.fr_hello = R.want_hold = false;
    if (R.seq_held) { link_seq_end(); R.seq_held = false; }
    R.err = err;
    if (err) R.index = -1;
    R.phase = P_DONE;
    R.need = ROM_NEED_DONE;
    s_active = false;
}

// A fresh look at both ports (the watch's may be seconds old), then `then`.
static void look(phase_t then) {
    memset(&s_scan, 0, sizeof s_scan);
    R.after_look = then;
    R.look_port = 0;
    R.look_list = false;
    enter(P_LOOK);
}

// One exchange of the look (or its answer not in yet: false, the same exchange next step). True when it is whole.
static bool look_step(void) {
    int p = R.look_port;
    rom_port_t *q = &s_scan.port[p];
    link_status_t s;
    if (!R.look_list) {
        if (!link_x_busy(&R.x)) {   // a HELLO to start: is the port powered at all (its sense, never a wait)?
            int pw = link_power_state(p);
            if (pw == 0) { q->powered = false; return ++R.look_port >= LINK_PORTS; }
            R.look_probe = pw < 0;
        }
        s = link_x_hello(&R.x, p, &q->hello, R.look_probe ? LINK_PROBE_MS : LINK_WAIT_LONG);
        if (s == LINK_E_PENDING) return false;
        if (R.look_probe && s == LINK_E_TIMEOUT) { q->powered = false; return ++R.look_port >= LINK_PORTS; }   // off
        q->powered = true;
        q->hello_st = s;
        if (!s) { R.look_list = true; return false; }
        q->list_st = s;
    } else {
        s = link_x_list(&R.x, p, &q->list, LINK_WAIT_LONG);
        if (s == LINK_E_PENDING) return false;
        q->list_st = s;
        R.look_list = false;
    }
    return ++R.look_port >= LINK_PORTS;
}

// The hold over the adapters from a look to the last frame (rom_jobs.h: link_seq_begin).
// Never waited for: taken now if the other core lets it, else at the start of a later step (rom_run_step), before
// anything goes to the adapters under it.
static void hold(void) {
    R.want_hold = true;
    if (!R.seq_held) R.seq_held = link_seq_begin(0);
}
static void let_go(void) {
    R.want_hold = false;
    if (R.seq_held) { link_seq_end(); R.seq_held = false; }
}

#define FRAME_PENDING (-1)

// One try of the frame in s_req (n bytes) on port: the link's status, or FRAME_PENDING when it is to be tried again
// (R.need: LOCAL at once, WAIT until R.at). once: no BUSY wait at all (the boot menu's fetch, a READ); else BUSY is
// what link_retry.h says, one answer at a time (link_busy_next), its waits timers: the banner or the menu up to
// max_wait_ms, a romnet session's few ms, a compaction's tries.
// Without waiting (link_x_call): an answer not in yet is FRAME_PENDING too, the same frame looked for at the next step
// (the caller builds s_req the same way each time; it goes out once). A BUSY's HELLO the same.
static int frame(const rom_job_env_t *env, int port, size_t n, uint8_t *out, size_t max, size_t *got, uint32_t ready_ms,
                 uint32_t max_wait_ms, bool once) {
    link_status_t s;
    if (!R.fr_hello) {
        s = link_x_call(&R.x, port, s_req, n, out, max, got, ready_ms);
        if (s == LINK_E_PENDING) return FRAME_PENDING;
        if (s != LINK_E_BUSY || once) { memset(&R.busy, 0, sizeof R.busy); return s; }
        R.fr_hello = true;   // which BUSY: a HELLO next (now, unless its answer takes a while)
    }
    link_hello_t h;
    link_status_t hs = link_x_hello(&R.x, port, &h, LINK_WAIT_QUICK);
    if (hs == LINK_E_PENDING) return FRAME_PENDING;
    R.fr_hello = false;
    link_held_t held = hs == LINK_E_BUSY ? LINK_HELD_SESSION : hs == LINK_OK && h.phase != 0 ? LINK_HELD_MENU : LINK_HELD_NO;
    uint32_t waited = R.busy.waited, wait;
    if ((s = link_busy_next(&R.busy, held, max_wait_ms, &wait))) { memset(&R.busy, 0, sizeof R.busy); return s; }
    if (held == LINK_HELD_MENU && waited % 30000 == 0) {
        char m[112];
        snprintf(m, sizeof m, "adapter %c is showing the banner or boot menu: waiting for it (%lu s so far)", 'A' + port,
                 (unsigned long)(waited / 1000));
        note(env, m);
    }
    R.at = now(env) + wait;
    R.need = wait ? ROM_NEED_WAIT : ROM_NEED_LOCAL;
    return FRAME_PENDING;
}

// The commands that take one argument (DELETE 0x05, RESTART 0x07: 0xff the banner), BUSY waited LINK_BUSY_WAIT_MS.
static int frame_one(const rom_job_env_t *env, int port, uint8_t cmd, int a) {
    if (a < 0 || a > 255) return LINK_E_ARGS;
    s_req[0] = cmd;
    s_req[1] = (uint8_t)a;
    return frame(env, port, 2, NULL, 0, NULL, LINK_WAIT_LONG, LINK_BUSY_WAIT_MS, false);
}

// --- add, boot, the boot menu's fetch ---

// The first look's checks (add, boot): then the download, or (a boot job given its crc that finds the image there
// already) straight to the restart, no download.
static void first_checks(const rom_job_env_t *env) {
    const char *why;
    if (!(R.n = rom_job_targets(&s_scan, &R.bus, R.ports, &why))) { finish(why); return; }
    if ((R.flags & LINK_UPLOAD_ONCE) && (why = boot_refused(R.bus, R.ports))) { finish(why); return; }
    if (R.bus != A.bus) { finish(ERR_WRONG_BUS); return; }
    if (A.has_crc && rom_list_find(&s_scan.port[R.ports[0]].list, A.ref) >= 0) {
        R.ref = A.ref;
        hold();
        enter(P_BOOT_LIST);   // a fresh LIST: not there any more is "not found"
        return;
    }
    R.total = WROM_HEADER + A.size;
    enter(P_DOWNLOAD);
}

// The fetch's first look (the want still standing, on a board that can boot it), then the download.
static void fetch_checks(void) {
    const char *why;
    if (!rom_job_targets(&s_scan, &R.bus, R.ports, &why)) { finish(why); return; }
    if ((why = boot_refused(R.bus, R.ports))) { finish(why); return; }
    if (!still_wanted(A.ref)) { finish(ERR_WANT_GONE); return; }
    R.total = WROM_HEADER + A.size;
    enter(P_DOWNLOAD);
}

// The container's header as far as it has come (its first 16 bytes): the ROM asked for, of the size asked for.
static bool header_ok(const rom_job_env_t *env) {
    const uint8_t *h = env->buf;
    return R.got >= WROM_HEADER && le32(h) == WROM_MAGIC && le32(h + 4) == WROM_VERSION && le32(h + 8) == A.size;
}

static void download_step(const rom_job_env_t *env) {
    uint32_t want = R.total - R.got;
    if (want > ROM_PART_BYTES) want = ROM_PART_BYTES;
    uint32_t got = 0;
    static char sha[65];
    sha[0] = 0;
    if (!env->part || !env->part(env->ctx, R.fetch ? NULL : A.sha256, A.ref, R.got, want, env->buf + R.got,
                                 env->cap - R.got, &got, sha)) {
        finish(ERR_DOWNLOAD);
        return;
    }
    if (R.fetch) {   // every slice must name the same ROM (the library can't change under the download)
        if (R.got == 0) memcpy(R.sha_hdr, sha, sizeof R.sha_hdr);
        else if (strcmp(sha, R.sha_hdr)) { finish(ERR_BAD_IMAGE); return; }
    }
    bool whole = R.got == 0 && got > want;   // a server from before the slices: the whole container at once
    R.got += got;
    if (!header_ok(env) && R.got >= WROM_HEADER) { finish(ERR_BAD_IMAGE); return; }   // not this ROM: no further
    if (whole || got < want || R.got >= R.total) {   // (shorter than asked: the container ends there)
        R.hashed = 0;
        enter(P_HASH);
    }
}

// The payload's CRC-32 and SHA-256, a slice a step; then the checks (wrom_checked's: header, size, crc, sha256).
static void hash_step(const rom_job_env_t *env) {
    const uint8_t *img = env->buf + WROM_HEADER;
    if (R.hashed == 0) {
        if (!header_ok(env) || R.got != WROM_HEADER + A.size) { finish(ERR_BAD_IMAGE); return; }
        if (R.fetch && !sha_hex_ok(R.sha_hdr)) { finish(ERR_BAD_IMAGE); return; }   // no X-Rom-Sha256 to check it by
        R.crc = 0;
        sha256_init(&R.sha);
    }
    uint32_t n = A.size - R.hashed;
    if (n > ROM_HASH_SLICE) n = ROM_HASH_SLICE;
    R.crc = crc32_update(R.crc, img + R.hashed, n);
    sha256_update(&R.sha, img + R.hashed, n);
    R.hashed += n;
    if (R.hashed < A.size) return;
    R.ref = (link_ref_t){le32(env->buf + 12), A.size};
    if (R.crc != R.ref.crc) { finish(ERR_CRC); return; }
    uint8_t d[32];
    char hex[65];
    sha256_final(&R.sha, d);
    sha256_hex(d, hex);
    if (strcmp(hex, R.fetch ? R.sha_hdr : A.sha256)) { finish(ERR_SHA); return; }
    if (R.fetch) memcpy(A.sha256, R.sha_hdr, sizeof A.sha256);
    // the web's crc (boot), the menu's want (fetch): the image must be the one they named
    if ((A.has_crc || R.fetch) && R.ref.crc != A.ref.crc) { finish(ERR_CRC); return; }
    hold();   // from the look below to the last write (boot: the restart): the console waits
    look(P_WRITE_LOOK);
}

// The download took a while: look again. A port that holds it already (the job came again after a reboot that beat
// the ack) is left alone; every other one needs the room before anything is written. A boot job adds it as a once
// image, only where the board can boot it; the boot menu's fetch only while the menu still wants it.
static void write_checks(void) {
    const char *why;
    if (!(R.n = rom_job_targets(&s_scan, &R.bus, R.ports, &why))) { finish(why); return; }
    if ((R.flags & LINK_UPLOAD_ONCE) && (why = boot_refused(R.bus, R.ports))) { finish(why); return; }
    if (R.bus != A.bus) { finish(ERR_WRONG_BUS); return; }
    if (R.fetch && !still_wanted(R.ref)) { finish(ERR_WANT_GONE); return; }
    if (R.fetch && rom_list_find(&s_scan.port[R.ports[0]].list, R.ref) >= 0) { finish(ERR_ON_BOARD); return; }
    for (int k = 0; k < R.n; k++) {
        const rom_port_t *q = &s_scan.port[R.ports[k]];
        R.need_up[k] = rom_list_find(&q->list, R.ref) < 0;
        R.landed[k] = -1;
        if (R.need_up[k] && !has_room(q, A.size, R.flags)) { finish(ERR_NO_ROOM); return; }
    }
    R.k = -1;
    enter(P_UPLOAD);
}

static void after_uploads(void) {
    if (R.fetch) { finish(NULL); return; }   // the menu boots it: no LIST in its way, no index
    enter(R.flags & LINK_UPLOAD_ONCE ? P_BOOT_LIST : P_INDEX);
}

// One frame of the upload to ports[k] (WRITE_BEGIN, a WRITE_DATA, WRITE_END), the waits link_upload_waits' (the
// fetch: none, each frame once). Then the next port that needs it.
static void upload_step(const rom_job_env_t *env) {
    if (R.cmd == 0) {   // the next port that lacks it
        while (++R.k < R.n && !R.need_up[R.k]) {}
        if (R.k >= R.n) { after_uploads(); return; }
        R.cmd = 0x10;
        R.pos = 0;
    }
    int port = R.ports[R.k];
    const uint8_t *img = env->buf + WROM_HEADER;
    size_t n;
    uint32_t piece = 0;
    if (R.cmd == 0x10) {
        s_req[0] = 0x10;
        put_le32(s_req + 1, A.size);
        put_le32(s_req + 5, R.ref.crc);   // (the payload's CRC-32: checked above)
        s_req[9] = R.flags;
        n = R.flags ? 10 : 9;            // an adapter before proto 3 takes the 8-byte form only
    } else if (R.cmd == 0x11) {
        piece = A.size - R.pos < LINK_UPLOAD_BLOCK ? A.size - R.pos : LINK_UPLOAD_BLOCK;
        s_req[0] = 0x11;
        put_le32(s_req + 1, R.pos);
        memcpy(s_req + 5, img + R.pos, piece);
        n = 5 + piece;
    } else {
        s_req[0] = 0x12;
        n = 1;
    }
    uint32_t ready_ms, max_wait_ms;
    link_upload_waits(R.cmd, &ready_ms, &max_wait_ms);
    if (R.fetch) ready_ms = R.cmd == 0x10 ? LINK_WAIT_WRITE_BEGIN : LINK_WAIT_LONG;
    uint8_t b[8];
    size_t got = 0;
    int st = frame(env, port, n, b, sizeof b, &got, ready_ms, max_wait_ms, R.fetch);
    if (st == FRAME_PENDING) return;
    if (!st && R.cmd == 0x12 && got < 1) st = LINK_E_PROTOCOL;
    if (st) {
        // the fetch: one adapter, no take-back; BUSY is the want gone (Esc on the Amiga, its timeout)
        if (R.fetch) { finish(st == LINK_E_BUSY ? ERR_WANT_GONE : rom_job_link_word(st)); return; }
        R.err = rom_job_link_word((link_status_t)st);
        R.j = -1;
        enter(P_ROLLBACK);
        return;
    }
    if (R.cmd == 0x10) { R.cmd = 0x11; return; }
    if (R.cmd == 0x11) {
        R.pos += piece;
        if (R.pos >= A.size) R.cmd = 0x12;
        return;
    }
    R.landed[R.k] = (int8_t)b[0];
    R.cmd = 0;   // the next port
}

// A pair must hold the same images: the copies this run added on the other half taken back, found by a fresh LIST,
// else where its upload said it landed. Two steps a copy: the LIST, the DELETE (R.pos 0, 1).
static void rollback_step(const rom_job_env_t *env) {
    if (R.pos == 0) {
        if (!link_x_busy(&R.x)) {   // (the next copy: once, not again while its LIST is under way)
            while (++R.j < R.k && !R.need_up[R.j]) {}
            if (R.j >= R.k) { finish(R.err); return; }
        }
        link_status_t ls = link_x_list(&R.x, R.ports[R.j], &s_list, LINK_WAIT_LONG);
        if (ls == LINK_E_PENDING) return;
        R.img_i = ls ? R.landed[R.j] : rom_list_find(&s_list, R.ref);
        R.pos = 1;
        return;
    }
    int st = R.img_i >= 0 ? frame_one(env, R.ports[R.j], 0x05, R.img_i) : LINK_E_PROTOCOL;
    if (st == FRAME_PENDING) return;
    if (st) {
        char m[128];
        snprintf(m, sizeof m, "add: taking back port %d's copy (index %d) failed: %s", R.ports[R.j], R.img_i,
                 rom_job_link_word((link_status_t)st));
        note(env, m);
    }
    R.pos = 0;
    memset(&R.busy, 0, sizeof R.busy);
}

// --- the job ---

// add's index: where it is in the next reported list (ports[0]'s list, read now).
static void index_step(void) {
    link_status_t ls = link_x_list(&R.x, R.ports[0], &s_list, LINK_WAIT_LONG);
    if (ls == LINK_E_PENDING) return;
    R.index = ls ? -1 : rom_reported_index(&s_list, rom_list_find(&s_list, R.ref));
    finish(NULL);
}

// Boot once's last steps, the link held since the write: a fresh LIST of the board's one adapter (a once upload deletes
// the adapter's other once images: the indices move), then RESTART into it. index: where it is in the next report.
static void boot_list_step(void) {
    link_status_t st = link_x_list(&R.x, R.ports[0], &s_list, LINK_WAIT_LONG);
    if (st == LINK_E_PENDING) return;
    if (st) { finish(rom_job_link_word(st)); return; }
    if ((R.img_i = rom_list_find(&s_list, R.ref)) < 0) { finish(ERR_NOT_FOUND); return; }
    enter(P_BOOT_GO);
}
static void boot_go_step(const rom_job_env_t *env) {
    int st = frame_one(env, R.ports[0], 0x07, R.img_i);
    if (st == FRAME_PENDING) return;
    if (st) { finish(rom_job_link_word((link_status_t)st)); return; }
    R.index = rom_reported_index(&s_list, R.img_i);
    finish(NULL);
}

// remove, arrange, restart, menu, fetch: the look's targets, then the kind's phase.
static void other_checks(const rom_job_env_t *env) {
    const char *why;
    if (!(R.n = rom_job_targets(&s_scan, &R.bus, R.ports, &why))) { finish(why); return; }
    R.k = 0;
    switch (A.kind) {
    case RJ_REMOVE: enter(P_REMOVE); break;
    case RJ_ARRANGE: enter(P_ARRANGE); break;
    case RJ_RESTART:
        if (R.bus != 16) { finish(ERR_NOT_32); return; }
        R.img_i = -1;
        if (!A.menu && (R.img_i = rom_list_find(&s_scan.port[R.ports[0]].list, A.ref)) < 0) { finish(ERR_NOT_FOUND); return; }
        enter(P_RESTART);
        break;
    case RJ_MENU:
        // The settings to every adapter of the board (both of a pair: they must answer alike), A then B.
        if (!(R.blob_len = menu_config_build(&A.cfg, s_blob, sizeof s_blob))) { finish(ERR_MENU_FIT); return; }
        enter(P_MENU);
        break;
    default:   // RJ_FETCH
        if (!env->buf || env->cap < WROM_HEADER + A.ref.size) { finish(ERR_NO_MEMORY); return; }
        if ((R.img_i = rom_list_find(&s_scan.port[R.ports[0]].list, A.ref)) < 0) { finish(ERR_NOT_FOUND); return; }
        R.crc = 0;
        enter(P_READ);
        break;
    }
}

// DELETE on each adapter holding it (none holding it: done already).
static void remove_step(const rom_job_env_t *env) {
    if (R.k >= R.n) { finish(NULL); return; }
    int i = rom_list_find(&s_scan.port[R.ports[R.k]].list, A.ref);
    if (i < 0) { R.k++; return; }   // not there (gone already): nothing to do
    int st = frame_one(env, R.ports[R.k], 0x05, i);
    if (st == FRAME_PENDING) return;
    if (st) { finish(rom_job_link_word((link_status_t)st)); return; }
    R.k++;
    memset(&R.busy, 0, sizeof R.busy);
}

static void arrange_step(const rom_job_env_t *env) {
    if (R.k >= R.n) { finish(NULL); return; }
    size_t n = link_frame_arrange(s_req, A.order, A.n_order, A.has_default ? &A.def : NULL);
    int st = n ? frame(env, R.ports[R.k], n, NULL, 0, NULL, LINK_WAIT_LONG, LINK_BUSY_WAIT_MS, false) : LINK_E_ARGS;
    if (st == FRAME_PENDING) return;
    if (st) { finish(rom_job_link_word((link_status_t)st)); return; }
    R.k++;
}

static void restart_step(const rom_job_env_t *env) {
    int st = frame_one(env, R.ports[0], 0x07, R.img_i < 0 ? 0xff : R.img_i);
    if (st == FRAME_PENDING) return;
    finish(st ? rom_job_link_word((link_status_t)st) : NULL);
}

// A MENU_SET piece a step (link_menu_set's frames); the last commits on the adapter. A pair is written A then B; if B
// fails A already has the new settings: the job fails and the web asks again (the write is idempotent).
static void menu_step(const rom_job_env_t *env) {
    if (R.k >= R.n) { finish(NULL); return; }
    uint32_t k = R.blob_len - R.pos < LINK_MENU_PIECE ? R.blob_len - R.pos : LINK_MENU_PIECE;
    size_t n = link_frame_menu_set(s_req, (uint16_t)R.pos, (uint16_t)R.blob_len, s_blob + R.pos, k);
    int st = frame(env, R.ports[R.k], n, NULL, 0, NULL, LINK_WAIT_LONG, LINK_BUSY_WAIT_MS, false);
    if (st == FRAME_PENDING) return;
    if (st) {
        if (R.k > 0) note(env, "menu: the second adapter refused: the pair's settings differ");
        if (st == LINK_E_UNKNOWN) finish(ERR_MENU_OLD);       // no such command: firmware from before the menu
        else if (st == LINK_E_ARGS) finish(ERR_MENU_FIT);     // the adapter takes less than that
        else finish(st == LINK_E_FLASH ? "adapter error" : rom_job_link_word((link_status_t)st));
        return;
    }
    R.pos += k;
    if (R.pos >= R.blob_len) { R.pos = 0; R.k++; }
    memset(&R.busy, 0, sizeof R.busy);
}

// fetch (copy back): READ the image from the first adapter, LINK_READ_MAX a step, into the buffer behind the header.
static void read_step(const rom_job_env_t *env) {
    uint8_t *img = env->buf + WROM_HEADER;
    if (R.pos < A.ref.size) {
        uint32_t k = A.ref.size - R.pos < LINK_READ_MAX ? A.ref.size - R.pos : LINK_READ_MAX;
        size_t got = 0;
        int st = frame(env, R.ports[0], link_frame_read(s_req, A.ref, R.pos, (uint16_t)k), img + R.pos, k, &got,
                       LINK_WAIT_LONG, 0, true);
        if (st == FRAME_PENDING) return;   // (its answer not in yet: the same READ looked for next step)
        if (!st && got != k) st = LINK_E_PROTOCOL;
        if (st) { finish(rom_job_link_word((link_status_t)st)); return; }
        R.crc = crc32_update(R.crc, img + R.pos, k);
        R.pos += k;
        if (R.pos < A.ref.size) return;
    }
    if (R.crc != A.ref.crc) { finish(ERR_CRC); return; }
    put_le32(env->buf, WROM_MAGIC);
    put_le32(env->buf + 4, WROM_VERSION);
    put_le32(env->buf + 8, A.ref.size);
    put_le32(env->buf + 12, A.ref.crc);
    R.index = rom_reported_index(&s_scan.port[R.ports[0]].list, R.img_i);
    let_go();   // the upload is network only: the console gets the link meanwhile
    if (!env->upload_part) { enter(P_POST); return; }
    sha256_init(&R.sha);
    R.hashed = 0;
    enter(P_POST_HASH);
}

// The container's SHA-256 for the parts' upload, a slice a step.
static void post_hash_step(const rom_job_env_t *env) {
    const uint32_t total = WROM_HEADER + A.ref.size;
    uint32_t n = total - R.hashed < ROM_HASH_SLICE ? total - R.hashed : ROM_HASH_SLICE;
    sha256_update(&R.sha, env->buf + R.hashed, n);
    R.hashed += n;
    if (R.hashed < total) return;
    uint8_t d[32];
    sha256_final(&R.sha, d);
    sha256_hex(d, R.post_sha);
    enter(P_POST);   // (R.pos 0: the first part)
}

// One request a step: the whole container (no parts), or the next part; a failed part tried again at the next step.
static void post_step(const rom_job_env_t *env) {
    const uint32_t total = WROM_HEADER + A.ref.size;
    if (!env->upload_part) {
        if (!env->upload(env->ctx, env->buf, total)) { finish(ERR_UPLOAD); return; }
    } else {
        uint32_t n = total - R.pos < ROM_POST_PART ? total - R.pos : ROM_POST_PART;
        if (!env->upload_part(env->ctx, env->buf + R.pos, R.pos, n, total, R.post_sha)) {
            if (++R.post_tries >= ROM_POST_TRIES) finish(ERR_UPLOAD);
            return;
        }
        R.post_tries = 0;
        R.pos += n;
        if (R.pos < total) return;
    }
    int index = R.index;
    finish(NULL);
    R.index = index;
}

static void fw_step(const rom_job_env_t *env) {
    const char *err = NULL;
    rom_need_t need = ROM_NEED_LOCAL;
    uint32_t at = 0;
    if (env->fw_step(env->ctx, &err, &need, &at)) { finish(err); return; }
    R.need = need;
    R.at = at;
}

static void rescue_step(const rom_job_env_t *env) {
    const char *err = NULL;
    rom_need_t need = ROM_NEED_LOCAL;
    uint32_t at = 0;
    if (env->rescue_step(env->ctx, &err, &need, &at)) { finish(err); return; }
    R.need = need;
    R.at = at;
}

static void start(void) {
    memset(&R, 0, sizeof R);
    R.index = -1;
    s_active = true;
}

void rom_job_start(const rc_job_t *j, const rom_job_env_t *env) {
    rom_job_start_args(j->seq, j->kind, j->args, j->args_too_big, env);
}

void rom_job_start_args(int seq, const char *kind, const char *args, bool args_too_big, const rom_job_env_t *env) {
    start();
    R.seq = seq;
    if (args_too_big && !strcmp(kind, "menu")) { finish(ERR_MENU_FIT); return; }   // more than a valid menu can be
    if (!kind[0] || !rom_job_parse(kind, args, &A)) { finish(ERR_BAD_JOB); return; }
    switch (A.kind) {
    case RJ_ADD: case RJ_BOOT:
        // add (flags 0) and boot (LINK_UPLOAD_ONCE): a first look (so a job that can't be done isn't downloaded for
        // nothing), the download and its checks, then the write under the hold (a look again first).
        R.flags = A.kind == RJ_BOOT ? LINK_UPLOAD_ONCE : 0;
        if (!env->buf || env->cap < ROM_WROM_MAX) { finish(ERR_NO_MEMORY); return; }
        look(P_FIRST);
        break;
    case RJ_FWADAPTER: {
        // its own look at the adapters and its own hold (the link held for each upload, not the restarts' wait)
        const char *err = ERR_BAD_JOB;
        if (env->fw_begin && env->fw_step && env->fw_begin(env->ctx, A.port, &err)) enter(P_FW);
        else finish(err);
        break;
    }
    case RJ_RESCUE: {
        // the board's own step machine (its SWD pins, the port kept from the watch and romnet's pump, the adapter's
        // reset); a board without SWD says so
        const char *err = ROM_JOB_ERR_NO_SWD;
        if (env->rescue_begin && env->rescue_step && env->rescue_begin(env->ctx, A.port, &err)) enter(P_RESCUE);
        else finish(err);
        break;
    }
    default:
        // A job holds the link while it works on the adapters (the console waits; the watch doesn't run while a job
        // does), from its look on.
        hold();
        look(P_OTHER);
        break;
    }
}

void rom_fetch_start(link_ref_t want, const rom_job_env_t *env) {
    start();
    R.fetch = true;
    if (!env->buf || env->cap < ROM_WROM_MAX) { finish(ERR_NO_MEMORY); return; }
    if (!env->part) { finish(ERR_DOWNLOAD); return; }
    if (!rom_size(want.size)) { finish(ERR_BAD_IMAGE); return; }
    // as a boot job of this ROM would be: a once image, 16-bit, its crc known (its sha256 from the download's header)
    memset(&A, 0, sizeof A);
    A.kind = RJ_BOOT;
    A.size = want.size;
    A.bus = 16;
    A.has_crc = true;
    A.ref = want;
    R.flags = LINK_UPLOAD_ONCE;
    look(P_FIRST);
}

rom_need_t rom_run_step(const rom_job_env_t *env) {
    if (!s_active) return ROM_NEED_DONE;
    if (R.need == ROM_NEED_WAIT && (int32_t)(now(env) - R.at) < 0) return ROM_NEED_WAIT;
    if (R.need == ROM_NEED_WAIT) R.need = R.phase == P_DOWNLOAD || R.phase == P_POST ? ROM_NEED_NET : ROM_NEED_LOCAL;
    if (R.want_hold && !R.seq_held && R.need == ROM_NEED_LOCAL && !(R.seq_held = link_seq_begin(0)))
        return R.need;   // the other core holds the link (a console's upload): nothing to the adapters until it lets go
    switch (R.phase) {
    case P_LOOK:
        if (look_step()) {
            phase_t then = R.after_look;
            if (then == P_FIRST) { if (R.fetch) fetch_checks(); else first_checks(env); }
            else if (then == P_WRITE_LOOK) write_checks();
            else other_checks(env);
        }
        break;
    case P_DOWNLOAD: download_step(env); break;
    case P_HASH: hash_step(env); break;
    case P_UPLOAD: upload_step(env); break;
    case P_ROLLBACK: rollback_step(env); break;
    case P_INDEX: index_step(); break;
    case P_BOOT_LIST: boot_list_step(); break;
    case P_BOOT_GO: boot_go_step(env); break;
    case P_REMOVE: remove_step(env); break;
    case P_ARRANGE: arrange_step(env); break;
    case P_RESTART: restart_step(env); break;
    case P_MENU: menu_step(env); break;
    case P_READ: read_step(env); break;
    case P_POST_HASH: post_hash_step(env); break;
    case P_POST: post_step(env); break;
    case P_FW: fw_step(env); break;
    case P_RESCUE: rescue_step(env); break;
    default: finish(ERR_BAD_JOB); break;
    }
    return R.need;
}

rom_need_t rom_run_need(uint32_t *at) {
    if (!s_active) return ROM_NEED_DONE;
    if (at) *at = R.at;
    return R.need;
}

bool rom_run_active(void) { return s_active; }
bool rom_run_link_busy(void) { return s_active && link_x_busy(&R.x); }
bool rom_run_is_fetch(void) { return s_active && R.fetch; }

void rom_run_cancel(const rom_job_env_t *env) {
    if (!s_active) return;
    if (R.phase == P_FW && env && env->fw_cancel) env->fw_cancel(env->ctx);
    if (R.phase == P_RESCUE && env && env->rescue_cancel) env->rescue_cancel(env->ctx);
    finish("cancelled");
}

rc_job_result_t rom_run_job_result(void) {
    rc_job_result_t r;
    memset(&r, 0, sizeof r);
    r.seq = R.seq > 0 ? (uint32_t)R.seq : 0;
    r.index = -1;
    r.ok = R.err == NULL;
    if (R.err) snprintf(r.error, sizeof r.error, "%s", R.err);
    else r.index = R.index;
    return r;
}

const char *rom_run_fetch_result(void) { return R.err; }

// The blocking runner: every step, its waits slept through (env->sleep; none: at once); an answer not in yet is looked
// for again at once.
static void run_to_end(const rom_job_env_t *env) {
    while (s_active) {
        uint32_t at;
        if (rom_run_need(&at) == ROM_NEED_WAIT) {
            int32_t left = (int32_t)(at - now(env));
            if (left > 0 && env->sleep) env->sleep(env->ctx, (uint32_t)left);
            else R.at = now(env);
        }
        rom_run_step(env);
    }
}

rc_job_result_t rom_job_run(const rc_job_t *j, const rom_job_env_t *env) {
    rom_job_start(j, env);
    run_to_end(env);
    return rom_run_job_result();
}

const char *rom_fetch_run(link_ref_t want, const rom_job_env_t *env) {
    rom_fetch_start(want, env);
    run_to_end(env);
    return rom_run_fetch_result();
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

// A page as a step machine (rom_jobs.h rom_page_start): its own state apart from the run's (a page can go between a
// job's tries while the job waits for the very menu that wants it).
typedef enum { PG_HELLO, PG_GET, PG_SEND } pg_phase_t;
static struct {
    bool on;
    pg_phase_t phase;
    rom_page_want_t want;
    uint8_t ask;
    size_t len;          // the LIB_PAGE frame's
    const char *err;
    link_x_t x;
} PG;
static ROM_PSRAM_COMBO("rjpgfr") uint8_t s_pg_frame[LINK_LIB_PAGE_FRAME];   // (built before it is sent)

static void page_end(const char *err) {
    link_x_cancel(&PG.x);
    PG.err = err;
    PG.on = false;
}

void rom_page_start(rom_page_want_t want, const rom_job_env_t *env) {
    memset(&PG, 0, sizeof PG);
    PG.on = true;
    PG.want = want;
    PG.phase = PG_HELLO;
    PG.ask = want.limit < LINK_LIB_PAGE_MAX ? want.limit : LINK_LIB_PAGE_MAX;
    if (!env->library) page_end(ERR_DOWNLOAD);
}

rom_need_t rom_page_need(void) { return !PG.on ? ROM_NEED_DONE : PG.phase == PG_GET ? ROM_NEED_NET : ROM_NEED_LOCAL; }
bool rom_page_active(void) { return PG.on; }
rom_page_want_t rom_page_current(void) { return PG.want; }
bool rom_page_link_busy(void) { return PG.on && link_x_busy(&PG.x); }
const char *rom_page_result(void) { return PG.err; }
void rom_page_cancel(void) { if (PG.on) page_end("cancelled"); }

rom_need_t rom_page_step(const rom_job_env_t *env) {
    if (!PG.on) return ROM_NEED_DONE;
    link_status_t st;
    switch (PG.phase) {
    case PG_HELLO: {   // a fresh look (HELLO only: no LIST, ~1 ms): still this want?
        static ROM_PSRAM_COMBO("rjhello") link_hello_t h;
        st = link_x_hello(&PG.x, PG.want.port, &h, LINK_WAIT_LONG);
        if (st == LINK_E_PENDING) break;
        if (st) { page_end(rom_job_link_word(st)); break; }
        if (h.proto < LINK_PROTO_PAGE || !h.want_page || h.want_offset != PG.want.offset || h.want_limit != PG.want.limit) {
            page_end(ERR_WANT_GONE);
            break;
        }
        PG.phase = PG_GET;
        break;
    }
    case PG_GET: {     // the server's page (one request), parsed where it lies (the client's buffer), framed
        const char *body = env->library(env->ctx, PG.want.offset, PG.ask);
        if (!body) { page_end(ERR_DOWNLOAD); break; }
        static ROM_PSRAM_COMBO("rjpage") rom_lib_page_t page;   // (rom_lib_parse clears it)
        if (!rom_lib_parse(body, PG.ask, &page)) { page_end(ERR_PAGE_BAD); break; }
        if (!(PG.len = link_frame_lib_page(s_pg_frame, page.total, PG.want.offset, page.e, page.n))) {
            page_end(rom_job_link_word(LINK_E_ARGS));
            break;
        }
        PG.phase = PG_SEND;
        break;
    }
    case PG_SEND:      // one LIB_PAGE, sent once: BUSY is the want gone
        st = link_x_call(&PG.x, PG.want.port, s_pg_frame, PG.len, NULL, 0, NULL, LINK_WAIT_LONG);
        if (st == LINK_E_PENDING) break;
        // BUSY: the menu waits for another offset now, or has left the folder
        page_end(st == LINK_E_BUSY ? ERR_WANT_GONE : st ? rom_job_link_word(st) : NULL);
        break;
    }
    return rom_page_need();
}

const char *rom_page_run(rom_page_want_t want, const rom_job_env_t *env) {
    rom_page_start(want, env);
    while (rom_page_step(env) != ROM_NEED_DONE) {}
    return rom_page_result();
}
