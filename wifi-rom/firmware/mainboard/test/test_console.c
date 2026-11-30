// Host tests for rom_console.c's arrange and read commands against a fake link (the test defines link_*).
// Run: make -C wifi-rom/firmware/mainboard/test
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "adapter_link.h"
#include "crc32.h"
#include "menu_config.h"
#include "rom_console.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
#define CHECK_HAS(out, want) do { if (!strstr((out), (want))) { \
    printf("  FAIL %s:%d: output lacks \"%s\":\n%s", __FILE__, __LINE__, (want), (out)); failures++; } } while (0)

// ---- the fake link: one adapter per port with a list and the bytes behind each image

#define NIMG 3
#define SZ 4096u
static link_list_t L[LINK_PORTS];
static uint8_t bytes[NIMG][SZ];
static int arranges, arr_n, reads;
static link_ref_t arr_order[LINK_MAX_IMAGES], arr_def;
static bool arr_has_def;
static int corrupt_at = -1;   // a READ answer with one byte flipped at this payload offset

bool link_lock(uint32_t ms) { (void)ms; return true; }
void link_unlock(void) {}
bool link_powered(int port) { (void)port; return true; }
const char *link_status_str(link_status_t s) { return s == LINK_OK ? "ok" : s == LINK_E_ARGS ? "bad arguments" : "error"; }
link_status_t link_hello(int port, link_hello_t *h) { (void)port; memset(h, 0, sizeof *h); return LINK_OK; }
link_status_t link_hello_ms(int port, link_hello_t *h, uint32_t ms) { (void)ms; return link_hello(port, h); }
link_status_t link_list(int port, link_list_t *l) { *l = L[port]; return LINK_OK; }
link_status_t link_list_ms(int port, link_list_t *l, uint32_t ms) { (void)ms; return link_list(port, l); }
link_status_t link_select(int port, int i) { (void)port; (void)i; return LINK_OK; }
link_status_t link_role(int port, int r) { (void)port; (void)r; return LINK_OK; }
link_status_t link_delete(int port, int i) { (void)port; (void)i; return LINK_OK; }
link_status_t link_restart(int port, int i) { (void)port; (void)i; return LINK_OK; }
link_status_t link_log(int port, char *b, size_t max, size_t *got) { (void)port; if (max) b[0] = 0; *got = 0; return LINK_OK; }
void link_amiga_reset(uint32_t ms) { (void)ms; }
bool link_amiga_in_reset(void) { return false; }

link_status_t link_arrange(int port, const link_ref_t *order, int n, const link_ref_t *def) {
    (void)port;
    arranges++;
    arr_n = n;
    memcpy(arr_order, order, sizeof *order * (size_t)n);
    arr_has_def = def != NULL;
    if (def) arr_def = *def;
    return LINK_OK;
}

link_status_t link_read(int port, link_ref_t img, uint32_t pos, uint8_t *buf, uint16_t len) {
    reads++;
    for (int i = 0; i < L[port].count; i++) {
        if (L[port].img[i].crc32 != img.crc || L[port].img[i].size != img.size) continue;
        if (len == 0 || len > LINK_READ_MAX || pos + len > img.size) return LINK_E_ARGS;
        memcpy(buf, bytes[i] + pos, len);
        if (corrupt_at >= 0 && (uint32_t)corrupt_at >= pos && (uint32_t)corrupt_at < pos + len) buf[corrupt_at - pos] ^= 1;
        return LINK_OK;
    }
    return LINK_E_ARGS;
}

static uint8_t menu_blob[LINK_MENU_BLOB_MAX];
static uint16_t menu_len;
static link_status_t menu_status;
link_status_t link_menu_set(int port, const uint8_t *b, uint16_t len) { (void)port; (void)b; (void)len; return LINK_OK; }
link_status_t link_menu_get(int port, uint8_t *buf, uint16_t cap, uint16_t *len) {
    (void)port;
    *len = 0;
    if (menu_status) return menu_status;
    if (menu_len > cap) return LINK_E_PROTOCOL;
    memcpy(buf, menu_blob, menu_len);
    *len = menu_len;
    return LINK_OK;
}

static void setup(void) {
    menu_len = 0;
    menu_status = LINK_OK;
    memset(L, 0, sizeof L);
    arranges = arr_n = reads = 0;
    arr_has_def = false;
    corrupt_at = -1;
    L[0].count = NIMG;
    for (int i = 0; i < NIMG; i++) {
        for (uint32_t k = 0; k < SZ; k++) bytes[i][k] = (uint8_t)(k * 7 + i * 31);
        L[0].img[i] = (link_image_t){.offset = 0x100000u + 0x2000u * (uint32_t)i, .size = SZ,
                                     .crc32 = crc32_update(0, bytes[i], SZ), .servable = true};
    }
}

// Runs one console line, its output captured into out.
static char out[8192];
static void run(const char *line) {
    fflush(stdout);
    FILE *f = tmpfile();
    int saved = dup(fileno(stdout));
    dup2(fileno(f), fileno(stdout));
    CHECK(rom_console_line(line));
    fflush(stdout);
    dup2(saved, fileno(stdout));
    close(saved);
    rewind(f);
    size_t n = fread(out, 1, sizeof out - 1, f);
    out[n] = 0;
    fclose(f);
}

static void test_arrange(void) {
    setup();
    run("rom arrange 2 0 1 --default 1");
    CHECK(arranges == 1 && arr_n == 3);
    CHECK(arr_order[0].crc == L[0].img[2].crc32 && arr_order[1].crc == L[0].img[0].crc32 &&
          arr_order[2].crc == L[0].img[1].crc32);
    CHECK(arr_order[0].size == SZ);
    CHECK(arr_has_def && arr_def.crc == L[0].img[1].crc32);
    CHECK_HAS(out, "rom A: menu order 2 0 1, default 1");

    setup();
    run("rom b arrange 1");   // port B has no images
    CHECK(arranges == 0);
    CHECK_HAS(out, "no image 1");

    setup();
    run("rom arrange 1 2");   // no default: the default stays
    CHECK(arranges == 1 && arr_n == 2 && !arr_has_def);
    CHECK_HAS(out, "menu order 1 2");

    setup();
    run("rom arrange 1 1");   // an index named twice
    CHECK(arranges == 0);
    CHECK_HAS(out, "named twice");

    setup();
    run("rom arrange 0 --default 7");
    CHECK(arranges == 0);
    CHECK_HAS(out, "no image 7");

    setup();
    run("rom arrange 0 x");
    CHECK(arranges == 0);
    CHECK_HAS(out, "rom [a|b] arrange");   // the usage line

    setup();
    run("rom arrange --default 0");   // the order cleared (store order), a new default
    CHECK(arranges == 1 && arr_n == 0 && arr_has_def && arr_def.crc == L[0].img[0].crc32);
}

static void test_read(void) {
    setup();
    run("rom read 1");
    CHECK(reads == (int)(SZ / LINK_READ_MAX));
    CHECK_HAS(out, "rom A: image 1: 4 KB (4096 bytes) read, crc32");
    CHECK_HAS(out, "matches");

    setup();
    corrupt_at = 1000;
    run("rom read 1");
    CHECK_HAS(out, "MISMATCH");

    setup();
    run("rom read 3");
    CHECK(reads == 0);
    CHECK_HAS(out, "no image 3");
}

static void test_menu_get(void) {
    setup();
    run("rom menu-get");
    CHECK_HAS(out, "no menu settings stored");

    menu_config_t m;
    menu_config_defaults(&m);
    snprintf(m.title, sizeof m.title, "My Amiga");
    m.countdown = 20;
    m.trigger = MENU_TRIGGER_EITHER;
    m.n = 1;
    m.item[0] = (menu_item_t){.crc = 0xdeadbeef, .size = 524288, .flags = MENU_FLAG_HIDDEN};
    snprintf(m.item[0].name, sizeof m.item[0].name, "Kickstart 3.2");
    snprintf(m.item[0].note, sizeof m.item[0].note, "A1200");
    menu_len = (uint16_t)menu_config_build(&m, menu_blob, sizeof menu_blob);
    CHECK(menu_len > 0);
    run("rom b menu-get");
    CHECK_HAS(out, "rom B: menu settings");
    CHECK_HAS(out, "title \"My Amiga\", countdown on, start-up trigger right mouse button or Help, 1 item(s)");
    CHECK_HAS(out, "countdown 20 s");
    CHECK_HAS(out, "crc32 deadbeef  512 KB  hidden  \"Kickstart 3.2\"  \"A1200\"");
    CHECK_HAS(out, "look: list layout, notes on, key hints on, colours $AAA $000 $FFF $68B (the default)");

    // a look (WMN4)
    m.look.layout = MENU_LAYOUT_ICONS;
    menu_look_set_shows(&m.look, MENU_SHOW_HINTS);
    static const uint16_t wb13[4] = {0x005a, 0x0fff, 0x0002, 0x0f80};
    for (int i = 0; i < 4; i++) menu_look_set_colour(&m.look, i, wb13[i]);
    menu_len = (uint16_t)menu_config_build(&m, menu_blob, sizeof menu_blob);
    CHECK(menu_len > 0 && menu_blob[3] == '4');
    run("rom menu-get");
    CHECK_HAS(out, "look: icon layout, notes off, key hints on, colours $05A $FFF $002 $F80\n");
    menu_len = (uint16_t)menu_config_build(&m, menu_blob, sizeof menu_blob);

    menu_blob[10] ^= 0xff;   // damaged
    run("rom menu-get");
    CHECK_HAS(out, "don't parse");

    menu_status = LINK_E_UNKNOWN;
    run("rom menu-get");
    CHECK_HAS(out, "rom A: error");
}

int main(void) {
    test_arrange();
    test_read();
    test_menu_get();
    printf("%s (%d failures)\n", failures ? "FAIL" : "ok", failures);
    return failures != 0;
}
