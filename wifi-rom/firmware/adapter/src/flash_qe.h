#pragma once
#include <stdbool.h>

/*
 * Makes sure the flash's QE bit (SR2 bit 1) is set, and sets it (non-volatile) if not.
 *
 * Why: with QE = 0 the GD25Q128's IO2/IO3 are /WP and /HOLD. The PSRAM shares those lines and every
 * quad PSRAM transfer toggles them, which made the next flash read return zeros and crashed the CPU
 * (found in bring-up, 2026-11-25). Every adapter firmware calls this before touching PSRAM.
 *
 * Returns true if it had to set the bit.
 */
bool flash_ensure_qe(void);
