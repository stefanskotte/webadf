#pragma once
/*
 * The adapters on the USB-serial console: lines starting "rom " (the floppy firmware's own console lines
 * start "wf ", so both grammars share one console). "rom help" lists the commands. Blocks while the
 * adapter answers.
 */
#include <stdbool.h>

// Handles one whole line. False if it isn't a "rom" line (left for the other grammars).
bool rom_console_line(const char *line);

// romnet's echo (`rom netecho on`): one NET POLL per call while it is on. The console's loop calls it between
// characters, and waits for a character only briefly while rom_console_busy() (so the adapter's frames go round fast).
void rom_console_idle(void);
// `rom xfer stats`: Transfer's side of it (rom_xfer.c sets it; NULL: none).
extern void (*rom_console_xfer_print)(void);
bool rom_console_busy(void);
