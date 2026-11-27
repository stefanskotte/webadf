#pragma once
/*
 * The adapters on the USB-serial console: lines starting "rom " (the floppy firmware's own console lines
 * start "wf ", so both grammars share one console). "rom help" lists the commands. Blocks while the
 * adapter answers.
 */
#include <stdbool.h>

// Handles one whole line. False if it isn't a "rom" line (left for the other grammars).
bool rom_console_line(const char *line);
