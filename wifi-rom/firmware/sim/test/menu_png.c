// Writes what menu_render.c draws as a PPM (colours as the 68000 program will load them) for looking at.
//   ./menu_png [out.ppm] [topaz|builtin] [many|banner|icons|icons-wb13]   topaz: use a font read from a generated image
//   instead of the built-in one; many: 16 images, scrolled to the middle (both scroll arrows); banner: the quick-switch
//   banner instead (its strip on the PAL screen, 640x256, in the colours menu.S loads: menu_layout.h BANNER_HR_*);
//   icons: the icon layout (the look's), 7 images and the ROM: folder, scrolled so both arrows show, the sixth
//   highlighted; icons-wb13: the same in the Workbench 1.3 colours
// The picture is 640x400: each hires line twice, as a monitor shows 640x200 in 640x400 interlace-like proportions.
#include <stdio.h>
#include <string.h>
#include "harness.h"
#include "menu_config.h"
#include "menu_layout.h"
#include "menu_render.h"
#include "topaz_fixture.h"

static uint16_t planes[MENU_PLANES_WORDS];

int main(int argc, char **argv) {
    const char *out = argc > 1 ? argv[1] : "menu.ppm";
    topaz_t t;
    bool use_topaz = argc > 2 && !strcmp(argv[2], "topaz") && fx_topaz(&t);
    host_reset_flash();
    static rom_entry_t ent[16];
    static menu_config_t cfg;
    menu_config_defaults(&cfg);
    static const struct { const char *name, *note; } items[] = {
        {"Kickstart 1.3", "A500 / A2000"}, {"Kickstart 2.04", "A500+"}, {"Kickstart 3.1", "A1200"},
        {"Kickstart 3.2.1", "A500 / A1200 / A4000"}, {"Kickstart 3.2", ""}, {"Diagnostic ROM", "Serial + video"}, {"AROS", "x"}};
    int ni = (int)(sizeof items / sizeof items[0]), n = argc > 3 && !strcmp(argv[3], "many") ? 16 : ni;
    for (int i = 0; i < n; i++) {
        ent[i] = (rom_entry_t){.offset = 0x100000u + 0x41000u * (uint32_t)i, .size = 256u * 1024u, .crc32 = 0x1000u + (uint32_t)i,
                               .ver = 40, .rev = 63, .kick = true};
        menu_item_t *it = &cfg.item[cfg.n++];
        memset(it, 0, sizeof *it);
        it->crc = ent[i].crc32; it->size = ent[i].size;
        strcpy(it->name, items[i % ni].name); strcpy(it->note, items[i % ni].note);
    }
    cfg.countdown = 10;
    bool icons = argc > 3 && !strncmp(argv[3], "icons", 5);
    if (icons) {
        cfg.look.layout = MENU_LAYOUT_ICONS;
        ent[5].kick = false;   // the diagnostic ROM: "ROM" on its chip
        ent[1].ver = 37; ent[1].rev = 175; ent[0].ver = 34; ent[0].rev = 5; ent[3].ver = 47; ent[3].rev = 102;
        ent[4].ver = 47; ent[4].rev = 96; ent[6].ver = 44; ent[6].rev = 2;
    }
    if (argc > 3 && !strcmp(argv[3], "icons-wb13")) {
        static const uint16_t wb13[4] = {0x005a, 0x0fff, 0x0002, 0x0f80};
        for (int i = 0; i < 4; i++) menu_look_set_colour(&cfg.look, i, wb13[i]);
    }
    if (argc > 3 && !strcmp(argv[3], "banner")) {   // "ROM 3 of 7", Kickstart 3.1 (its config name), 40.63
        static uint16_t strip[MENU_BANNER_WORDS];
        menu_banner_t b;
        menu_banner_init(&b, ent, ni, &cfg, 0x7f, 0x7f, 0, 2);
        menu_render_banner(&b, use_topaz ? &t : NULL, strip);
        FILE *f = fopen(out, "wb");
        if (!f) { perror(out); return 1; }
        fprintf(f, "P6\n640 512\n255\n");
        for (int line = 0x2c; line < 0x2c + 256; line++)
            for (int rep = 0; rep < 2; rep++)
                for (int x = 0; x < 640; x++) {
                    int y = line - BANNER_HR_Y0;
                    bool in = y >= 0 && y < BANNER_HR_LINES;
                    unsigned c = !in ? BANNER_HR_BG : (strip[y * 40 + x / 16] >> (15 - (x & 15)) & 1) ? BANNER_HR_TEXT : BANNER_HR_BAND;
                    uint8_t rgb[3] = {(uint8_t)((c >> 8 & 15) * 17), (uint8_t)((c >> 4 & 15) * 17), (uint8_t)((c & 15) * 17)};
                    fwrite(rgb, 1, 3, f);
                }
        fclose(f);
        printf("wrote %s (the banner)\n", out);
        return 0;
    }
    menu_t m;
    static menu_lib_entry_t lib[4];
    menu_init(&m, ent, n, &cfg, 2, 3, icons ? 5 : n > ni ? 9 : 3);
    if (icons) menu_folder(&m, lib, 4);
    if (n > ni) m.top = 2;
    m.counting = true; m.remaining_ms = 7000;
    menu_render_full(&m, "My Amiga", use_topaz ? &t : NULL, planes);

    uint8_t pal[4][3];   // the look's colours, as menu.S loads them (MP_COL0-3)
    for (int i = 0; i < 4; i++) {
        unsigned c = menu_look_colour(&cfg.look, i);
        pal[i][0] = (uint8_t)((c >> 8 & 15) * 17); pal[i][1] = (uint8_t)((c >> 4 & 15) * 17); pal[i][2] = (uint8_t)((c & 15) * 17);
    }
    FILE *f = fopen(out, "wb");
    if (!f) { perror(out); return 1; }
    fprintf(f, "P6\n640 400\n255\n");
    for (int y = 0; y < 200; y++)
        for (int rep = 0; rep < 2; rep++)
            for (int x = 0; x < 640; x++) {
                uint16_t bit = (uint16_t)(0x8000u >> (x & 15));
                int c = ((planes[y * 40 + x / 16] & bit) ? 1 : 0) | ((planes[MENU_PLANE_WORDS + y * 40 + x / 16] & bit) ? 2 : 0);
                fwrite(pal[c], 1, 3, f);
            }
    fclose(f);
    printf("wrote %s (%s font)\n", out, use_topaz ? "topaz fixture" : "built-in");
    return 0;
}
