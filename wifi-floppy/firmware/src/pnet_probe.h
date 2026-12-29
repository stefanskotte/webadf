/* When a PaulaNET reply starts: learned from the Amiga while it runs, not a fixed delay.
 *
 * The driver looks for the sync only in the first 2 ms of its read, and when that read starts after SIDE goes to 1
 * depends on the Amiga: trackdisk waits 1,500 us and then runs code whose speed follows the CPU and where the
 * Kickstart is read from. No single start suits them all (bench 2026-12-29: 2,360 us was right for a Kickstart in ROM
 * and missed every read with the same Kickstart in fast memory).
 *
 * The Amiga says itself whether it got a reply: the driver reads (the header, then the payload) and then writes, and
 * that write acknowledges the frames it read. So a round, from one write to the next, was
 *   good   -> its write acknowledges our frames, after no more than two reads;
 *   missed -> it does not, or it took more reads, or the head stepped above cylinder 77 (the driver does that before
 *             its third try, so two reads in a row found nothing).
 * This needs nothing from the ROM's drive selects, which pulse SIDE differently after every operation. A round whose
 * reply held no frames says nothing: an empty reply repeats every 2.5 ms, so any start finds a sync in it.
 *
 * Learning: from a start that works, step outwards both ways until a start misses, then use the middle of what works.
 * After that nothing is tried any more, until PNET_PROBE_LOST rounds in a row miss: then it learns again.
 *
 * Pure: no hardware, no time of its own. On the board every call runs on core0 with interrupts off, or in an ISR. */
#ifndef PNET_PROBE_H
#define PNET_PROBE_H
#include <stdbool.h>
#include <stdint.h>

#define PNET_PROBE_N         10u
#define PNET_PROBE_FIRST_US  750u
#define PNET_PROBE_STEP_US   300u
#define PNET_PROBE_START     2u        /* 1,350 us: right for reads that start 1.2-3.2 ms after SIDE */
#define PNET_PROBE_READ_US   15000u    /* SIDE at 1 this long is a read (1,024 bytes: 16.2 ms), not a drive select */
#define PNET_PROBE_GOOD      2u        /* good rounds before a start counts as working */
#define PNET_PROBE_BAD       2u        /* misses in a row that end a trial */
#define PNET_PROBE_LATE      4u        /* rounds in a row whose stream came late: this board cannot start that early */
#define PNET_PROBE_LOST      3u        /* misses in a row at the learned start before it learns again */

typedef enum { PNET_PROBE_NONE, PNET_PROBE_OK, PNET_PROBE_MISS } pnet_probe_result_t;

typedef struct {
    uint8_t  cur;                    /* the start in use, or on trial */
    uint8_t  lo, hi;                 /* the starts known to work, once `found` */
    bool     found;                  /* some start works */
    bool     low_done, high_done;    /* that side's end is known; both: learned */
    uint8_t  good;                   /* good rounds of the trial so far */
    uint8_t  bad_run, late_run;
    /* the round in progress */
    bool     high, late, frames;     /* the stay on side 1 now: since high_us, its stream late, its reply holds frames */
    bool     void_round;             /* a read's stream was late */
    uint8_t  reads;                  /* reads of a reply with frames */
    uint32_t high_us;
    /* for the log */
    uint32_t ok[PNET_PROBE_N], miss[PNET_PROBE_N];
    uint32_t searches;
} pnet_probe_t;

void pnet_probe_init(pnet_probe_t *p);
static inline uint32_t pnet_probe_start_us(unsigned k) { return PNET_PROBE_FIRST_US + PNET_PROBE_STEP_US * k; }
static inline bool pnet_probe_learned(const pnet_probe_t *p) { return p->found && p->low_done && p->high_done; }

/* A reply is about to be streamed: when it starts, in us after SIDE went to 1. `frames`: it holds some. */
uint32_t pnet_probe_begin(pnet_probe_t *p, bool frames);
/* That stream started later than asked: if the Amiga reads it, the round says nothing about the start. */
void pnet_probe_late(pnet_probe_t *p);
/* A SIDE edge with DF1's head on cylinder 77; side is the level now. */
void pnet_probe_edge(pnet_probe_t *p, uint32_t now_us, int side);
/* DF1's head left cylinder 77 or moved on: `away` cylinders above it (below: negative). */
pnet_probe_result_t pnet_probe_left(pnet_probe_t *p, int away);
/* A write came in and its header was good. `acked`: it acknowledged frames of ours. */
pnet_probe_result_t pnet_probe_wrote(pnet_probe_t *p, bool acked);
/* A write came in that could not be read: the Amiga reads the same reply again, a round of its own. */
void pnet_probe_refused(pnet_probe_t *p);
#endif
