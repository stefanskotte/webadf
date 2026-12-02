#ifndef FLOPPY_POWER_H
#define FLOPPY_POWER_H
// ---------------------------------------------------------------------------
// Rev D: is the floppy side powered? (the pure half; main.c acts on it)
//
// Rev D can run from the ROM sockets' 5 V alone (a diode from each FFC's 5 V
// into VSYS), with nothing on its floppy power header. The floppy bus pull-ups
// hang from the floppy +5V, so then every floppy input reads asserted (SEL0,
// SEL1, MTR, ... all low), and the status gate, which drives the outputs while
// SEL0 reads asserted, would drive them. U8 (the PCA9536 at 0x41, rev C's
// original-drive expander) reads FLOPPY_5V on IO2: high = floppy power present.
//
// At power-on, beside the original drive's read of U8 and before the bus is
// driven: absent -> the floppy emulation's outputs are never handed to PIO
// (every output pad released, the bus left alone); the network and the ROM
// host run as ever, and the status report says "floppy":{"power":false}.
// The rest of the floppy side runs on unchanged: its inputs read all low,
// which bus_power.h already takes for "the Amiga is off" (the motor latch
// cleared, never activity) -- the same path a USB-powered board with the
// Amiga switched off has always taken.
//
// While absent, core1 reads IO2 again every FP_RECHECK_MS; seen high on
// FP_PRESENT_READS reads in a row (a supply coming up, not a glitch), the
// board reboots: the clean way into normal floppy operation, everything set
// up from the start with the power there. A failed read changes nothing.
//
// Rev B/C and the PIM726 trial have no such sense: never asked (FP_UNSENSED).
// ---------------------------------------------------------------------------
#include <stdbool.h>
#include <stdint.h>

#define FP_BIT_FLOPPY_5V  0x04u   // U8 IO2 (the PCA9536's input register): high = floppy +5V present
#define FP_RECHECK_MS     1000u
#define FP_PRESENT_READS  2u

typedef enum {
    FP_UNSENSED = 0,   // no sense on this board (or U8 did not answer at power-on): the floppy side runs as ever
    FP_PRESENT,        // sensed, powered: the floppy side runs
    FP_ABSENT,         // sensed, no floppy power: the outputs stay released; the network and ROM host run
} fp_boot_t;

// The power-on decision. sensed: this build's board has the sense (rev D). read_ok false (U8 silent, a NAK, a
// held bus): FP_UNSENSED, so the board does what it did before the sense existed.
fp_boot_t fp_boot_decide(bool sensed, bool read_ok, uint8_t input_reg);

typedef struct {
    bool absent;          // the power-on decision was FP_ABSENT (nothing else is ever rechecked)
    uint8_t highs;        // IO2 read high this many times in a row
    uint32_t next_ms;     // the next read is due
} fp_watch_t;

void fp_watch_init(fp_watch_t *w, fp_boot_t boot, uint32_t now_ms);
// Due for a read now? (absent boots only, every FP_RECHECK_MS)
bool fp_watch_due(const fp_watch_t *w, uint32_t now_ms);
// One read's result. True: reboot now (floppy power came and stayed). A failed read resets nothing and counts
// nothing.
bool fp_watch_step(fp_watch_t *w, bool read_ok, uint8_t input_reg, uint32_t now_ms);

#endif
