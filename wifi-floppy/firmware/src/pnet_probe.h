#ifndef PNET_PROBE_H
#define PNET_PROBE_H
/*
 * When to start a reply to the Amiga's PaulaNET driver: learned from the Amiga itself, never from its model.
 *
 * trackdisk (Kickstart 3.1, $FC5742) selects the drive -- a ~1 us blip on SIDE -- waits 1,500 us on timer.device and
 * starts the read DMA. The CPU's own overhead comes on top: next to none with Kickstart in fast memory, over a
 * millisecond on a plain 68000. The driver then looks for the sync in the first 128 bytes (2.02 ms) only, so one
 * fixed start cannot suit every Amiga (2,360 us failed 100% with MapROM on, bench 2026-12-29). The driver's INDEXSYNC
 * flag is no help: exec's DoIO overwrites io_Flags, so the read never waits for INDEX.
 *
 * What the board can see is how each HEADER read ended, whatever the CPU's speed:
 *   the sync was found   -> the driver seeks to side 0: SIDE blips (the select), then goes to 0 and stays there;
 *   it was not           -> the driver reads again: SIDE blips and stays 1, or the head steps away (its third try).
 * So every header read is a probe of the start it was given. The starts lie on a grid; the one used is the middle
 * of the run that works, a few reads go to the others to keep that run known, and while none works each read tries
 * the next. Pure: main.c feeds it the edges, from the SIDE interrupt and the loop of one core.
 */
#include <stdbool.h>
#include <stdint.h>

#define PNET_PROBE_N         11u
#define PNET_PROBE_FIRST_US  450u
#define PNET_PROBE_STEP_US   300u
#define PNET_PROBE_START     4u        /* 1,650 us: the sync lands just inside the window of the earliest read (1,500 us) */
#define PNET_PROBE_READ_US   15000u    /* a read is at least 1,024 bytes, 16.2 ms: a shorter stay on side 1 is not one */
#define PNET_PROBE_BLIP_US   12u       /* the drive select's blip is two CIA writes; a seek to side 0 lasts longer */
#define PNET_PROBE_HOLD_US   200u      /* side 1 this long after a read's last edge: the driver reads again */
#define PNET_PROBE_SETTLE_US 1000u     /* side 0 this long with the head still there: the read was good */
#define PNET_PROBE_EXPLORE   16u       /* one header read in this many tries another start... */
#define PNET_PROBE_LEARN     (2u * PNET_PROBE_N)   /* ...but every other one until this many have, after boot or a search */
#define PNET_PROBE_LOST      4u        /* misses in a row at the start in use: search again */

typedef enum { PNET_PROBE_NONE, PNET_PROBE_OK, PNET_PROBE_MISS } pnet_probe_result_t;

typedef struct {
    uint8_t  ok[PNET_PROBE_N], miss[PNET_PROBE_N];   /* recent results: both halve when either reaches 32 */
    uint8_t  cur;                    /* the start in use */
    uint8_t  used;                   /* the start the read in progress was given */
    uint8_t  next;                   /* the start the next header read gets */
    uint8_t  sweep;                  /* searching: the next start to try */
    uint8_t  bad_run;                /* misses in a row at `cur` */
    uint8_t  turn, look;             /* when, and which, the next explored start is */
    uint8_t  learn;                  /* explored reads still owed at the quick pace */
    bool     missed;                 /* the last judged read failed: its retry never explores */
    bool     searching;
    bool     judged;                 /* the read in progress is a header read whose start was on time */
    bool     payload_next;           /* the last header announced frames: the next read is not a header read */
    bool     high;                   /* SIDE is 1 since high_us, else 0 since low_us */
    bool     ended;                  /* a read ended; how is not known yet: start no stream until it is */
    uint32_t high_us, low_us, end_us;
    uint32_t n_ok, n_miss, searches; /* for the log */
    uint32_t blip_max, gap_max, seek_min;   /* us: the widest blip, the longest wait for side 0 after it, the shortest seek */
} pnet_probe_t;

void pnet_probe_init(pnet_probe_t *p);
uint32_t pnet_probe_us(unsigned k);

/* A side-1 stream is about to be started for a read: the start to use, us after the SIDE edge. The same until a
 * result comes in, so a stream started twice for one read is one probe. */
uint32_t pnet_probe_begin(pnet_probe_t *p);
/* That start could not be kept (the loop came late): its result says nothing. */
void pnet_probe_void(pnet_probe_t *p);

/* A SIDE edge with DF1's head on cylinder 77; side is the level now. `frames`: the reply being read announces some. */
pnet_probe_result_t pnet_probe_edge(pnet_probe_t *p, uint32_t now_us, int side, bool frames);
/* From the loop, every pass while `ended`: the verdict once SIDE has stayed at 1 or at 0 long enough. */
pnet_probe_result_t pnet_probe_tick(pnet_probe_t *p, uint32_t now_us, bool frames);
/* The head left cylinder 77: a read that just ended had failed three times. */
pnet_probe_result_t pnet_probe_left(pnet_probe_t *p);
/* The Amiga wrote a batch: the next read is a header read. */
void pnet_probe_wrote(pnet_probe_t *p);
#endif
