// Host tests for adapter_update.c (the main board keeping the adapters' own firmware at its version) against a fake
// adapter that takes FW_BEGIN/DATA/END/BOOT as firmware/adapter/src/link.c does, and restarts as its fw_slot.c does.
// Run: make -C wifi-rom/firmware/mainboard/test
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "adapter_update.h"
#include "link_frames.h"
#include "sha256.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
#define CHECK_STR(got, want) do { if (strcmp((got), (want))) { \
    printf("  FAIL %s:%d:\n    got  \"%s\"\n    want \"%s\"\n", __FILE__, __LINE__, (got), (want)); failures++; } } while (0)

#define NEW "0.2.1+gabc1234"
#define OLD "0.2.0+g1111111"

// What the adapter does after FW_BOOT
typedef enum { BOOT_GOOD, BOOT_REVERT, BOOT_DEAD, BOOT_NO_BUY, BOOT_STAY } boot_mode_t;

typedef struct {
    bool powered;
    char ver[40];
    uint8_t proto, slot, phase;
    bool trial, ready, open;
    uint32_t reads;
    uint32_t reads_per_frame;   // the Amiga reading the ROM while frames come (a running Amiga)
    int reads_from_frame;       // ... from this FW_DATA frame on (0: from the start)
    link_status_t begin_answer; // FW_BEGIN answers this instead (BUSY, UNKNOWN, SPACE ...)
    int begin_busy_times;       // ... only this many times (0: always)
    bool damage;                // a byte goes wrong on the way: FW_END's SHA-256 doesn't match
    bool not_tbyb;              // FW_END: not a TBYB image (2)
    boot_mode_t mode;
    uint32_t down_until;        // restarting: no answer before this
    bool rebooted, hello_since_boot;
    uint8_t sha[32];
    uint8_t *got;
    uint32_t size, pos;
    // what came
    int begins, datas, ends, boots, hellos;
    uint32_t last_data_pos;
    bool data_in_order;
} fake_t;

static fake_t A[LINK_PORTS];
static uint32_t s_now;
static int s_lock;
static char s_seq[256];   // the frames in order: "B<port>" begin, "E" end, "R" restart (boot)
static int s_progress[LINK_PORTS][16], s_nprog[LINK_PORTS];
static bool s_lock_in_sleep;

static void seq(char c, int port) {
    size_t n = strlen(s_seq);
    if (n + 2 < sizeof s_seq) { s_seq[n] = c; s_seq[n + 1] = (char)('A' + port); s_seq[n + 2] = 0; }
}

static void hello_of(int p, link_hello_t *h) {
    fake_t *f = &A[p];
    memset(h, 0, sizeof *h);
    h->proto = f->proto;
    h->phase = f->phase;
    h->reads = f->reads;
    snprintf(h->fw, sizeof h->fw, "romserve %s Nov 29 2026", f->ver);
    if (f->proto >= LINK_PROTO_FW) {
        h->fw_known = true;
        h->fw_slot = f->slot;
        h->fw_trial = f->trial;
        h->fw_ready = f->ready;
    }
}

static link_status_t e_hello(void *ctx, int p, link_hello_t *h) {
    fake_t *f = &A[p];
    s_now += 1;
    if (!f->powered) return LINK_E_UNPOWERED;
    if (f->rebooted && (int32_t)(s_now - f->down_until) < 0) return LINK_E_TIMEOUT;
    if (f->rebooted && f->mode == BOOT_DEAD) return LINK_E_TIMEOUT;
    f->hellos++;
    hello_of(p, h);
    // the adapter buys at its first HELLO after the restart (fw_slot_poll, from its main loop: by the next one)
    if (f->rebooted && f->trial && f->mode == BOOT_GOOD) {
        if (f->hello_since_boot) f->trial = false;
        f->hello_since_boot = true;
        hello_of(p, h);
        h->fw_trial = f->trial || !f->hello_since_boot;
    }
    return LINK_OK;
}

static void restart(int p) {
    fake_t *f = &A[p];
    f->rebooted = true;
    f->down_until = s_now + 300;   // ~tens of ms to restart, the image's load; the first HELLO 500 ms later finds it
    f->hello_since_boot = false;
    switch (f->mode) {
    case BOOT_GOOD: case BOOT_NO_BUY:
        snprintf(f->ver, sizeof f->ver, "%s", NEW);
        f->trial = true;
        f->ready = false;
        f->slot ^= 1;
        break;
    case BOOT_REVERT:   // the new one didn't start: the boot ROM back on the old slot, the waiting image forgotten
        f->ready = false;
        break;
    case BOOT_DEAD: break;
    case BOOT_STAY: f->rebooted = false; break;   // never goes: the old one answers, the image still waiting
    }
}

static link_status_t e_call(void *ctx, int p, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got) {
    fake_t *f = &A[p];
    s_now += 2;
    CHECK(s_lock > 0);   // every FW frame under the lock
    if (got) *got = 0;
    if (!f->powered) return LINK_E_UNPOWERED;
    bool fw = f->proto >= LINK_PROTO_FW && f->slot != 3;
    switch (req[0]) {
    case 0x13: {
        seq('B', p);
        f->begins++;
        CHECK(n == LINK_FW_BEGIN_FRAME);
        if (!fw) return LINK_E_UNKNOWN;
        if (f->begin_answer && (f->begin_busy_times == 0 || f->begins <= f->begin_busy_times)) return f->begin_answer;
        f->size = req[1] | req[2] << 8 | req[3] << 16 | (uint32_t)req[4] << 24;
        memcpy(f->sha, req + 5, 32);
        free(f->got);
        f->got = calloc(1, f->size);
        f->pos = 0;
        f->open = true;
        f->ready = false;
        f->data_in_order = true;
        if (out && max >= 1) { out[0] = (uint8_t)(f->slot ^ 1); *got = 1; }
        return LINK_OK;
    }
    case 0x14: {
        if (!fw) return LINK_E_UNKNOWN;
        if (!f->open) return LINK_E_ORDER;
        uint32_t pos = req[1] | req[2] << 8 | req[3] << 16 | (uint32_t)req[4] << 24;
        if (pos != f->pos || pos + (n - 5) > f->size) { f->data_in_order = false; return LINK_E_ARGS; }
        CHECK(n - 5 <= LINK_UPLOAD_BLOCK);
        memcpy(f->got + pos, req + 5, n - 5);
        f->pos += (uint32_t)(n - 5);
        f->datas++;
        f->last_data_pos = pos;
        if (f->datas >= f->reads_from_frame) f->reads += f->reads_per_frame;
        return LINK_OK;
    }
    case 0x15: {
        seq('E', p);
        f->ends++;
        if (!fw) return LINK_E_UNKNOWN;
        if (!f->open || f->pos != f->size) return LINK_E_ORDER;
        f->open = false;
        if (f->damage) f->got[f->size / 2] ^= 1;
        sha256_t s;
        uint8_t d[32];
        sha256_init(&s);
        sha256_update(&s, f->got, f->size);
        sha256_final(&s, d);
        if (memcmp(d, f->sha, 32)) return LINK_E_CRC;
        if (f->not_tbyb) return LINK_E_ARGS;
        f->ready = true;
        return LINK_OK;
    }
    case 0x16:
        seq('R', p);
        f->boots++;
        if (!fw) return LINK_E_UNKNOWN;
        if (!f->ready) return LINK_E_ORDER;
        restart(p);
        return LINK_OK;
    }
    return LINK_E_UNKNOWN;
}

static void e_lock(void *ctx) { s_lock++; }
static void e_unlock(void *ctx) { s_lock--; }
static void e_sleep(void *ctx, uint32_t ms) {
    if (s_lock) s_lock_in_sleep = true;
    s_now += ms;
}
static uint32_t e_now(void *ctx) { return s_now; }
static void e_progress(void *ctx, int p, uint8_t pct) {
    if (s_nprog[p] < 16) s_progress[p][s_nprog[p]++] = pct;
}

static uint8_t s_img[110 * 1024 + 300];   // ~the size of romserve.bin, not a whole number of pieces
static uint8_t s_sha[32];
static au_env_t env;

static void reset(void) {
    for (int p = 0; p < LINK_PORTS; p++) free(A[p].got);
    memset(A, 0, sizeof A);
    s_now = 1000;
    s_lock = 0;
    s_seq[0] = 0;
    memset(s_nprog, 0, sizeof s_nprog);
    s_lock_in_sleep = false;
    for (size_t i = 0; i < sizeof s_img; i++) s_img[i] = (uint8_t)(i * 7 + 3);
    sha256_t s;
    sha256_init(&s);
    sha256_update(&s, s_img, sizeof s_img);
    sha256_final(&s, s_sha);
    env = (au_env_t){e_hello, e_call, e_lock, e_unlock, e_sleep, e_now, e_progress, NULL, NULL, s_img,
                     sizeof s_img, s_sha};
}

// An adapter of proto 6 on port p, partitioned (slot A running), at version ver.
static void adapter(int p, const char *ver) {
    fake_t *f = &A[p];
    f->powered = true;
    f->proto = 6;
    f->slot = 0;
    snprintf(f->ver, sizeof f->ver, "%s", ver);
    f->reads = 1000000;
}

// The watch's look (every port fresh, as board_scan's would be), handed to au_observe.
static void look(au_t *u, bool fresh) {
    static rom_board_t b;
    memset(&b, 0, sizeof b);
    for (int p = 0; p < LINK_PORTS; p++) {
        rom_port_t *q = &b.port[p];
        q->powered = A[p].powered;
        if (!q->powered) continue;
        q->hello_st = e_hello(NULL, p, &q->hello);
        q->fresh = fresh && q->hello_st == LINK_OK;
    }
    au_observe(u, &b, s_now);
}

// Watches every 5 s for ms, the Amiga reading `rate` per look (0: off).
static void watch_for(au_t *u, uint32_t ms, uint32_t rate) {
    for (uint32_t t = 0; t < ms; t += 5000) {
        for (int p = 0; p < LINK_PORTS; p++) A[p].reads += rate;
        look(u, true);
        s_now += 5000;
    }
    look(u, true);
}

static const char *state(const au_t *u, int p) {
    static char s[LINK_PORTS][ROM_FW_STATE_MAX];
    au_state_text(u, p, s[p], sizeof s[p]);
    return s[p];
}

// ---------------------------------------------------------------------------------------------------------------

// The decision: an adapter due waits while the Amiga runs (ROM reads moving), goes once they have stood still for
// AU_QUIET_MS, and a stale answer (a port's last answer standing in) never counts as still.
static void test_off_vs_running(void) {
    reset();
    au_t u;
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    int ports[LINK_PORTS];
    watch_for(&u, 30000, 5000);   // running
    CHECK_STR(state(&u, 0), "waiting");
    CHECK(!u.quiet && au_begin(&u, s_now, ports) == 0);
    // the reads stop: not yet off before AU_QUIET_MS
    A[0].reads += 1;
    look(&u, true);
    s_now += AU_QUIET_MS - 2;   // (each fake HELLO takes 1 ms)
    look(&u, true);
    CHECK_STR(state(&u, 0), "waiting");
    s_now += 1;
    look(&u, true);
    CHECK(u.quiet);
    CHECK_STR(state(&u, 0), "due");
    // standing in answers (not fresh) don't make it older: running again, then 20 s of stale looks
    A[0].reads += 10;
    look(&u, true);
    CHECK_STR(state(&u, 0), "waiting");
    for (int i = 0; i < 4; i++) { s_now += 5000; look(&u, false); }
    CHECK_STR(state(&u, 0), "waiting");
    // ... and a fresh look that old is stale for the quiet too
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    look(&u, true);
    s_now += AU_QUIET_MS;
    look(&u, true);
    CHECK(u.quiet);
    s_now += AU_FRESH_MS + 1;
    look(&u, false);
    CHECK(!u.quiet);
    // the banner, the start-up check or the menu up (phase not 0): the Amiga is on
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    A[0].phase = 2;
    watch_for(&u, 20000, 0);
    CHECK(!u.quiet);
    CHECK_STR(state(&u, 0), "waiting");
    // a pair: both halves must be still (one reading is a running Amiga)
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    adapter(LINK_PORT_B, OLD);
    for (int i = 0; i < 5; i++) { A[1].reads += 100; look(&u, true); s_now += 5000; }
    CHECK(!u.quiet);
    CHECK_STR(state(&u, 0), "waiting");
    CHECK_STR(state(&u, 1), "waiting");
    watch_for(&u, 15000, 0);
    CHECK(u.quiet);
    CHECK(au_begin(&u, s_now, ports) == 2 && ports[0] == LINK_PORT_B && ports[1] == LINK_PORT_A);   // B first
    CHECK_STR(state(&u, 0), "updating 0%");
    // current, and nothing to say
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, NEW);
    watch_for(&u, 20000, 0);
    CHECK_STR(state(&u, 0), "current");
    CHECK_STR(state(&u, 1), "");
    CHECK(au_begin(&u, s_now, ports) == 0);
    // an unpowered port forgets all (the Amiga switched off: the adapter starts over)
    A[0].powered = false;
    look(&u, true);
    CHECK_STR(state(&u, 0), "");
}

// The upload: FW_BEGIN size + sha256, FW_DATA in order in 1 KB pieces, FW_END, FW_BOOT, all under the lock; the
// restart's wait without it, its HELLO prompt (the adapter keeps the image at its first answer).
static void test_upload_sequence(void) {
    reset();
    au_t u;
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    watch_for(&u, 15000, 0);
    int ports[LINK_PORTS];
    CHECK(au_begin(&u, s_now, ports) == 1 && ports[0] == LINK_PORT_A);
    uint32_t t0 = s_now;
    const char *why = au_run(&u, &env, ports, 1, false);
    CHECK(why == NULL);
    CHECK_STR(s_seq, "BAEARA");
    CHECK(A[0].begins == 1 && A[0].ends == 1 && A[0].boots == 1);
    CHECK(A[0].size == sizeof s_img && !memcmp(A[0].sha, s_sha, 32));
    CHECK(A[0].data_in_order && A[0].datas == (int)((sizeof s_img + 1023) / 1024));
    CHECK(A[0].got && !memcmp(A[0].got, s_img, sizeof s_img));
    CHECK(s_lock == 0 && !s_lock_in_sleep);
    CHECK(!strcmp(A[0].ver, NEW) && !A[0].trial);   // kept
    CHECK_STR(state(&u, 0), "current");
    CHECK(s_now - t0 < 5000);   // the HELLO came promptly after the restart
    CHECK(s_nprog[0] >= 10 && s_progress[0][0] == 0 && s_progress[0][s_nprog[0] - 1] == 100);
    look(&u, true);
    CHECK_STR(state(&u, 0), "current");
}

// The Amiga switched on (reads moving) while the upload ran: no FW_BOOT, waiting again; the next quiet does it all.
static void test_amiga_on_mid_upload(void) {
    reset();
    au_t u;
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    watch_for(&u, 15000, 0);
    int ports[LINK_PORTS];
    CHECK(au_begin(&u, s_now, ports) == 1);
    A[0].reads_per_frame = 3;
    A[0].reads_from_frame = 50;
    CHECK(au_run(&u, &env, ports, 1, false) == AU_AMIGA_ON);
    CHECK(A[0].ends == 1 && A[0].boots == 0 && A[0].ready);   // the image waits; nothing restarted
    CHECK_STR(state(&u, 0), "waiting");
    CHECK(s_lock == 0);
    // still running: nothing picked
    look(&u, true);
    CHECK(au_begin(&u, s_now, ports) == 0);
    // reads moved between the look and the run: nothing sent at all
    A[0].reads_per_frame = 0;
    watch_for(&u, 15000, 0);
    CHECK(au_begin(&u, s_now, ports) == 1);
    A[0].reads += 1;
    int begins = A[0].begins;
    CHECK(au_run(&u, &env, ports, 1, false) == AU_AMIGA_ON);
    CHECK(A[0].begins == begins);
    CHECK_STR(state(&u, 0), "waiting");
    // off again: the whole update
    watch_for(&u, 15000, 0);
    CHECK(au_begin(&u, s_now, ports) == 1);
    CHECK(au_run(&u, &env, ports, 1, false) == NULL);
    CHECK_STR(state(&u, 0), "current");
}

// The job ("Update now"): under a running Amiga too; one port or both (B then A); one current already is left alone.
static void test_job(void) {
    reset();
    au_t u;
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    adapter(LINK_PORT_B, OLD);
    A[0].reads_per_frame = A[1].reads_per_frame = 100;   // running throughout
    watch_for(&u, 20000, 1000);
    CHECK_STR(state(&u, 0), "waiting");
    CHECK(au_job(&u, &env, -1) == NULL);
    CHECK_STR(s_seq, "BBEBRBBAEARA");
    CHECK_STR(state(&u, 0), "current");
    CHECK_STR(state(&u, 1), "current");
    // again: both current, nothing sent
    s_seq[0] = 0;
    CHECK(au_job(&u, &env, -1) == NULL);
    CHECK_STR(s_seq, "");
    // one port named
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    adapter(LINK_PORT_B, OLD);
    CHECK(au_job(&u, &env, LINK_PORT_A) == NULL);
    CHECK_STR(s_seq, "BAEARA");
    CHECK(A[1].begins == 0);
    // a 16-bit board, its adapter on A, B unpowered: every powered one
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    CHECK(au_job(&u, &env, -1) == NULL);
    CHECK_STR(s_seq, "BAEARA");
    // none powered: amiga off; a named port not there: the same; one that doesn't answer: nothing done
    reset();
    au_init(&u, NEW, NULL);
    CHECK_STR(au_job(&u, &env, -1), "amiga off");
    adapter(LINK_PORT_A, OLD);
    CHECK_STR(au_job(&u, &env, LINK_PORT_B), "amiga off");
    A[1].powered = true;
    A[1].rebooted = true;
    A[1].mode = BOOT_DEAD;
    CHECK_STR(au_job(&u, &env, -1), "no answer");
    CHECK(A[0].begins == 0);
}

// An adapter without the FW commands: before proto 6, or booted unpartitioned (slot 3), or one that answers
// FW_BEGIN "unknown command": "needs SWD install", never tried by itself (no retry storm), the job says so.
static void test_old_adapter(void) {
    au_t u;
    int ports[LINK_PORTS];
    for (int c = 0; c < 3; c++) {
        reset();
        au_init(&u, NEW, NULL);
        adapter(LINK_PORT_A, OLD);
        if (c == 0) A[0].proto = 5;
        if (c == 1) A[0].slot = 3;
        if (c == 2) A[0].begin_answer = LINK_E_UNKNOWN;
        watch_for(&u, 15000, 0);
        if (c < 2) {
            CHECK_STR(state(&u, 0), AU_ERR_SWD);
            CHECK(au_begin(&u, s_now, ports) == 0);
        } else {
            CHECK(au_begin(&u, s_now, ports) == 1);
            CHECK_STR(au_run(&u, &env, ports, 1, false), AU_ERR_SWD);
            CHECK_STR(state(&u, 0), AU_ERR_SWD);
            // its HELLO looks like one that could: the answer is remembered, not asked again every pass
            watch_for(&u, 3600000, 0);
            CHECK_STR(state(&u, 0), AU_ERR_SWD);
            CHECK(au_begin(&u, s_now, ports) == 0 && A[0].begins == 1);
        }
        CHECK_STR(au_job(&u, &env, -1), AU_ERR_SWD);
        CHECK(A[0].boots == 0);
    }
    // a pre-version adapter (proto 5, "romserve Nov 28 2026 ..."): unknown version, needs SWD install
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, "");
    A[0].proto = 5;
    watch_for(&u, 15000, 0);
    CHECK_STR(state(&u, 0), AU_ERR_SWD);
    // one of the board's version, though unpartitioned: current (nothing to do)
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, NEW);
    A[0].slot = 3;
    watch_for(&u, 15000, 0);
    CHECK_STR(state(&u, 0), "current");
}

// After FW_BOOT, at most AU_BOOT_WAIT_MS for the new firmware, kept: each way it can go wrong fails for good.
static void test_restart_outcomes(void) {
    struct { boot_mode_t mode; const char *why; } c[] = {
        {BOOT_DEAD, AU_ERR_NO_ANSWER}, {BOOT_NO_BUY, AU_ERR_NOT_KEPT}, {BOOT_REVERT, AU_ERR_REVERTED},
        {BOOT_STAY, AU_ERR_NO_GO},
    };
    for (size_t i = 0; i < sizeof c / sizeof c[0]; i++) {
        reset();
        au_t u;
        au_init(&u, NEW, NULL);
        adapter(LINK_PORT_A, OLD);
        A[0].mode = c[i].mode;
        watch_for(&u, 15000, 0);
        int ports[LINK_PORTS];
        CHECK(au_begin(&u, s_now, ports) == 1);
        uint32_t t0 = s_now;
        CHECK_STR(au_run(&u, &env, ports, 1, false), c[i].why);
        uint32_t took = s_now - t0;
        if (c[i].mode == BOOT_REVERT) CHECK(took < 5000);   // seen at the first answer
        else CHECK(took >= AU_BOOT_WAIT_MS && took < AU_BOOT_WAIT_MS + 5000);
        char want[ROM_FW_STATE_MAX];
        snprintf(want, sizeof want, "failed: %s", c[i].why);
        CHECK_STR(state(&u, 0), want);
        CHECK(u.rec_dirty && !strcmp(u.rec.target, NEW) && !strcmp(u.rec.why[0], c[i].why));
        CHECK(s_lock == 0 && !s_lock_in_sleep);
        // not tried again by itself
        if (c[i].mode == BOOT_REVERT) {
            watch_for(&u, 3600000, 0);
            CHECK(au_begin(&u, s_now, ports) == 0);
            CHECK_STR(state(&u, 0), want);
        }
    }
}

// Failures of the moment back off (60 s, doubling, capped); those that count fail for good after AU_TRIES; a failed
// version stays failed over a reboot (the record) until the board's version changes, the adapter's does, or a job.
static void test_backoff_and_record(void) {
    reset();
    au_t u;
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    A[0].begin_answer = LINK_E_BUSY;   // a ROM upload left open on the adapter
    watch_for(&u, 15000, 0);
    int ports[LINK_PORTS];
    uint32_t waits[6];
    CHECK(au_begin(&u, s_now, ports) == 1);
    for (int k = 0; k < 6; k++) {   // (each wait below ends with au_begin picking it again)
        CHECK_STR(au_run(&u, &env, ports, 1, false), "busy: the adapter is busy, try again");
        CHECK_STR(state(&u, 0), "due");
        uint32_t t = s_now;
        int n = 0;
        while (au_begin(&u, s_now, ports) == 0 && n++ < 10000) { s_now += 1000; look(&u, true); }
        waits[k] = s_now - t;
    }
    CHECK(waits[0] >= AU_RETRY_MS && waits[0] < AU_RETRY_MS + 2000);
    CHECK(waits[1] >= 2 * AU_RETRY_MS && waits[1] < 2 * AU_RETRY_MS + 2000);
    CHECK(waits[5] >= AU_RETRY_MAX_MS && waits[5] < AU_RETRY_MAX_MS + 2000);   // capped
    CHECK(A[0].boots == 0 && !u.rec_dirty);   // never counted: no record
    // the busy ends: it goes
    A[0].begin_answer = LINK_OK;
    CHECK(au_run(&u, &env, ports, 1, false) == NULL);
    CHECK_STR(state(&u, 0), "current");

    // damaged on the way, every time: AU_TRIES in a row, then failed for good
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    A[0].damage = true;
    watch_for(&u, 15000, 0);
    for (int k = 0; k < AU_TRIES; k++) {
        while (au_begin(&u, s_now, ports) == 0) { s_now += 1000; look(&u, true); }
        CHECK_STR(au_run(&u, &env, ports, 1, false), AU_ERR_DAMAGED);
    }
    CHECK_STR(state(&u, 0), "failed: " AU_ERR_DAMAGED);
    CHECK(A[0].begins == AU_TRIES && A[0].boots == 0);
    watch_for(&u, 7200000, 0);
    CHECK(au_begin(&u, s_now, ports) == 0 && A[0].begins == AU_TRIES);
    // the record over a reboot
    CHECK(u.rec_dirty);
    uint8_t page[AU_REC_BYTES];
    au_rec_encode(&u.rec, page);
    au_rec_t r;
    CHECK(au_rec_decode(page, &r) && !strcmp(r.target, NEW) && !strcmp(r.from[0], OLD) && !r.from[1][0]);
    au_t v;
    au_init(&v, NEW, &r);
    watch_for(&v, 15000, 0);
    CHECK_STR(state(&v, 0), "failed: " AU_ERR_DAMAGED);
    CHECK(au_begin(&v, s_now, ports) == 0);
    // a board of another version: tried again
    au_init(&v, "0.2.2", &r);
    watch_for(&v, 15000, 0);
    CHECK_STR(state(&v, 0), "due");
    // the adapter at another version (put in by SWD, say): tried again
    au_init(&v, NEW, &r);
    snprintf(A[0].ver, sizeof A[0].ver, "0.1.9");
    watch_for(&v, 15000, 0);
    CHECK_STR(state(&v, 0), "due");
    // a damaged or erased page reads as none
    page[10] ^= 1;
    CHECK(!au_rec_decode(page, &r));
    memset(page, 0xff, sizeof page);
    CHECK(!au_rec_decode(page, &r));
    // the job tries again, and its success clears the record
    snprintf(A[0].ver, sizeof A[0].ver, "%s", OLD);
    au_rec_decode((au_rec_encode(&u.rec, page), page), &r);
    au_init(&v, NEW, &r);
    watch_for(&v, 15000, 0);
    CHECK_STR(state(&v, 0), "failed: " AU_ERR_DAMAGED);
    A[0].damage = false;
    v.rec_dirty = false;
    CHECK(au_job(&v, &env, -1) == NULL);
    CHECK_STR(state(&v, 0), "current");
    CHECK(v.rec_dirty && !v.rec.from[0][0]);
    // an image the adapter refuses (not TBYB): failed for good at once
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    A[0].not_tbyb = true;
    watch_for(&u, 15000, 0);
    CHECK(au_begin(&u, s_now, ports) == 1);
    CHECK_STR(au_run(&u, &env, ports, 1, false), AU_ERR_REFUSED);
    CHECK_STR(state(&u, 0), "failed: " AU_ERR_REFUSED);
}

// A pair: B, then A; B failing leaves A as it was (due), not half-done.
static void test_pair_order(void) {
    reset();
    au_t u;
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    adapter(LINK_PORT_B, OLD);
    A[1].mode = BOOT_REVERT;
    watch_for(&u, 15000, 0);
    int ports[LINK_PORTS];
    CHECK(au_begin(&u, s_now, ports) == 2);
    CHECK_STR(au_run(&u, &env, ports, 2, false), AU_ERR_REVERTED);
    CHECK_STR(s_seq, "BBEBRB");
    CHECK(A[0].begins == 0);
    CHECK_STR(state(&u, 1), "failed: " AU_ERR_REVERTED);
    CHECK_STR(state(&u, 0), "due");
    // B failed for good; A goes by itself at the next pass
    CHECK(au_begin(&u, s_now, ports) == 1 && ports[0] == LINK_PORT_A);
    CHECK(au_run(&u, &env, ports, 1, false) == NULL);
    CHECK_STR(state(&u, 0), "current");
}

// The status's adapterFwState, parallel to adapters (rom_report_json).
static void test_status_arrays(void) {
    static rom_board_t b;
    static char out[4096];
    memset(&b, 0, sizeof b);
    b.port[0].powered = true;
    b.port[0].hello_st = LINK_OK;
    b.port[0].list_st = LINK_OK;
    b.port[0].hello.proto = 6;
    snprintf(b.port[0].hello.fw, sizeof b.port[0].hello.fw, "romserve %s x", OLD);
    snprintf(b.fw_state[0], sizeof b.fw_state[0], "updating 40%%");
    CHECK(rom_report_json(out, sizeof out, &b, 0, NULL) > 0);
    CHECK(strstr(out, "\"adapters\":[\"ok\"],\"adapterFw\":[\"" OLD "\"],\"adapterFwState\":[\"updating 40%\"],") != NULL);
    b.fw_state[0][0] = 0;
    CHECK(rom_report_json(out, sizeof out, &b, 0, NULL) > 0);
    CHECK(strstr(out, "adapterFwState") == NULL);
    // a pair: one with nothing to say is null
    b.port[0].hello.role = 1;
    b.port[1] = b.port[0];
    b.port[1].hello.role = 2;
    snprintf(b.fw_state[1], sizeof b.fw_state[1], "failed: %s", AU_ERR_REVERTED);
    CHECK(rom_report_json(out, sizeof out, &b, 0, NULL) > 0);
    CHECK(strstr(out, "\"adapterFwState\":[null,\"failed: the new firmware did not start\"]") != NULL);
}

int main(void) {
    test_off_vs_running();
    test_upload_sequence();
    test_amiga_on_mid_upload();
    test_job();
    test_old_adapter();
    test_restart_outcomes();
    test_backoff_and_record();
    test_pair_order();
    test_status_arrays();
    for (int p = 0; p < LINK_PORTS; p++) free(A[p].got);
    if (failures) { printf("test_adapter_update: %d FAILED\n", failures); return 1; }
    printf("test_adapter_update: all passed\n");
    return 0;
}
