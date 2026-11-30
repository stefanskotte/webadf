/*
 * The boot menu's renderer as fixtures for its TypeScript port (webadf's live preview of the look): a set of cases,
 * each rendered by menu_render.c with the built-in font, written as JSON with the planes they make.
 *   ./menu_fixtures out.json            writes them
 *   ./menu_fixtures --check in.json     exit 1 if in.json isn't what this would write (make test runs it on the
 *                                       checked-in file: a change to the renderer or the cases must regenerate it)
 *   ./menu_fixtures --ppm dir           also writes dir/<case>.ppm, 640x400 in the case's colours, for looking at
 *
 * THE FILE: {"format": "wifirom-menu-render/1", "note": ..., "cases": [case, ...]}. A case:
 *   "name"       a short id
 *   "title"      the title bar's text, or null (the renderer then shows "wifirom")
 *   "entries"    the board's images in menu order (rom_entry_t): {"crc32", "size", "ver", "rev", "kick"}; every one is
 *                servable here (256 or 512 KB on a 16-bit board)
 *   "config"     null (no config: menu_t.c is NULL, the default look), or the config (menu_config_t):
 *                {"countdown", "look": {"layout": 0 list / 1 icons, "show": bit 0 notes, bit 1 key hints,
 *                "colours": [4 x $RGB, COLOR00-03: background, text, light, accent]}, "items": [{"crc32", "size",
 *                "flags", "name", "note"}]}. Text is Latin-1: a byte 0x80-0xFF is written as \u0080-ÿ.
 *   "init"       how the model was made: menu_init(entries, config, "default", "running", "start") (entry indices,
 *                -1 none); then, if "folder" isn't null, menu_folder with "folder.lib" as the cache (cap: its length,
 *                {"crc32", "size", "name"} each); then "keys" (raw Amiga key codes) through menu_key, one by one; then
 *                "lib" (if not null: {"n", "more", "total"}) through menu_lib_total and menu_lib_update; then "set"
 *                (fields of menu_t assigned directly, as the host tests do: counting, remaining_ms).
 *   "model"      the menu_t the renderer drew, every field it reads, so a port of the renderer alone can rebuild it
 *                without the model: layout, in_folder, nrows, ntop, hl, top, row (the top level's rows: entry indices,
 *                255 = the ROM: folder), default_idx, running_idx, counting, remaining_ms, lib_n, lib_more, lib_failed,
 *                lib_total, lib_cap, fetch, fetch_pct, fetch_keep, fetch_failed
 *   "planes_crc32"  CRC-32 (IEEE, as zlib) of "planes"' bytes
 *   "planes"     base64 of the screen: plane 0 then plane 1, 200 lines of 40 words each, every word big-endian (as the
 *                Amiga reads it: the leftmost pixel in bit 15), 32,000 bytes. Colour n is bit 0 in plane 0, bit 1 in
 *                plane 1. The planes don't depend on the colours (those are the 68000's palette, menu.S MP_COL0-3).
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "crc32.h"
#include "harness.h"
#include "menu_config.h"
#include "menu_model.h"
#include "menu_render.h"

#define MAX_ENT 24
#define MAX_KEYS 8

typedef struct {
    const char *name, *title;
    int n;                       // images
    bool kick_off[MAX_ENT];      // not a Kickstart
    uint16_t ver[MAX_ENT], rev[MAX_ENT];   // 0: 40.(60 + i)
    bool has_cfg;
    uint8_t countdown, layout, show;
    uint16_t colours[4];         // 0,0,0,0: the default
    const char *names[MAX_ENT], *notes[MAX_ENT];   // config items (NULL: none for that image)
    int hidden;                  // an image hidden in the config (-1 none)
    int def, running, start;
    int folder;                  // 0 none, else the cache's length
    int on_board;                // the cache entry that is image 1 (-1 none)
    uint8_t keys[MAX_KEYS];
    int nkeys;
    bool lib;                    // lib_n / lib_more / lib_total below, after the keys
    int lib_n, lib_total;
    bool lib_more;
    int counting_ms;             // > 0: counting, remaining_ms this
} case_t;

static const case_t CASES[] = {
    {.name = "list-default", .title = "My Amiga", .n = 8, .has_cfg = true, .countdown = 10, .show = 3,
     .names = {"Kickstart 1.3", "Kickstart 3.1", NULL, "Diag ROM"}, .notes = {"A500", "A1200 / A4000", NULL, "WWWWWWWWWWWWWWWWWWWWWWWW"},
     .hidden = -1, .def = 1, .running = 2, .start = 3, .counting_ms = 6500},
    {.name = "list-no-config", .n = 3, .hidden = -1, .def = 0, .running = 0, .start = 1, .counting_ms = 9000},
    {.name = "list-notes-off", .title = "My Amiga", .n = 5, .has_cfg = true, .countdown = 10, .show = 2,
     .names = {"Kickstart 1.3", "Kickstart 3.1"}, .notes = {"A500", "A1200"}, .hidden = -1, .def = 1, .running = 0, .start = 0},
    {.name = "list-hints-off", .title = "My Amiga", .n = 5, .has_cfg = true, .countdown = 0, .show = 1,
     .names = {"Kickstart 1.3", "Kickstart 3.1"}, .notes = {"A500", "A1200"}, .hidden = -1, .def = 1, .running = 0, .start = 4},
    {.name = "list-scrolled", .title = "Lots", .n = 20, .has_cfg = true, .countdown = 0, .show = 3, .hidden = 3, .def = 0,
     .running = 3, .start = 15},
    {.name = "list-folder-row", .title = "My Amiga", .n = 4, .has_cfg = true, .countdown = 10, .show = 3,
     .names = {"Kickstart 1.3"}, .notes = {"A500"}, .hidden = -1, .def = 0, .running = 0, .start = 0, .folder = 12,
     .on_board = -1, .counting_ms = 4200},
    {.name = "list-in-folder", .title = "My Amiga", .n = 3, .has_cfg = true, .countdown = 10, .show = 3, .hidden = -1, .def = 0,
     .running = 1, .start = 0, .folder = 16, .on_board = 2, .keys = {0x04, 0x44, 0x4d, 0x4d}, .nkeys = 4, .lib = true,
     .lib_n = 14, .lib_total = 40, .lib_more = true},
    // Workbench 1.3's colours (the 68000's palette: the planes don't show them; list-default's menu, its title and a note other)
    {.name = "list-wb13", .title = "Workbench 1.3", .n = 8, .has_cfg = true, .countdown = 10, .show = 3,
     .colours = {0x005a, 0x0fff, 0x0002, 0x0f80}, .names = {"Kickstart 1.3", "Kickstart 3.1", NULL, "Diag ROM"},
     .notes = {"A500", "A1200 / A4000", NULL, "x"}, .hidden = -1, .def = 1, .running = 2, .start = 3, .counting_ms = 6500},
    {.name = "icons-1", .title = "My Amiga", .n = 1, .has_cfg = true, .countdown = 10, .layout = 1, .show = 3, .hidden = -1,
     .def = 0, .running = 0, .start = 0, .counting_ms = 10000},
    {.name = "icons-4-named", .title = "My Amiga", .n = 4, .has_cfg = true, .countdown = 10, .layout = 1, .show = 3,
     .kick_off = {false, false, false, true}, .ver = {34, 40, 47}, .rev = {5, 68, 102},
     .names = {"Kickstart 1.3", "Kickstart 3.2.2 for the A1200 wi", NULL, "DiagROM"}, .notes = {"A500", "not drawn"},
     .hidden = -1, .def = 1, .running = 2, .start = 3, .counting_ms = 9100},
    {.name = "icons-7-scrolled", .title = "My Amiga", .n = 7, .has_cfg = true, .countdown = 0, .layout = 1, .show = 3,
     .ver = {34, 37, 39, 40, 47, 47, 44}, .rev = {5, 175, 106, 68, 96, 115, 2}, .hidden = -1, .def = 1, .running = 2, .start = 5},
    {.name = "icons-7-first", .title = "My Amiga", .n = 7, .has_cfg = true, .countdown = 0, .layout = 1, .show = 3,
     .hidden = -1, .def = 0, .running = 0, .start = 0},
    {.name = "icons-folder", .title = "My Amiga", .n = 7, .has_cfg = true, .countdown = 10, .layout = 1, .show = 3,
     .hidden = -1, .def = 1, .running = 2, .start = 0, .folder = 8, .on_board = -1, .keys = {0x08}, .nkeys = 1},
    {.name = "icons-folder-only", .title = NULL, .n = 0, .has_cfg = true, .countdown = 10, .layout = 1, .show = 3,
     .hidden = -1, .def = -1, .running = -1, .start = 0, .folder = 8, .on_board = -1},
    {.name = "icons-in-folder", .title = "My Amiga", .n = 2, .has_cfg = true, .countdown = 10, .layout = 1, .show = 3,
     .hidden = -1, .def = 0, .running = 0, .start = 0, .folder = 8, .on_board = 1, .keys = {0x03, 0x44}, .nkeys = 2,
     .lib = true, .lib_n = 8, .lib_total = 8, .lib_more = false},
    {.name = "icons-dark-hints-off", .title = "Dark", .n = 5, .has_cfg = true, .countdown = 10, .layout = 1, .show = 0,
     .colours = {0x0222, 0x0ccc, 0x0fff, 0x047c}, .names   /* the Dark preset */ = {"Kickstart 1.3"}, .notes = {"A500"}, .hidden = -1, .def = 3,
     .running = 3, .start = 3, .counting_ms = 3000},
};
#define NCASES ((int)(sizeof CASES / sizeof CASES[0]))

static rom_entry_t ent[MAX_ENT];
static menu_config_t cfg;
static menu_lib_entry_t lib[32];
static menu_t m;
static uint16_t planes[MENU_PLANES_WORDS];
static uint8_t bytes[2 * MENU_PLANES_WORDS];

// Sets the model up for case k (the module's statics hold it).
static void build(const case_t *k) {
    memset(ent, 0, sizeof ent);
    for (int i = 0; i < k->n; i++)
        ent[i] = (rom_entry_t){.offset = 0x100000u + 0x41000u * (uint32_t)i, .size = (i % 3 == 2 ? 512u : 256u) * 1024u,
                               .crc32 = 0x9a3b1000u + (uint32_t)i, .ver = k->ver[i] ? k->ver[i] : 40,
                               .rev = k->ver[i] ? k->rev[i] : (uint16_t)(60 + i), .kick = !k->kick_off[i]};
    menu_config_defaults(&cfg);
    cfg.countdown = k->countdown;
    cfg.look.layout = k->layout;
    menu_look_set_shows(&cfg.look, k->show);
    if (k->colours[0] | k->colours[1] | k->colours[2] | k->colours[3])
        for (int i = 0; i < 4; i++) menu_look_set_colour(&cfg.look, i, k->colours[i]);
    for (int i = 0; i < k->n; i++) {
        if (!k->names[i] && !k->notes[i] && i != k->hidden) continue;
        menu_item_t *it = &cfg.item[cfg.n++];
        memset(it, 0, sizeof *it);
        it->crc = ent[i].crc32;
        it->size = ent[i].size;
        it->flags = i == k->hidden ? MENU_FLAG_HIDDEN : 0;
        snprintf(it->name, sizeof it->name, "%s", k->names[i] ? k->names[i] : "");
        snprintf(it->note, sizeof it->note, "%s", k->notes[i] ? k->notes[i] : "");
    }
    menu_init(&m, ent, k->n, k->has_cfg ? &cfg : NULL, k->def, k->running, k->start);
    if (k->folder) {
        static const char *const ln[] = {"Kickstart 3.1", "Kickstart 1.3 (A500)", "Kickstart 3.2.2", "AROS m68k",
                                         "Kickstart 2.05 A600", "DiagROM 1.3", "Kickstart 3.1.4 (A1200 and A4000)"};
        memset(lib, 0, sizeof lib);
        for (int i = 0; i < k->folder; i++) {
            lib[i] = (menu_lib_entry_t){.crc = 0xabcd0000u + (uint32_t)i, .size = 512u * 1024u};
            snprintf(lib[i].name, sizeof lib[i].name, "%s", ln[i % 7]);
        }
        if (k->on_board >= 0) { lib[k->on_board].crc = ent[1].crc32; lib[k->on_board].size = ent[1].size; }
        menu_folder(&m, lib, k->folder);
    }
    for (int i = 0; i < k->nkeys; i++) menu_key(&m, k->keys[i]);
    if (k->lib) { menu_lib_total(&m, k->lib_total); menu_lib_update(&m, k->lib_n, k->lib_more); }
    if (k->counting_ms > 0) { m.counting = true; m.remaining_ms = (uint16_t)k->counting_ms; }
}

// ---- JSON out, into a growing buffer

static char *out;
static size_t out_n, out_cap;
static void put(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void put(const char *fmt, ...) {
    va_list ap;
    for (;;) {
        va_start(ap, fmt);
        int n = vsnprintf(out + out_n, out_cap - out_n, fmt, ap);
        va_end(ap);
        if (n >= 0 && out_n + (size_t)n < out_cap) { out_n += (size_t)n; return; }
        out_cap = out_cap ? out_cap * 2 : 1 << 20;
        out = realloc(out, out_cap);
        if (!out) { perror("realloc"); exit(2); }
    }
}
// A Latin-1 C string as a JSON string (bytes 0x80-0xFF as \u00XX), or null.
static void put_str(const char *s) {
    if (!s) { put("null"); return; }
    put("\"");
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p == '"' || *p == '\\') put("\\%c", *p);
        else if (*p < 0x20 || *p >= 0x7f) put("\\u%04x", *p);
        else put("%c", *p);
    }
    put("\"");
}
static void put_b64(const uint8_t *b, size_t n) {
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    put("\"");
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)b[i] << 16 | (i + 1 < n ? (uint32_t)b[i + 1] << 8 : 0) | (i + 2 < n ? b[i + 2] : 0);
        put("%c%c%c%c", t[v >> 18 & 63], t[v >> 12 & 63], i + 1 < n ? t[v >> 6 & 63] : '=', i + 2 < n ? t[v & 63] : '=');
    }
    put("\"");
}
static const char *tf(bool b) { return b ? "true" : "false"; }

static void put_case(const case_t *k, bool last) {
    put("    {\n      \"name\": "); put_str(k->name);
    put(",\n      \"title\": "); put_str(k->title);
    put(",\n      \"entries\": [");
    for (int i = 0; i < k->n; i++)
        put("%s{\"crc32\": %lu, \"size\": %lu, \"ver\": %u, \"rev\": %u, \"kick\": %s}", i ? ", " : "",
            (unsigned long)ent[i].crc32, (unsigned long)ent[i].size, ent[i].ver, ent[i].rev, tf(ent[i].kick));
    put("],\n      \"config\": ");
    if (!k->has_cfg) {
        put("null");
    } else {
        put("{\"countdown\": %u, \"look\": {\"layout\": %u, \"show\": %u, \"colours\": [%u, %u, %u, %u]}, \"items\": [", cfg.countdown,
            cfg.look.layout, menu_look_shows(&cfg.look), menu_look_colour(&cfg.look, 0), menu_look_colour(&cfg.look, 1),
            menu_look_colour(&cfg.look, 2), menu_look_colour(&cfg.look, 3));
        for (int i = 0; i < cfg.n; i++) {
            put("%s{\"crc32\": %lu, \"size\": %lu, \"flags\": %u, \"name\": ", i ? ", " : "", (unsigned long)cfg.item[i].crc,
                (unsigned long)cfg.item[i].size, cfg.item[i].flags);
            put_str(cfg.item[i].name);
            put(", \"note\": ");
            put_str(cfg.item[i].note);
            put("}");
        }
        put("]}");
    }
    put(",\n      \"init\": {\"default\": %d, \"running\": %d, \"start\": %d, \"folder\": ", k->def, k->running, k->start);
    if (!k->folder) {
        put("null");
    } else {
        put("{\"lib\": [");
        for (int i = 0; i < k->folder; i++) {
            put("%s{\"crc32\": %lu, \"size\": %lu, \"name\": ", i ? ", " : "", (unsigned long)lib[i].crc, (unsigned long)lib[i].size);
            put_str(lib[i].name);
            put("}");
        }
        put("]}");
    }
    put(", \"keys\": [");
    for (int i = 0; i < k->nkeys; i++) put("%s%u", i ? ", " : "", k->keys[i]);
    put("], \"lib\": ");
    if (k->lib) put("{\"n\": %d, \"more\": %s, \"total\": %d}", k->lib_n, tf(k->lib_more), k->lib_total);
    else put("null");
    put(", \"set\": ");
    if (k->counting_ms > 0) put("{\"counting\": true, \"remaining_ms\": %d}", k->counting_ms);
    else put("{}");
    put("},\n      \"model\": {\"layout\": %u, \"in_folder\": %s, \"nrows\": %u, \"ntop\": %u, \"hl\": %u, \"top\": %u, \"row\": [",
        m.layout, tf(m.in_folder), m.nrows, m.ntop, m.hl, m.top);
    for (int i = 0; i < m.ntop; i++) put("%s%u", i ? ", " : "", m.row[i]);
    put("], \"default_idx\": %d, \"running_idx\": %d, \"counting\": %s, \"remaining_ms\": %u, \"lib_n\": %u, \"lib_more\": %s, "
        "\"lib_failed\": %s, \"lib_total\": %u, \"lib_cap\": %u, \"fetch\": %d, \"fetch_pct\": %d, \"fetch_keep\": %s, "
        "\"fetch_failed\": %s}",
        m.default_idx, m.running_idx, tf(m.counting), m.remaining_ms, m.lib_n, tf(m.lib_more), tf(m.lib_failed), m.lib_total,
        m.lib_cap, m.fetch, m.fetch_pct, tf(m.fetch_keep), tf(m.fetch_failed));
    for (int i = 0; i < MENU_PLANES_WORDS; i++) { bytes[2 * i] = (uint8_t)(planes[i] >> 8); bytes[2 * i + 1] = (uint8_t)planes[i]; }
    put(",\n      \"planes_crc32\": %lu,\n      \"planes\": ", (unsigned long)crc32_update(0, bytes, sizeof bytes));
    put_b64(bytes, sizeof bytes);
    put("\n    }%s\n", last ? "" : ",");
}

static bool write_ppm(const char *dir, const case_t *k) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s.ppm", dir, k->name);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return false; }
    static const menu_look_t def;
    const menu_look_t *l = k->has_cfg ? &cfg.look : &def;
    fprintf(f, "P6\n640 400\n255\n");
    for (int y = 0; y < 200; y++)
        for (int rep = 0; rep < 2; rep++)
            for (int x = 0; x < 640; x++) {
                uint16_t bit = (uint16_t)(0x8000u >> (x & 15));
                int c = ((planes[y * 40 + x / 16] & bit) ? 1 : 0) | ((planes[MENU_PLANE_WORDS + y * 40 + x / 16] & bit) ? 2 : 0);
                unsigned v = menu_look_colour(l, c);
                uint8_t rgb[3] = {(uint8_t)((v >> 8 & 15) * 17), (uint8_t)((v >> 4 & 15) * 17), (uint8_t)((v & 15) * 17)};
                fwrite(rgb, 1, 3, f);
            }
    fclose(f);
    return true;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: menu_fixtures out.json | --check in.json | --ppm dir\n"); return 2; }
    bool check = !strcmp(argv[1], "--check"), ppm = !strcmp(argv[1], "--ppm");
    if ((check || ppm) && argc < 3) { fprintf(stderr, "%s needs a path\n", argv[1]); return 2; }
    host_reset_flash();   // the role (a 16-bit board: 256 and 512 KB servable) is read from the settings
    put("{\n  \"format\": \"wifirom-menu-render/1\",\n  \"note\": \"Generated by wifi-rom/firmware/sim/test/menu_fixtures.c "
        "(its header says what every field is). Do not edit: make -C wifi-rom/firmware/sim/test fixtures.\",\n  \"cases\": [\n");
    for (int i = 0; i < NCASES; i++) {
        build(&CASES[i]);
        menu_render_full(&m, CASES[i].title, NULL, planes);
        if (ppm && !write_ppm(argv[2], &CASES[i])) return 1;
        put_case(&CASES[i], i == NCASES - 1);
    }
    put("  ]\n}\n");
    if (ppm) return 0;
    if (check) {
        FILE *f = fopen(argv[2], "rb");
        if (!f) { perror(argv[2]); return 1; }
        char *in = malloc(out_n + 2);
        size_t n = fread(in, 1, out_n + 1, f);
        fclose(f);
        bool same = n == out_n && !memcmp(in, out, out_n);
        free(in);
        if (!same) { fprintf(stderr, "%s is out of date: make -C wifi-rom/firmware/sim/test fixtures\n", argv[2]); return 1; }
        printf("%s: current (%d cases)\n", argv[2], NCASES);
        return 0;
    }
    FILE *f = fopen(argv[1], "wb");
    if (!f) { perror(argv[1]); return 1; }
    fwrite(out, 1, out_n, f);
    fclose(f);
    printf("wrote %s (%d cases, %zu bytes)\n", argv[1], NCASES, out_n);
    return 0;
}
