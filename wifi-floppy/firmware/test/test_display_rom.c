// wifi-floppy/firmware/test/test_display_rom.c -- the combined board's OLED ROM page (display.h, 2026-12-02):
// every row drawn exactly where and as the floppy's own text elements draw it, on 128x32 and 128x64 (the SH1106 1.3"
// is a 128x64: the same picture, its column offset is the blit's), nothing past the panel, the page setting's record,
// and which page shows when.
#include "harness.h"
#include "../src/display.h"
#include "../src/display_layout.h"
#include <string.h>

static uint8_t want[DISP_FB_MAX], got[DISP_FB_MAX], tmp[DISP_FB_MAX];

// Text as the floppy's detail element draws it at (x, y), w wide (1x), ORed into acc.
static void text_at(uint8_t *acc, panel_t p, int x, int y, int w, const char *s) {
    layout_t l;
    memset(&l, 0, sizeof l);
    l.panel = p;
    l.n = 1;
    l.el[0] = (layout_el_t){EL_DETAIL, 1, 1, (uint8_t)x, (uint8_t)y, (uint8_t)w, 0};
    display_state_t st;
    memset(&st, 0, sizeof st);
    st.status = DS_READY;
    snprintf(st.detail, sizeof st.detail, "%s", s);
    display_render(&st, &l, tmp);
    for (int i = 0; i < DISP_FB_MAX; i++) acc[i] |= tmp[i];
}
// The 2x title "ROM" (128x64), and the lemming, each as the floppy's own element draws it.
static void element_at(uint8_t *acc, panel_t p, layout_el_t e, const char *title, int tick) {
    layout_t l;
    memset(&l, 0, sizeof l);
    l.panel = p;
    l.n = 1;
    l.el[0] = e;
    display_state_t st;
    memset(&st, 0, sizeof st);
    st.status = DS_READY;
    st.tick = tick;
    snprintf(st.title, sizeof st.title, "%s", title);
    display_render(&st, &l, tmp);
    for (int i = 0; i < DISP_FB_MAX; i++) acc[i] |= tmp[i];
}

static disp_rom_t two_ports(void) {
    disp_rom_t r;
    memset(&r, 0, sizeof r);
    r.ports = 2;
    r.state[0] = DISP_ROM_OK;
    snprintf(r.serving[0], sizeof r.serving[0], "3.1 (40.068)");
    r.state[1] = DISP_ROM_OFF;
    snprintf(r.def, sizeof r.def, "1.3 (34.005)");
    r.link = DISP_LINK_FAST;
    r.net = DISP_RN_UP;
    return r;
}

static void page_128x32_two_ports(void) {
    disp_rom_t r = two_ports();
    display_render_rom(&r, PANEL_128x32, 3, got);
    memset(want, 0, sizeof want);
    text_at(want, PANEL_128x32, 0, 0, 118, "ROM fast net up");
    text_at(want, PANEL_128x32, 0, 8, 128, "A 3.1 (40.068)");
    text_at(want, PANEL_128x32, 0, 16, 128, "B off");
    text_at(want, PANEL_128x32, 0, 24, 128, "Def 1.3 (34.005)");
    element_at(want, PANEL_128x32, (layout_el_t){EL_LEMMING, 1, 1, 120, 0, 0, 0}, "", 3);
    CHECK(memcmp(want, got, sizeof want) == 0, "128x32: header, A, B, default, the lemming");
    for (int i = 512; i < DISP_FB_MAX; i++) if (got[i]) { CHECK(0, "128x32: nothing below row 32"); break; }
}

static void page_128x32_one_port_and_states(void) {
    disp_rom_t r = two_ports();
    r.ports = 1;
    r.state[0] = DISP_ROM_ERROR;
    r.def[0] = 0;
    r.link = DISP_LINK_FALLBACK;
    r.net = DISP_RN_OFF;
    display_render_rom(&r, PANEL_128x32, 0, got);
    memset(want, 0, sizeof want);
    text_at(want, PANEL_128x32, 0, 0, 118, "ROM slow* net off");
    text_at(want, PANEL_128x32, 0, 8, 128, "A no answer");
    text_at(want, PANEL_128x32, 0, 16, 128, "Def -");
    element_at(want, PANEL_128x32, (layout_el_t){EL_LEMMING, 1, 1, 120, 0, 0, 0}, "", 0);
    CHECK(memcmp(want, got, sizeof want) == 0, "128x32, one port: the default moves up; no adapter answering");
    // every state has its words (never a blank row)
    const uint8_t states[] = {DISP_ROM_NOT_FITTED, DISP_ROM_OFF, DISP_ROM_ABSENT, DISP_ROM_OK};
    const char *words[] = {"A not fitted", "A off", "A missing", "A ok, nothing served"};
    for (int k = 0; k < 4; k++) {
        r.state[0] = states[k];
        r.serving[0][0] = 0;
        display_render_rom(&r, PANEL_128x32, 0, got);
        memset(want, 0, sizeof want);
        text_at(want, PANEL_128x32, 0, 8, 128, words[k]);
        CHECK(memcmp(want + 128, got + 128, 128) == 0, words[k]);
    }
    r.link = DISP_LINK_DOWN; r.net = DISP_RN_ON;
    display_render_rom(&r, PANEL_128x32, 0, got);
    memset(want, 0, sizeof want);
    text_at(want, PANEL_128x32, 0, 0, 118, "ROM down net on");
    element_at(want, PANEL_128x32, (layout_el_t){EL_LEMMING, 1, 1, 120, 0, 0, 0}, "", 0);
    CHECK(memcmp(want, got, 128) == 0, "the link down, romnet on");
}

static void page_128x64(void) {
    disp_rom_t r = two_ports();
    display_render_rom(&r, PANEL_128x64, 1, got);
    memset(want, 0, sizeof want);
    element_at(want, PANEL_128x64, (layout_el_t){EL_TITLE, 1, 2, 0, 0, 32, 1}, "ROM", 1);
    text_at(want, PANEL_128x64, 40, 0, 78, "link fast");
    text_at(want, PANEL_128x64, 40, 8, 78, "net up");
    text_at(want, PANEL_128x64, 0, 20, 128, "A 3.1 (40.068)");
    text_at(want, PANEL_128x64, 0, 28, 128, "B off");
    text_at(want, PANEL_128x64, 0, 40, 128, "Boot menu default");
    text_at(want, PANEL_128x64, 0, 48, 128, "1.3 (34.005)");
    element_at(want, PANEL_128x64, (layout_el_t){EL_LEMMING, 1, 1, 120, 0, 0, 0}, "", 1);
    CHECK(memcmp(want, got, sizeof want) == 0, "128x64: ROM at 2x, link and net, A, B, the default in full");
    // one port: the default keeps its rows
    r.ports = 1;
    display_render_rom(&r, PANEL_128x64, 1, got);
    for (int i = 3 * 128; i < 4 * 128; i++) if (got[i] & 0xF0) { CHECK(0, "128x64, one port: no B row"); break; }
    memset(want, 0, sizeof want);
    text_at(want, PANEL_128x64, 0, 40, 128, "Boot menu default");
    text_at(want, PANEL_128x64, 0, 48, 128, "1.3 (34.005)");
    CHECK(memcmp(want + 5 * 128, got + 5 * 128, 3 * 128) == 0, "128x64, one port: the default where it was");
}

static void longest_names_fit(void) {
    disp_rom_t r = two_ports();
    snprintf(r.serving[0], sizeof r.serving[0], "3.2.3 (47.115)");
    snprintf(r.serving[1], sizeof r.serving[1], "3.2.3 (47.115)");
    r.state[1] = DISP_ROM_OK;
    snprintf(r.def, sizeof r.def, "KS 65535.65535");
    // "Def KS 65535.65535" is 18 characters: under 21, whole on a 128-wide row
    display_render_rom(&r, PANEL_128x32, 0, got);
    memset(want, 0, sizeof want);
    text_at(want, PANEL_128x32, 0, 24, 128, "Def KS 65535.65535");
    CHECK(memcmp(want + 3 * 128, got + 3 * 128, 128) == 0, "the longest default, whole");
}

static void pages_record_and_turns(void) {
    // the record: absent = the floppy page; each value; an unknown one = the floppy page
    layout_t l = *layout_default(PANEL_128x32);
    uint8_t b[LAYOUT_BLOB_MAX + 8];
    int n = layout_encode(&l, b, sizeof b);
    CHECK_EQ_INT(layout_pages(b, (size_t)n), DISP_PAGES_FLOPPY);
    // append a pages record (the web app's encoder does the same: after the elements and any rotation)
    b[2]++;
    uint8_t *r = b + n;
    memset(r, 0, 8);
    r[0] = REC_PAGES;
    r[5] = DISP_PAGES_BOTH;
    n += 8;
    CHECK_EQ_INT(layout_pages(b, (size_t)n), DISP_PAGES_BOTH);
    layout_t out; char why[80] = "";
    CHECK(layout_decode(b, (size_t)n, &out, why, sizeof why), "a floppy decoder skips the pages record");
    CHECK_EQ_INT(out.n, l.n);
    r[5] = DISP_PAGES_ROM;
    CHECK_EQ_INT(layout_pages(b, (size_t)n), DISP_PAGES_ROM);
    r[5] = 9;
    CHECK_EQ_INT(layout_pages(b, (size_t)n), DISP_PAGES_FLOPPY);
    CHECK_EQ_INT(layout_pages(b, (size_t)n - 1), DISP_PAGES_FLOPPY);   // not a layout: the floppy page
    // which page when
    CHECK(!display_rom_page_now(DISP_PAGES_FLOPPY, DS_LOADED, 9000), "floppy only");
    CHECK(display_rom_page_now(DISP_PAGES_ROM, DS_LOADED, 0), "ROM only");
    CHECK(display_rom_page_now(DISP_PAGES_ROM, DS_READY, 0), "ROM only, nothing mounted");
    CHECK(!display_rom_page_now(DISP_PAGES_ROM, DS_ERROR, 0), "an error screen is the floppy's");
    CHECK(!display_rom_page_now(DISP_PAGES_ROM, DS_PORTAL, 0), "setup is the floppy's");
    CHECK(!display_rom_page_now(DISP_PAGES_BOTH, DS_LOADED, 0), "turns: the floppy first");
    CHECK(!display_rom_page_now(DISP_PAGES_BOTH, DS_LOADED, DISP_PAGE_FLOPPY_MS - 1), "turns: the floppy for 8 s");
    CHECK(display_rom_page_now(DISP_PAGES_BOTH, DS_LOADED, DISP_PAGE_FLOPPY_MS), "turns: then ROM");
    CHECK(display_rom_page_now(DISP_PAGES_BOTH, DS_LOADED, DISP_PAGE_FLOPPY_MS + DISP_PAGE_ROM_MS - 1), "for 4 s");
    CHECK(!display_rom_page_now(DISP_PAGES_BOTH, DS_LOADED, DISP_PAGE_FLOPPY_MS + DISP_PAGE_ROM_MS), "and round");
}

static void set_rom_uses_the_panel(void) {
    display_t d;
    display_init(&d, NULL, NULL);
    display_set_panel(&d, PANEL_128x64);
    disp_rom_t r = two_ports();
    display_set_rom(&d, &r, 0);
    display_render_rom(&r, PANEL_128x64, 0, want);
    CHECK(memcmp(d.fb, want, sizeof want) == 0, "display_set_rom draws for d's panel");
}

int main(void) {
    RUN(page_128x32_two_ports);
    RUN(page_128x32_one_port_and_states);
    RUN(page_128x64);
    RUN(longest_names_fit);
    RUN(pages_record_and_turns);
    RUN(set_rom_uses_the_panel);
    return REPORT();
}
