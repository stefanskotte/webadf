#pragma once
/*
 * The adapters on the USB-serial console: lines starting "rom " (the floppy firmware's own console lines
 * start "wf ", so both grammars share one console). "rom help" lists the commands. Blocks while the
 * adapter answers.
 */
#include <stdbool.h>
#include "rom_report.h"   // rom_diag_net_t

// Handles one whole line. False if it isn't a "rom" line (left for the other grammars).
bool rom_console_line(const char *line);

// romnet's echo (`rom netecho on`): one NET POLL per call while it is on. The console's loop calls it between
// characters, and waits for a character only briefly while rom_console_busy() (so the adapter's frames go round fast).
void rom_console_idle(void);
// `rom xfer stats`: Transfer's side of it (rom_xfer.c sets it; NULL: none).
extern void (*rom_console_xfer_print)(void);
bool rom_console_busy(void);
// romnet's figures for the status's diag object (rom_host.h env->net_diag): the pump's link counters and the router's
// NAT. Read from the poll's core while the console's core pumps: counters, a torn one costs nothing.
void rom_console_net_diag(void *ctx, rom_diag_net_t *out);
