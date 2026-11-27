// The USB-serial console for the adapters: lines starting "rom ". See rom_console.h.
#include "rom_console.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "adapter_link.h"
#include "pico/time.h"

static const char *ROLE_NAMES[] = {"16-bit, whole images", "32-bit pair, high half", "32-bit pair, low half"};

static int port_of(const char **p) {
    // an optional "a" or "b" first; port A by default
    while (**p == ' ') (*p)++;
    if (((*p)[0] == 'a' || (*p)[0] == 'b' || (*p)[0] == 'A' || (*p)[0] == 'B') && ((*p)[1] == ' ' || (*p)[1] == 0)) {
        int port = ((*p)[0] | 0x20) == 'a' ? LINK_PORT_A : LINK_PORT_B;
        (*p)++;
        while (**p == ' ') (*p)++;
        return port;
    }
    return LINK_PORT_A;
}

static bool number(const char **p, int *v) {
    while (**p == ' ') (*p)++;
    char *end;
    long n = strtol(*p, &end, 10);
    if (end == *p) return false;
    *p = end;
    *v = (int)n;
    return true;
}

static void report(int port, link_status_t s) {
    printf("rom %c: %s\n", 'A' + port, link_status_str(s));
}

static void cmd_status(int port) {
    link_hello_t h;
    link_status_t s = link_hello(port, &h);
    if (s) { report(port, s); return; }
    printf("rom %c: %s (link protocol %u)\n", 'A' + port, h.fw, h.proto);
    printf("rom %c: role %s; %u image(s); serving %d (crc32 %08lx); selected %d\n", 'A' + port,
           h.role < 3 ? ROLE_NAMES[h.role] : "?", h.count, h.current, (unsigned long)h.serving_crc, h.selected);
    printf("rom %c: bus %lu reads, %lu late; %lu switches; %lu KB free\n", 'A' + port, (unsigned long)h.reads,
           (unsigned long)h.late, (unsigned long)h.switches, (unsigned long)(h.free / 1024));
}

static void cmd_list(int port) {
    static link_list_t l;
    link_status_t s = link_list(port, &l);
    if (s) { report(port, s); return; }
    for (int i = 0; i < l.count; i++) {
        const link_image_t *m = &l.img[i];
        printf("rom %c: %c%c %2d  %4lu KB  crc32 %08lx  ", 'A' + port, i == l.selected ? '*' : ' ',
               i == l.current ? '>' : ' ', i, (unsigned long)(m->size / 1024), (unsigned long)m->crc32);
        if (m->kick) printf("Kickstart %u.%u", m->ver, m->rev);
        else printf("ROM image");
        printf("%s\n", m->servable ? "" : "  [wrong size for this role]");
    }
    printf("rom %c: (* = selected for the next reset, > = being served now)\n", 'A' + port);
}

static void cmd_log(int port) {
    static char buf[620];
    size_t n;
    link_status_t s = link_log(port, buf, sizeof buf, &n);
    if (s) { report(port, s); return; }
    // the adapter's own lines, prefixed so they can't be mistaken for this board's
    char *line = buf;
    while (*line) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        if (*line) printf("rom %c| %s\n", 'A' + port, line);
        if (!nl) break;
        line = nl + 1;
    }
}

static const char HELP[] =
    "rom [a|b] status            the adapter: firmware, role, what it serves\n"
    "rom [a|b] list              its images (* selected, > serving)\n"
    "rom [a|b] restart <n>       restart the running Amiga into image n now (it becomes the default)\n"
    "rom [a|b] menu              restart the running Amiga into the ROM menu\n"
    "rom [a|b] select <n>        boot image n from the next reset\n"
    "rom [a|b] role 16|hi|lo     this adapter's half of a 32-bit pair (from the next reset)\n"
    "rom [a|b] delete <n>        remove image n\n"
    "rom [a|b] log               the adapter's log since the last call\n"
    "rom reset [ms]              hold the Amiga's /RST (chips only on a 68000: use restart)\n";

bool rom_console_line(const char *line) {
    if (strncmp(line, "rom", 3) != 0 || (line[3] != ' ' && line[3] != 0)) return false;
    const char *p = line + 3;
    int port = port_of(&p);
    int n = 0;
    link_status_t s;
    if (!strncmp(p, "readtest", 8)) {   // bench: read image n over the link in 512-byte pieces, as a fetch does
        p += 8;
        int n = 0;
        number(&p, &n);
        static link_list_t l; static uint8_t buf[LINK_READ_MAX];
        link_status_t s = link_list(port, &l);
        if (s || n < 0 || n >= l.count) { printf("rom %c: readtest: list %d\n", 'A' + port, (int)s); return true; }
        link_ref_t r = {l.img[n].crc32, l.img[n].size};
        uint64_t t0 = time_us_64(), worst = 0;
        uint32_t pos = 0;
        for (; pos < r.size; pos += LINK_READ_MAX) {
            uint64_t a = time_us_64();
            s = link_read(port, r, pos, buf, LINK_READ_MAX);
            uint64_t d = time_us_64() - a;
            if (d > worst) worst = d;
            if (s) break;
        }
        printf("rom %c: readtest image %d: %s at %lu of %lu, %lu ms total, worst piece %lu us\n", 'A' + port, n,
               s ? link_status_str(s) : "ok", (unsigned long)pos, (unsigned long)r.size,
               (unsigned long)((time_us_64() - t0) / 1000), (unsigned long)worst);
    } else
    if (!strncmp(p, "quick", 5)) {   // bench: the watch's calls (HELLO + LIST with the 500 ms READY wait), timed
        static link_hello_t h; static link_list_t l;
        uint64_t t0 = time_us_64();
        link_status_t a = link_hello_ms(port, &h, LINK_WAIT_QUICK);
        uint64_t t1 = time_us_64();
        link_status_t b = link_list_ms(port, &l, LINK_WAIT_QUICK);
        uint64_t t2 = time_us_64();
        printf("rom %c: quick hello %d (%lu us), list %d (%lu us)\n", 'A' + port, (int)a, (unsigned long)(t1 - t0),
               (int)b, (unsigned long)(t2 - t1));
    } else
    if (!strncmp(p, "status", 6)) cmd_status(port);
    else if (!strncmp(p, "list", 4)) cmd_list(port);
    else if (!strncmp(p, "log", 3)) cmd_log(port);
    else if (!strncmp(p, "menu", 4)) {
        if ((s = link_restart(port, -1))) report(port, s);
        else printf("rom %c: restarting into the menu\n", 'A' + port);
    } else if (!strncmp(p, "restart", 7) && (p += 7, number(&p, &n))) {
        if ((s = link_restart(port, n))) report(port, s);
        else printf("rom %c: restarting into image %d\n", 'A' + port, n);
    } else if (!strncmp(p, "select", 6) && (p += 6, number(&p, &n))) {
        if ((s = link_select(port, n))) report(port, s);
        else printf("rom %c: image %d boots from the next reset\n", 'A' + port, n);
    } else if (!strncmp(p, "delete", 6) && (p += 6, number(&p, &n))) {
        if ((s = link_delete(port, n))) report(port, s);
        else printf("rom %c: deleted image %d\n", 'A' + port, n);
    } else if (!strncmp(p, "role", 4)) {
        p += 4;
        while (*p == ' ') p++;
        int r = !strcmp(p, "16") ? 0 : !strcmp(p, "hi") ? 1 : !strcmp(p, "lo") ? 2 : -1;
        if (r < 0) printf("rom: role must be 16, hi or lo\n");
        else if ((s = link_role(port, r))) report(port, s);
        else printf("rom %c: role %s from the next reset\n", 'A' + port, ROLE_NAMES[r]);
    } else if (!strncmp(p, "reset", 5)) {
        p += 5;
        if (!number(&p, &n)) n = 500;
        if (n < 10 || n > 5000) n = 500;
        link_amiga_reset((uint32_t)n);
        printf("rom: held /RST for %d ms\n", n);
    } else {
        fputs(HELP, stdout);
    }
    return true;
}
