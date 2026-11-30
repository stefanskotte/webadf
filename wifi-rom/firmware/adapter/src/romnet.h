#pragma once
/*
 * romnet phase 3, the adapter's side of a session (romnet_proto.h has the protocol, the spec the why). Pure logic over
 * the reads it is given, in order: romswitch.c feeds it from the read log on the adapter (romnet_session), the host
 * test (sim/test/test_romnet.c) plays the driver. Frames go through the link's own buffers, never whole anywhere else:
 * an UP frame is written word by word into the link's send buffer as the Amiga reads it out (link.c answers the main
 * board's next NET POLL with it in place); a DOWN frame stays in the link's receive buffer, in the NET POLL that brought
 * it (whose answer waits, link_net_defer), and goes to the Amiga a piece at a time through the overlay.
 * The state, romnet_t, lives in the link's buffer struct (the USB RAM: link_buf_t.net), not in main RAM.
 */
#include <stdbool.h>
#include <stdint.h>
#include "romnet_proto.h"
#include "rom_store.h"

enum { RS_NONE, RS_UNLOCK, RS_OPEN, RS_UP, RS_DOWNWAIT, RS_DOWN, RS_RESULT, RS_INFO };
enum { RN_END_LOCK = 1, RN_END_STRAY, RN_END_IDLE, RN_END_MAX, RN_END_UNLOCK, RN_END_NOWINDOW };

typedef struct {
    uint8_t state;        // RS_*
    uint8_t k;            // unlock reads matched so far
    uint8_t end;          // why the last session ended (RN_END_*)
    uint8_t up_seq;       // the UP frame being read, or held
    bool up_held;         // an UP frame is in the link's send buffer, for the main board's next NET POLL
    bool down_in;         // a NET POLL holds a DOWN frame in the link's receive buffer, its answer waiting
    bool down_done;       // ... and how it went: delivered (DOWNOK), or not
    bool down_ok;
    bool up_bad;          // the log lost words of the UP frame being read
    bool up_out;          // the UP held has gone out in a NET POLL's answer (the main board has it, unless that answer
                          // was lost): not dropped if the session ends before its ack
    uint8_t res_n;        // RESULT's values so far
    uint8_t mb_waiting;   // the DOWN frames the main board holds (its last POLL's waiting byte)
    uint8_t piece;        // the DOWN piece in the overlay
    uint16_t ovn;         // the overlay's length, words
    uint32_t ov;          // ... its first word index
    uint16_t up_len, up_w;   // the UP frame's bytes (from its header) and words seen after the header
    uint32_t up_crc;      // its CRC-32 so far (as crc32_update keeps it), for the link
    uint32_t up_sum;      // its rn_sum so far (the Amiga's check)
    uint32_t down_sum;    // the DOWN frame's rn_sum (romnet_down_sum, as it arrives)
    uint16_t up_hi;       // the received CRC's high word
    uint32_t t_knock, t_open, t_last, t_down;   // us
    uint32_t last_idx;
    uint16_t res[3];
    // counters (since the adapter started)
    uint32_t knocks, sessions, ups, upbad, downs, downbad, strays, updrop;
    // this session's, for its log line
    uint16_t s_ups, s_upbad, s_downs, s_downbad, s_nodown, s_busy;
    // Where a transfer's time goes (bench 2026-11-30; NET STATS, `rom xfer stats`): sessions opened, their length
    // (us: sum, longest), frames moved (sum, most in one), the gap from a session's end to the next knock (< 6 ms: the
    // driver's 4 ms follow-on turns; < 25: a VBL; < 110: every fifth VBL; more), and the DOWNs refused by why: no
    // session, another DOWN in, the session locked before it was asked for (late), its check.
    uint32_t st_us, st_us_max, st_frames, st_frames_max, st_gap[4], t_end;
    uint32_t ref_none, ref_busy, ref_late, ref_check;   // (ref_check: the link's CRC; the two below the rest of it)
    uint32_t ref_badsum, ref_aborted;   // refused: the Amiga's check failed (DOWNBAD); a session ended while it was read
    uint16_t drv[RN_INFO_MAX];   // the driver's last INFO (romnet_proto.h): its build id and counters; 0 none yet
    uint8_t drv_n, drv_want;     // its words (drv_n), and how many the one in progress has (0: the count is next)
                                   // (RN_INFO_WORDS 20: in the link buffer, USB RAM, not the adapter's main RAM)
    uint32_t drv_infos;            // INFOs heard
} romnet_t;

// Where the overlay goes in image e (romnet_proto.h rn_overlay): its first word, *n its length; 0 if none.
uint32_t romnet_overlay(const rom_entry_t *e, unsigned *n);

// A knock was seen (the log runs now, every read): the unlock may follow. e: the image being served.
void romnet_knock(romnet_t *r, const rom_entry_t *e, uint32_t us);

// One ROM read, in order. Returns false once the session has ended (the overlay is the image again).
bool romnet_read(romnet_t *r, const rom_entry_t *e, uint32_t idx, uint32_t us);

// Time passing with no read (the log empty): the timeouts. False once the session has ended.
// Between sessions (romserve.c's loop): a held DOWN past RN_HOLD_US is refused.
void romnet_idle(romnet_t *r, uint32_t us);
bool romnet_poll(romnet_t *r, const rom_entry_t *e, uint32_t us);

// The rn_sum the Amiga checks a DOWN frame by, from the waiting NET POLL's frame (link.c, once its CRC-32 checked).
uint32_t romnet_down_sum(void);

// The link brought a DOWN frame (a NET POLL, its answer deferred): to the Amiga if it waits for one.
void romnet_down_arrived(romnet_t *r);

// The log lost n reads: in an UP frame that frame fails (its words are gone); elsewhere nothing (polls).
void romnet_lost(romnet_t *r, uint32_t n);

// Ends the session now (why: RN_END_*): the overlay's words back from flash, a DOWN still waiting answered (not
// delivered), the log line.
void romnet_close(romnet_t *r, const rom_entry_t *e, int why);

// The session on the adapter (romnet.c): from a knock until it ends. e: the image served; busy: the LED, the link and the
// trial's watchdog, every ms. Only in phase 0 (ROMSWITCH_IDLE), a 16-bit role (the caller checks).
void romnet_session(const rom_entry_t *e, void (*busy)(void));

// True while the session reads an UP frame: the link must not be served (the frame is being written into its send
// buffer).
static inline bool romnet_streaming(const romnet_t *r) { return r->state == RS_UP; }
