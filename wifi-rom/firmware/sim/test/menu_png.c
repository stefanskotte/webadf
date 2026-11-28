// Writes what menu_render.c draws as a PPM (colours as the 68000 program will load them) for looking at.
//   ./menu_png [out.ppm] [topaz|builtin] [many]   topaz: use a font read from a generated image instead of the built-in
//   one; many: 16 images, scrolled to the middle (both scroll arrows)
// The picture is 640x400: each hires line twice, as a monitor shows 640x200 in 640x400 interlace-like proportions.
#include <stdio.h>
#include <string.h>
#include "harness.h"
#include "menu_config.h"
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
    menu_t m;
    menu_init(&m, ent, n, &cfg, 2, 3, n > ni ? 9 : 3);
    if (n > ni) m.top = 2;
    m.counting = true; m.remaining_ms = 7000;
    menu_render_full(&m, "My Amiga", use_topaz ? &t : NULL, planes);

    static const uint8_t pal[4][3] = {{0xaa, 0xaa, 0xaa}, {0, 0, 0}, {0xff, 0xff, 0xff}, {0x66, 0x88, 0xbb}};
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
