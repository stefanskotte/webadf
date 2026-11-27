/*
 * wifirom main board. Stage 1: the adapter link and the USB-serial console ("rom help"). The webadf client
 * (Wi-Fi, pairing, polling for the desired ROM) comes next, from the floppy firmware's sources.
 */
#include <stdio.h>
#include <string.h>
#include "adapter_link.h"
#include "pico/stdlib.h"
#include "rom_console.h"

#define LINE_MAX 128

int main(void) {
    stdio_init_all();
    link_init();
    char line[LINE_MAX + 1];
    int len = 0;
    printf("wifirom main board (" __DATE__ " " __TIME__ "): type \"rom help\"\n");
    while (true) {
        int c = getchar_timeout_us(10000);
        if (c == PICO_ERROR_TIMEOUT) continue;
        if (c == '\r' || c == '\n') {
            line[len] = 0;
            if (len) rom_console_line(line);
            len = 0;
        } else if (len < LINE_MAX) {
            line[len++] = (char)c;
        }
    }
}
