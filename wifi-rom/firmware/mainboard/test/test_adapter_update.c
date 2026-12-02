// Host tests for adapter_update.c (the main board keeping the adapters' own firmware at its version) against a fake
// adapter that takes FW_BEGIN/DATA/END/BOOT/INFO as firmware/adapter/src/link.c does (proto 7: FW_END stages the
// image), and restarts as its fw_slot.c does (a power-on takes a staged image; a trial buys at its first HELLO).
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

// What the new image does once started (FW_BOOT, or a power-on taking it)
typedef enum { BOOT_GOOD, BOOT_REVERT, BOOT_DEAD, BOOT_NO_BUY, BOOT_STAY } boot_mode_t;

typedef struct {
    bool powered;
    char ver[40];
    uint8_t proto, slot, phase;
    bool trial, ready, open;
    // the idle slot's marker (flash: survives power cycles): staged, taken, its image's size and sha
    bool mark, taken;
    uint32_t mark_size;
    uint8_t mark_sha[32];
    uint32_t reads;
    link_status_t begin_answer; // FW_BEGIN answers this instead (BUSY, UNKNOWN, SPACE ...)
    link_status_t info_answer;  // FW_INFO answers this instead (BUSY: the menu up)
    bool damage;                // a byte goes wrong on the way: FW_END's SHA-256 doesn't match
    bool not_tbyb;              // FW_END: not a TBYB image (2)
    bool end_flash;             // FW_END: the image verified, its staged marker didn't program (6)
    bool copy_fail;             // FW_END: the first sector's copy didn't program (6, no image ready)
    boot_mode_t mode;
    int menu_at_frame;          // > 0: the menu comes up at this FW_DATA frame (BUSY from then on)
    bool menu_stays;            // ... and stays up whatever the wait
    uint32_t menu_ms;           // a menu up closes after this long of waiting (0: never by itself)
    uint32_t menu_since;        // when the menu was first met
    uint32_t down_until;        // restarting: no answer before this
    bool rebooted, hello_since_boot;
    uint8_t sha[32];
    uint8_t *got;
    uint32_t size, pos;
    // what came
    int begins, datas, ends, boots, infos, hellos;
    bool data_in_order;
} fake_t;

static fake_t A[LINK_PORTS];
static uint32_t s_now;
static int s_lock;
static char s_seq[256];   // the frames in order: "B<port>" begin, "E" end, "R" restart (boot), "I" info
static int s_progress[LINK_PORTS][16], s_nprog[LINK_PORTS];
static bool s_lock_in_sleep;

static void seq(char c, int port) {
    size_t n = strlen(s_seq);
    if (n + 2 < sizeof s_seq) { s_seq[n] = c; s_seq[n + 1] = (char)('A' + port); s_seq[n + 2] = 0; }
}

static bool staged_ok(const fake_t *f) { return f->mark; }   // (the image there whole: the marker says so)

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
        if (f->proto >= LINK_PROTO_STAGE) {
            h->fw_staged = staged_ok(f) && !f->taken;
            h->fw_reverted = staged_ok(f) && f->taken;
        }
    }
}

static int s_exch;   // exchanges (HELLOs, frames): a step's are counted by the step tests
// The link without waiting (au_env_t: LINK_E_PENDING): every exchange answers "not in yet" s_pend_each times before its
// answer (the run's next step makes the same call again); s_pendings counts them.
static int s_pend_each, s_pend_cnt, s_pendings;
static bool pend(void) {
    if (s_pend_cnt < s_pend_each) { s_pend_cnt++; s_pendings++; return true; }
    s_pend_cnt = 0;
    return false;
}
static link_status_t e_hello(void *ctx, int p, link_hello_t *h) {
    if (ctx && pend()) return LINK_E_PENDING;   // (the test's own look passes no ctx: never)
    fake_t *f = &A[p];
    s_exch++;
    s_now += 1;
    if (!f->powered) return LINK_E_UNPOWERED;
    if (f->rebooted && (int32_t)(s_now - f->down_until) < 0) return LINK_E_TIMEOUT;
    if (f->rebooted && f->mode == BOOT_DEAD) return LINK_E_TIMEOUT;
    f->hellos++;
    // the adapter buys at its first HELLO after the restart (fw_slot_poll, from its main loop: by the next one)
    if (f->trial && f->mode == BOOT_GOOD) {
        if (f->hello_since_boot) { f->trial = false; f->mark = false; }   // bought: the old slot (and its marker) goes
        f->hello_since_boot = true;
    }
    hello_of(p, h);
    if (f->trial && f->mode == BOOT_GOOD) h->fw_trial = true;
    return LINK_OK;
}

// The new image started (FW_BOOT's reboot, or the power-on's), the marker taken first.
static void start_new(int p) {
    fake_t *f = &A[p];
    f->taken = true;
    f->rebooted = true;
    f->down_until = s_now + 300;
    f->hello_since_boot = false;
    f->ready = false;
    switch (f->mode) {
    case BOOT_GOOD: case BOOT_NO_BUY:
        snprintf(f->ver, sizeof f->ver, "%s", NEW);
        f->trial = true;
        f->slot ^= 1;
        f->mark = false;   // (the marker is the other slot's now: the old one's, nothing staged there)
        break;
    case BOOT_REVERT: break;   // back on the old slot: its marker taken, the image there still (reverted)
    case BOOT_DEAD: break;
    case BOOT_STAY: f->rebooted = false; f->taken = false; f->ready = true; break;   // never goes
    }
}

// The Amiga switched off and on: the adapter powers up; a staged image is taken before it serves.
static void power_cycle(int p) {
    fake_t *f = &A[p];
    f->ready = f->open = false;
    f->rebooted = false;
    if (f->trial) { f->trial = false; f->slot ^= 1; snprintf(f->ver, sizeof f->ver, "%s", OLD); }   // never bought: reverted
    if (f->proto >= LINK_PROTO_STAGE && staged_ok(f) && !f->taken) start_new(p);
}

static int s_busy_n[0x20];   // BUSY answers (the banner or the menu up), per command
static int s_session_busy;   // > 0: a romnet session holds the adapter for this many more calls (LINK_E_BUSY_LOCAL)
// One try (au_env_t.call): never waits. The banner or the menu up: every FW_* answers LINK_E_BUSY_MENU at once; one
// that closes does so menu_ms after it was first met (the fake's clock: the run's own waits move it).
static link_status_t e_call(void *ctx, int p, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got) {
    if (pend()) return LINK_E_PENDING;
    fake_t *f = &A[p];
    s_exch++;
    if (f->menu_at_frame && f->datas + 1 == f->menu_at_frame && req[0] == 0x14) { f->phase = 6; f->menu_at_frame = 0; }
    if (s_session_busy > 0) { s_session_busy--; s_now += 1; return LINK_E_BUSY_LOCAL; }
    if (f->phase && f->proto >= LINK_PROTO_FW && f->slot != 3) {
        if (!f->menu_since) f->menu_since = s_now;
        if (f->menu_stays || !f->menu_ms || s_now - f->menu_since < f->menu_ms) {
            if (req[0] < 0x20) s_busy_n[req[0]]++;
            return LINK_E_BUSY_MENU;
        }
        f->phase = 0;
        f->menu_since = 0;
    }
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
        if (f->begin_answer) return f->begin_answer;
        f->size = req[1] | req[2] << 8 | req[3] << 16 | (uint32_t)req[4] << 24;
        memcpy(f->sha, req + 5, 32);
        free(f->got);
        f->got = calloc(1, f->size);
        f->pos = 0;
        f->open = true;
        f->ready = f->mark = f->taken = false;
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
        if (f->copy_fail) return LINK_E_FLASH;
        f->ready = true;
        if (f->end_flash) return LINK_E_FLASH;
        if (f->proto >= LINK_PROTO_STAGE) {
            f->mark = true;
            f->taken = false;
            f->mark_size = f->size;
            memcpy(f->mark_sha, f->sha, 32);
        }
        return LINK_OK;
    }
    case 0x16:
        seq('R', p);
        f->boots++;
        if (!fw) return LINK_E_UNKNOWN;
        if (!f->ready && !(staged_ok(f) && !f->taken)) return LINK_E_ORDER;
        start_new(p);
        return LINK_OK;
    case 0x17: {
        seq('I', p);
        f->infos++;
        if (!fw || f->proto < LINK_PROTO_STAGE) return LINK_E_UNKNOWN;
        if (f->info_answer) return f->info_answer;
        CHECK(max >= 37);
        memset(out, 0, 37);
        if (staged_ok(f)) {
            out[0] = f->taken ? 2 : 1;
            out[1] = (uint8_t)f->mark_size; out[2] = (uint8_t)(f->mark_size >> 8);
            out[3] = (uint8_t)(f->mark_size >> 16); out[4] = (uint8_t)(f->mark_size >> 24);
            memcpy(out + 5, f->mark_sha, 32);
        }
        *got = 37;
        return LINK_OK;
    }
    }
    return LINK_E_UNKNOWN;
}

static int s_lock_refuse, s_lock_refused;   // the other core holds the link: the next this-many locks refused
static bool e_lock(void *ctx) {
    if (s_lock_refuse > 0) { s_lock_refuse--; s_lock_refused++; return false; }
    s_lock++;
    return true;
}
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
    memset(s_busy_n, 0, sizeof s_busy_n);
    s_session_busy = 0;
    s_pend_each = s_pend_cnt = s_pendings = 0;
    s_lock_refuse = s_lock_refused = 0;
    for (size_t i = 0; i < sizeof s_img; i++) s_img[i] = (uint8_t)(i * 7 + 3);
    sha256_t s;
    sha256_init(&s);
    sha256_update(&s, s_img, sizeof s_img);
    sha256_final(&s, s_sha);
    env = (au_env_t){e_hello, e_call, e_lock, e_unlock, e_sleep, e_now, e_progress, NULL, &env, s_img,
                     sizeof s_img, s_sha};
}

// Another image (another board version's): its bytes and sha256.
static void new_image(void) {
    s_img[100] ^= 0x5a;
    sha256_t s;
    sha256_init(&s);
    sha256_update(&s, s_img, sizeof s_img);
    sha256_final(&s, s_sha);
}

// An adapter of proto 7 on port p, partitioned (slot A running), at version ver.
static void adapter(int p, const char *ver) {
    fake_t *f = &A[p];
    f->powered = true;
    f->proto = LINK_PROTO_STAGE;
    f->slot = 0;
    snprintf(f->ver, sizeof f->ver, "%s", ver);
    f->reads = 1000000;
}

// The watch's look, handed to au_observe.
static void look(au_t *u) {
    static rom_board_t b;
    memset(&b, 0, sizeof b);
    for (int p = 0; p < LINK_PORTS; p++) {
        rom_port_t *q = &b.port[p];
        q->powered = A[p].powered;
        if (!q->powered) continue;
        q->hello_st = e_hello(NULL, p, &q->hello);
        q->fresh = q->hello_st == LINK_OK;
    }
    au_observe(u, &b, s_now);
}

static const char *state(const au_t *u, int p) {
    static char s[LINK_PORTS][ROM_FW_STATE_MAX];
    au_state_text(u, p, s[p], sizeof s[p]);
    return s[p];
}

// One pass of the poll loop's adapter step: a look, then what au_begin picks, staged.
static const char *pass(au_t *u, int *n) {
    look(u);
    int ports[LINK_PORTS];
    int k = au_begin(u, s_now, ports);
    if (n) *n = k;
    return k ? au_run(u, &env, ports, k, false) : NULL;
}

// ---------------------------------------------------------------------------------------------------------------

// A: staged at once, whether the Amiga runs or not (no FW_BOOT, nothing restarted); the frames in order under the
// lock; progress on the way; "staged <version>"; nothing more while staged. B: the next power-on takes it, the HELLO
// keeps it: current.
static void test_stage_then_power_on(void) {
    reset();
    au_t u;
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    A[0].reads = 5;   // the Amiga running (its reads say nothing here any more)
    look(&u);
    CHECK_STR(state(&u, 0), "due");
    int n;
    CHECK(pass(&u, &n) == NULL && n == 1);
    CHECK_STR(s_seq, "BAEA");
    CHECK(A[0].boots == 0 && A[0].mark && !A[0].rebooted);   // staged, not restarted
    CHECK(A[0].size == sizeof s_img && !memcmp(A[0].sha, s_sha, 32));
    CHECK(A[0].data_in_order && A[0].datas == (int)((sizeof s_img + 1023) / 1024));
    CHECK(!memcmp(A[0].got, s_img, sizeof s_img));
    CHECK(s_lock == 0);
    CHECK(s_nprog[0] >= 10 && s_progress[0][0] == 0 && s_progress[0][s_nprog[0] - 1] == 100);
    CHECK_STR(state(&u, 0), "staged " NEW);
    // staged: the looks keep it so, and nothing more goes out
    for (int i = 0; i < 20; i++) { CHECK(pass(&u, &n) == NULL && n == 0); s_now += 5000; }
    CHECK_STR(state(&u, 0), "staged " NEW);
    CHECK(A[0].begins == 1 && A[0].infos == 0);
    // the Amiga switched off and on: the adapter takes it before it serves; the board's HELLO (the watch) keeps it
    power_cycle(0);
    au_t v;   // (this board powered off and on too: it starts over)
    au_init(&v, NEW, NULL);
    s_now += 400;
    look(&v);
    look(&v);
    CHECK(!A[0].trial && !strcmp(A[0].ver, NEW));
    CHECK_STR(state(&v, 0), "current");
    CHECK(pass(&v, &n) == NULL && n == 0);
}

// This board rebooted (an update of its own, say) with the adapter still staged: FW_INFO says it is this image, so
// nothing is uploaded again; another image staged (an older board version's) is replaced.
static void test_staged_found_after_reboot(void) {
    reset();
    au_t u;
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    CHECK(pass(&u, NULL) == NULL && A[0].begins == 1);
    au_init(&u, NEW, NULL);   // the reboot: the states gone
    s_seq[0] = 0;
    CHECK(pass(&u, NULL) == NULL);
    CHECK_STR(s_seq, "IA");
    CHECK(A[0].begins == 1);
    CHECK_STR(state(&u, 0), "staged " NEW);
    // another image staged there
    A[0].mark_sha[0] ^= 1;
    au_init(&u, NEW, NULL);
    s_seq[0] = 0;
    CHECK(pass(&u, NULL) == NULL);
    CHECK_STR(s_seq, "IABAEA");
    CHECK(!memcmp(A[0].mark_sha, s_sha, 32));
    CHECK_STR(state(&u, 0), "staged " NEW);
    // FW_INFO busy (the menu up): tried again later, nothing uploaded meanwhile
    au_init(&u, NEW, NULL);
    A[0].info_answer = LINK_E_BUSY_MENU;
    int begins = A[0].begins;
    CHECK_STR(pass(&u, NULL), "busy: the Amiga is in the boot menu or ROM switch");
    CHECK_STR(state(&u, 0), "due");
    CHECK(A[0].begins == begins && pass(&u, NULL) == NULL && A[0].infos == 3);   // (the retry's wait)
    A[0].info_answer = LINK_OK;
    s_now += AU_RETRY_MS;
    CHECK(pass(&u, NULL) == NULL && A[0].begins == begins);
    CHECK_STR(state(&u, 0), "staged " NEW);
}

// The image taken at a power-on never kept itself (the boot ROM came back to the old firmware): failed for good, not
// staged again (no loop); seen by the board that staged it, and by one that boots afterwards (FW_INFO: reverted, ours).
static void test_reverted_not_restaged(void) {
    for (int c = 0; c < 2; c++) {
        reset();
        au_t u;
        au_init(&u, NEW, NULL);
        adapter(LINK_PORT_A, OLD);
        A[0].mode = BOOT_REVERT;
        CHECK(pass(&u, NULL) == NULL);
        power_cycle(0);   // taken; it reverts
        if (c) au_init(&u, NEW, NULL);   // (c 1: a board that boots with it)
        s_now += 400;
        const char *w = pass(&u, NULL);
        if (c) CHECK(w && !strcmp(w, AU_ERR_REVERTED));
        else CHECK(w == NULL);
        look(&u);
        CHECK_STR(state(&u, 0), "failed: " AU_ERR_REVERTED);
        CHECK(u.rec_dirty && !strcmp(u.rec.from[0], OLD));
        int begins = A[0].begins;
        for (int i = 0; i < 50; i++) { pass(&u, NULL); s_now += 60000; }
        CHECK(A[0].begins == begins);
        CHECK_STR(state(&u, 0), "failed: " AU_ERR_REVERTED);
        // the record over a reboot: still failed, nothing asked
        uint8_t page[AU_REC_BYTES];
        au_rec_encode(&u.rec, page);
        au_rec_t r;
        CHECK(au_rec_decode(page, &r));
        au_t v;
        au_init(&v, NEW, &r);
        int infos = A[0].infos;
        look(&v);
        CHECK_STR(state(&v, 0), "failed: " AU_ERR_REVERTED);
        CHECK(pass(&v, NULL) == NULL && A[0].begins == begins && A[0].infos == infos);
        // a board of another version stages its own image (FW_BEGIN clears the old marker)
        new_image();
        au_init(&v, "0.2.2", &r);
        CHECK(pass(&v, NULL) == NULL && A[0].begins == begins + 1);
    }
}

// C: the job: staged if need be, then FW_BOOT at once and the wait for the new firmware's HELLO (it keeps itself), under
// a running Amiga too; a pair B then A; one current is left alone; an image staged already isn't sent again.
static void test_job(void) {
    reset();
    au_t u;
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    adapter(LINK_PORT_B, OLD);
    uint32_t t0 = s_now;
    CHECK(au_job(&u, &env, -1) == NULL);
    CHECK_STR(s_seq, "BBEBRBBAEARA");
    CHECK_STR(state(&u, 0), "current");
    CHECK_STR(state(&u, 1), "current");
    CHECK(!strcmp(A[0].ver, NEW) && !A[0].trial && !strcmp(A[1].ver, NEW) && !A[1].trial);
    CHECK(s_now - t0 < 10000 && s_lock == 0 && !s_lock_in_sleep);
    s_seq[0] = 0;
    CHECK(au_job(&u, &env, -1) == NULL);   // both current: nothing sent
    CHECK_STR(s_seq, "");
    // staged by the board already: the job only restarts it (FW_BOOT takes a staging from an earlier boot too)
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    CHECK(pass(&u, NULL) == NULL);
    A[0].ready = false;   // (the adapter reset meanwhile, not a power-on: still staged)
    s_seq[0] = 0;
    CHECK(au_job(&u, &env, LINK_PORT_A) == NULL);
    CHECK_STR(s_seq, "IARA");
    CHECK_STR(state(&u, 0), "current");
    // a proto-6 adapter (no staging): never staged by itself (due), the job updates it
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    A[0].proto = LINK_PROTO_FW;
    for (int i = 0; i < 5; i++) { CHECK(pass(&u, NULL) == NULL); s_now += 60000; }
    CHECK(A[0].begins == 0);
    CHECK_STR(state(&u, 0), "due");
    CHECK(au_job(&u, &env, -1) == NULL);
    CHECK_STR(s_seq, "BAEARA");
    CHECK_STR(state(&u, 0), "current");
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

// An adapter without the FW commands: before proto 6, or booted unpartitioned (slot 3), or one that answers FW_BEGIN
// "unknown command": "needs SWD install", never tried again by itself (no retry storm), the job says so.
static void test_old_adapter(void) {
    au_t u;
    for (int c = 0; c < 3; c++) {
        reset();
        au_init(&u, NEW, NULL);
        adapter(LINK_PORT_A, OLD);
        if (c == 0) A[0].proto = 5;
        if (c == 1) A[0].slot = 3;
        if (c == 2) A[0].begin_answer = LINK_E_UNKNOWN;
        const char *why = pass(&u, NULL);
        CHECK(c == 2 ? why && !strcmp(why, AU_ERR_SWD) : why == NULL);
        CHECK_STR(state(&u, 0), AU_ERR_SWD);
        for (int i = 0; i < 60; i++) { pass(&u, NULL); s_now += 60000; }
        CHECK_STR(state(&u, 0), AU_ERR_SWD);
        CHECK(A[0].begins == (c == 2 ? 1 : 0));
        CHECK_STR(au_job(&u, &env, -1), AU_ERR_SWD);
        CHECK(A[0].boots == 0);
    }
    // one of the board's version, though unpartitioned: current (nothing to do)
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, NEW);
    A[0].slot = 3;
    look(&u);
    CHECK_STR(state(&u, 0), "current");
}

// The job's restart: at most AU_BOOT_WAIT_MS for the new firmware, kept; each way it can go wrong fails for good.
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
        uint32_t t0 = s_now;
        CHECK_STR(au_job(&u, &env, -1), c[i].why);
        uint32_t took = s_now - t0;
        if (c[i].mode == BOOT_REVERT) CHECK(took < 5000);   // seen at the first answer
        else CHECK(took >= AU_BOOT_WAIT_MS && took < AU_BOOT_WAIT_MS + 5000);
        char want[ROM_FW_STATE_MAX];
        snprintf(want, sizeof want, "failed: %s", c[i].why);
        CHECK_STR(state(&u, 0), want);
        CHECK(u.rec_dirty && !strcmp(u.rec.target, NEW) && !strcmp(u.rec.why[0], c[i].why));
        CHECK(s_lock == 0 && !s_lock_in_sleep);
        if (c[i].mode == BOOT_REVERT) {   // not staged again by itself
            int begins = A[0].begins;
            for (int k = 0; k < 30; k++) { pass(&u, NULL); s_now += 60000; }
            CHECK(A[0].begins == begins);
            CHECK_STR(state(&u, 0), want);
        }
    }
}

// Failures of the moment back off (60 s, doubling, capped) with no limit; those that count fail for good after AU_TRIES;
// a failed version stays failed over a reboot (the record) until the board's version changes, the adapter's does, or a
// job asks.
static void test_backoff_and_record(void) {
    reset();
    au_t u;
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    A[0].begin_answer = LINK_E_BUSY;   // the adapter's own trial, say
    uint32_t waits[6];
    CHECK_STR(pass(&u, NULL), "busy: the adapter is busy, try again");
    for (int k = 0; k < 6; k++) {
        CHECK_STR(state(&u, 0), "due");
        uint32_t t = s_now;
        int n = 0, c = 0;
        while (n == 0 && c++ < 10000) { s_now += 1000; pass(&u, &n); }
        waits[k] = s_now - t;
    }
    CHECK(waits[0] >= AU_RETRY_MS && waits[0] < AU_RETRY_MS + 2000);
    CHECK(waits[1] >= 2 * AU_RETRY_MS && waits[1] < 2 * AU_RETRY_MS + 2000);
    CHECK(waits[5] >= AU_RETRY_MAX_MS && waits[5] < AU_RETRY_MAX_MS + 2000);   // capped
    CHECK(!u.rec_dirty);   // never counted: no record
    A[0].begin_answer = LINK_OK;
    s_now += AU_RETRY_MAX_MS;
    CHECK(pass(&u, NULL) == NULL);
    CHECK_STR(state(&u, 0), "staged " NEW);

    // damaged on the way, every time: AU_TRIES in a row, then failed for good
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    A[0].damage = true;
    for (int k = 0; k < AU_TRIES; k++) {
        int n = 0;
        const char *why = NULL;
        while (n == 0) { s_now += 1000; why = pass(&u, &n); }
        CHECK_STR(why, AU_ERR_DAMAGED);
    }
    CHECK_STR(state(&u, 0), "failed: " AU_ERR_DAMAGED);
    for (int k = 0; k < 100; k++) { pass(&u, NULL); s_now += 60000; }
    CHECK(A[0].begins == AU_TRIES);
    // the record over a reboot
    CHECK(u.rec_dirty);
    uint8_t page[AU_REC_BYTES];
    au_rec_encode(&u.rec, page);
    au_rec_t r;
    CHECK(au_rec_decode(page, &r) && !strcmp(r.target, NEW) && !strcmp(r.from[0], OLD) && !r.from[1][0]);
    au_t v;
    au_init(&v, NEW, &r);
    look(&v);
    CHECK_STR(state(&v, 0), "failed: " AU_ERR_DAMAGED);
    // a board of another version: tried again
    au_init(&v, "0.2.2", &r);
    look(&v);
    CHECK_STR(state(&v, 0), "due");
    // the adapter at another version (put in by SWD, say): tried again
    au_init(&v, NEW, &r);
    snprintf(A[0].ver, sizeof A[0].ver, "0.1.9");
    look(&v);
    CHECK_STR(state(&v, 0), "due");
    // a damaged or erased page reads as none
    page[10] ^= 1;
    CHECK(!au_rec_decode(page, &r));
    memset(page, 0xff, sizeof page);
    CHECK(!au_rec_decode(page, &r));
    // a torn page -- the combined board's core0 lockout caught core1 mid-memcpy (rom_combo.c env_rec_write), then power
    // went before the rewrite: the head of the new record over the tail of the old, at every split. The magic and the
    // CRC-32 reject it (it reads as none: the update is tried again) unless the splice equals one of the two whole.
    {
        uint8_t was[AU_REC_BYTES], now[AU_REC_BYTES], torn[AU_REC_BYTES];
        au_rec_t cleared;
        memset(&cleared, 0, sizeof cleared);
        snprintf(cleared.target, sizeof cleared.target, "%s", NEW);
        au_rec_encode(&cleared, was);
        au_rec_encode(&u.rec, now);
        int rejected = 0;
        for (int k = 1; k < AU_REC_BYTES; k++) {
            memcpy(torn, now, (size_t)k);
            memcpy(torn + k, was + k, (size_t)(AU_REC_BYTES - k));
            if (!memcmp(torn, was, sizeof torn) || !memcmp(torn, now, sizeof torn)) continue;
            CHECK(!au_rec_decode(torn, &r));
            rejected++;
        }
        CHECK(rejected > 0);
    }
    // the job tries again, and its success clears the record
    snprintf(A[0].ver, sizeof A[0].ver, "%s", OLD);
    au_rec_encode(&u.rec, page);
    CHECK(au_rec_decode(page, &r));
    au_init(&v, NEW, &r);
    look(&v);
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
    CHECK_STR(pass(&u, NULL), AU_ERR_REFUSED);
    CHECK_STR(state(&u, 0), "failed: " AU_ERR_REFUSED);
}

// A pair: staged B then A; at the power-on both take theirs.
static void test_pair_order(void) {
    reset();
    au_t u;
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    adapter(LINK_PORT_B, OLD);
    int n;
    CHECK(pass(&u, &n) == NULL && n == 2);
    CHECK_STR(s_seq, "BBEBBAEA");
    CHECK_STR(state(&u, 1), "staged " NEW);
    CHECK_STR(state(&u, 0), "staged " NEW);
    // B failing (refused) leaves A for the next pass
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    adapter(LINK_PORT_B, OLD);
    A[1].not_tbyb = true;
    CHECK_STR(pass(&u, &n), AU_ERR_REFUSED);
    CHECK(n == 2 && A[0].begins == 0);
    CHECK_STR(state(&u, 0), "due");
    CHECK(pass(&u, &n) == NULL && n == 1);
    CHECK_STR(state(&u, 0), "staged " NEW);
}

// The status's adapterFwState, parallel to adapters (rom_report_json).
static void test_status_arrays(void) {
    static rom_board_t b;
    static char out[4096];
    memset(&b, 0, sizeof b);
    b.port[0].powered = true;
    b.port[0].hello_st = LINK_OK;
    b.port[0].list_st = LINK_OK;
    b.port[0].hello.proto = 7;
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
    snprintf(b.fw_state[1], sizeof b.fw_state[1], "staged %s", NEW);
    CHECK(rom_report_json(out, sizeof out, &b, 0, NULL) > 0);
    CHECK(strstr(out, "\"adapterFwState\":[null,\"staged " NEW "\"]") != NULL);
}

// Item 2 (review): staging never holds the link while the banner, the check or the menu runs: not started while HELLO
// shows a phase, no BUSY wait at any frame, given up when the menu comes up mid-way (not a failure), started over
// cleanly later. The job waits for the menu at most AU_JOB_BUSY_MS a frame, then fails "busy".
static void test_menu_not_blocked(void) {
    reset();
    au_t u;
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    A[0].phase = 6;   // the boot menu up
    int n;
    for (int i = 0; i < 10; i++) { CHECK(pass(&u, &n) == NULL && n == 0); s_now += 5000; }
    CHECK(A[0].begins == 0 && A[0].infos == 0);
    A[0].phase = 0;
    // the menu comes up at the 40th piece: given up there, the link free, nothing counted
    A[0].menu_at_frame = 40;
    CHECK_STR(pass(&u, &n), "busy: the Amiga is in the boot menu or ROM switch");
    CHECK(n == 1 && A[0].datas == 39 && A[0].ends == 0 && s_lock == 0);
    CHECK(s_busy_n[0x13] == 0 && s_busy_n[0x14] == 1);   // no BUSY wait anywhere: given up at the first
    CHECK_STR(state(&u, 0), "due");
    CHECK(!u.rec_dirty && u.port[0].tries == 0 && u.port[0].backoffs == 0);
    for (int i = 0; i < 10; i++) { CHECK(pass(&u, &n) == NULL && n == 0); s_now += 5000; }   // the menu still up
    A[0].phase = 0;   // closed: started over from FW_BEGIN after the short wait
    CHECK(pass(&u, &n) == NULL && n == 1);
    CHECK(A[0].begins == 2 && A[0].data_in_order && !memcmp(A[0].got, s_img, sizeof s_img));
    CHECK_STR(state(&u, 0), "staged " NEW);
    // the job: a menu that closes within the wait is waited out; one that stays fails it after AU_JOB_BUSY_MS
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    A[0].phase = 6;
    A[0].menu_ms = 3000;
    CHECK(au_job(&u, &env, -1) == NULL);
    CHECK_STR(state(&u, 0), "current");
    CHECK(s_busy_n[0x13] >= 3 && s_busy_n[0x13] <= 4);   // FW_BEGIN tried once a second until the menu closed
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    A[0].phase = 6;
    A[0].menu_stays = true;
    uint32_t t0 = s_now;
    CHECK_STR(au_job(&u, &env, -1), "busy: the Amiga is in the boot menu or ROM switch");
    CHECK(s_now - t0 < AU_JOB_BUSY_MS + 1000 && s_lock == 0 && A[0].boots == 0);
}

// FW_END's 6 (the image verified, only the staged marker didn't program): the job restarts into it all the same; the
// automatic path counts it (nothing staged: it tries again).
static void test_end_marker_failed(void) {
    reset();
    au_t u;
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    A[0].end_flash = true;
    CHECK(au_job(&u, &env, -1) == NULL);
    CHECK_STR(s_seq, "BAEARA");
    CHECK_STR(state(&u, 0), "current");
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    A[0].end_flash = true;
    CHECK_STR(pass(&u, NULL), "adapter error");
    CHECK_STR(state(&u, 0), "due");
    CHECK(u.port[0].tries == 1);
    // the 6 of a first-sector copy that failed (no image ready): the job doesn't FW_BOOT it, it says flash failed
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    A[0].copy_fail = true;
    CHECK_STR(au_job(&u, &env, -1), "adapter error");
    CHECK(A[0].boots == 0);
    CHECK_STR(s_seq, "BAEA");
}

// The job with this image staged already and the menu up: FW_INFO waits for the menu as the frames do (the automatic
// path not at all); one that stays up fails the job "busy" after AU_JOB_BUSY_MS.
static void test_job_info_waits(void) {
    reset();
    au_t u;
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    CHECK(pass(&u, NULL) == NULL);
    CHECK_STR(state(&u, 0), "staged " NEW);
    au_init(&u, NEW, NULL);   // (a board that boots with it staged: FW_INFO is asked)
    A[0].phase = 6;
    A[0].menu_ms = 3000;
    CHECK(au_job(&u, &env, -1) == NULL);
    CHECK(s_busy_n[0x17] >= 3 && s_busy_n[0x17] <= 4 && A[0].begins == 1);   // FW_INFO waited the same way
    CHECK_STR(state(&u, 0), "current");
    // the automatic path asks it with no wait: met the menu, it waits for it to close (AU_MENU_WAIT, not a failure)
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    CHECK(pass(&u, NULL) == NULL);
    au_init(&u, NEW, NULL);
    int n;
    A[0].menu_at_frame = 0;
    look(&u);
    A[0].phase = 6;   // comes up between the look and the run
    int ports[LINK_PORTS];
    n = au_begin(&u, s_now, ports);
    CHECK(n == 1 && au_run(&u, &env, ports, n, false) == AU_MENU_WAIT);
    CHECK(s_busy_n[0x17] == 1 && u.port[0].tries == 0 && u.port[0].backoffs == 0);   // asked once, no wait
    CHECK_STR(state(&u, 0), "due");
}

// The run a step at a time (au_run_step), as rom_host.c steps it from the poll loop: one exchange a step at most; the
// waits are timers (au_run_wait), never sleeps; the lock held from FW_BEGIN to FW_END across the steps, let go at the end
// and at a cancel.
typedef struct { int steps, waits, max_exch, slept; } au_steps_t;
static au_steps_t au_step_all(au_t *u, au_run_t *r, const char **why) {
    au_steps_t t = {0, 0, 0, 0};
    int sleeps0 = s_lock_in_sleep;
    (void)sleeps0;
    for (int guard = 0; guard < 100000; guard++) {
        uint32_t at;
        if (au_run_wait(r, &at) && (int32_t)(at - s_now) > 0) {
            CHECK(!au_run_step(u, &env, r, why));   // not due: nothing done
            t.waits++;
            s_now = at;
            continue;
        }
        int x0 = s_exch;
        bool over = au_run_step(u, &env, r, why);
        t.steps++;
        if (s_exch - x0 > t.max_exch) t.max_exch = s_exch - x0;
        if (over) return t;
    }
    CHECK(0);
    return t;
}

static void test_run_steps(void) {
    // staging, stepped: HELLO, FW_BEGIN, the pieces, FW_END: one exchange a step, the lock held between them
    reset();
    au_t u;
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    look(&u);
    int ports[LINK_PORTS];
    int n = au_begin(&u, s_now, ports);
    CHECK(n == 1);
    static au_run_t r;
    au_run_begin(&r, ports, n, false);
    const char *why = "x";
    // up to the 20th piece: the lock is held, the state says so
    for (int i = 0; i < 22; i++) CHECK(!au_run_step(&u, &env, &r, &why));
    CHECK(s_lock == 1 && A[0].datas == 20 && u.port[0].kind == AU_UPDATING);
    au_steps_t t = au_step_all(&u, &r, &why);
    CHECK(why == NULL && t.max_exch == 1 && t.waits == 0 && s_lock == 0);
    CHECK_STR(state(&u, 0), "staged " NEW);
    CHECK(A[0].data_in_order && !memcmp(A[0].got, s_img, sizeof s_img));
    // the job: FW_BOOT, then the new firmware's HELLO every AU_HELLO_MS -- timers, the lock let go before them
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    CHECK(au_job_begin(&u, &env, &r, -1, &why));
    t = au_step_all(&u, &r, &why);
    CHECK(why == NULL && t.max_exch <= 2 && t.waits >= 1 && s_lock == 0 && !s_lock_in_sleep);
    CHECK_STR(state(&u, 0), "current");
    // the job meets the menu at FW_BEGIN for 3 s: three timers of a second, the lock held through them, then on
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    A[0].phase = 6;
    A[0].menu_ms = 3000;
    CHECK(au_job_begin(&u, &env, &r, -1, &why));
    t = au_step_all(&u, &r, &why);
    CHECK(why == NULL && s_busy_n[0x13] >= 3 && t.waits >= 3 && t.max_exch <= 2);
    CHECK_STR(state(&u, 0), "current");
    // a romnet session mid-upload (LINK_E_BUSY_LOCAL a while): tried again in a moment, nothing counted, nothing lost
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    look(&u);
    n = au_begin(&u, s_now, ports);
    au_run_begin(&r, ports, n, false);
    for (int i = 0; i < 30; i++) CHECK(!au_run_step(&u, &env, &r, &why));
    s_session_busy = 50;
    t = au_step_all(&u, &r, &why);
    CHECK(why == NULL && t.waits >= 50 && u.port[0].tries == 0);
    CHECK_STR(state(&u, 0), "staged " NEW);
    CHECK(A[0].data_in_order && !memcmp(A[0].got, s_img, sizeof s_img));
}

// Given up mid-upload (a re-pairing): the lock let go, the port due again, nothing counted; the next pass stages it whole.
static void test_run_cancel(void) {
    reset();
    au_t u;
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    adapter(LINK_PORT_B, OLD);
    look(&u);
    int ports[LINK_PORTS];
    int n = au_begin(&u, s_now, ports);
    CHECK(n == 2);
    static au_run_t r;
    au_run_begin(&r, ports, n, false);
    const char *why;
    for (int i = 0; i < 40; i++) CHECK(!au_run_step(&u, &env, &r, &why));
    CHECK(s_lock == 1);
    au_run_cancel(&u, &env, &r);
    CHECK(s_lock == 0 && u.port[0].kind == AU_DUE && u.port[1].kind == AU_DUE);
    CHECK(u.port[0].tries == 0 && u.port[1].tries == 0 && !u.port[0].retry && !u.rec_dirty);
    CHECK(au_run_step(&u, &env, &r, &why) && why == NULL);   // over: nothing more
    int k;
    CHECK(pass(&u, &k) == NULL && k == 2);
    CHECK_STR(state(&u, 0), "staged " NEW);
    CHECK_STR(state(&u, 1), "staged " NEW);
    // the job given up while it waits for the new firmware's HELLO: the lock was let go already
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    CHECK(au_job_begin(&u, &env, &r, -1, &why));
    uint32_t at;
    while (!au_run_wait(&r, &at)) CHECK(!au_run_step(&u, &env, &r, &why));
    CHECK(s_lock == 0);
    au_run_cancel(&u, &env, &r);
    CHECK(s_lock == 0);
}

// The link without waiting: every HELLO and frame answers "not in yet" twice first, the lock refused a few times (the
// other core's): the job and the staging end exactly as before, every frame sent once (the adapter takes them in order),
// the 0% said once, FW_END's 6 asked about by a HELLO that is slow too.
static void test_pending(void) {
    reset();
    au_t u;
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    adapter(LINK_PORT_B, OLD);
    s_pend_each = 2;
    s_lock_refuse = 3;
    CHECK(au_job(&u, &env, -1) == NULL);
    CHECK_STR(s_seq, "BBEBRBBAEARA");
    CHECK_STR(state(&u, 0), "current");
    CHECK_STR(state(&u, 1), "current");
    CHECK(s_pendings > 0 && s_lock_refused == 3 && s_lock == 0);
    CHECK(A[0].data_in_order && A[1].data_in_order && A[0].begins == 1 && A[1].begins == 1);
    CHECK(s_nprog[0] >= 2 && s_progress[0][0] == 0 && s_progress[0][1] != 0);   // 0% once, then on
    // the job's look slow, one port off: "amiga off" only when none answers
    reset();
    au_init(&u, NEW, NULL);
    s_pend_each = 3;
    CHECK_STR(au_job(&u, &env, -1), "amiga off");
    // FW_END's 6 with the image there: the HELLO that says so slow as well
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    A[0].end_flash = true;
    s_pend_each = 2;
    CHECK(au_job(&u, &env, -1) == NULL);
    CHECK_STR(s_seq, "BAEARA");
    // the automatic staging the same
    reset();
    au_init(&u, NEW, NULL);
    adapter(LINK_PORT_A, OLD);
    s_pend_each = 1;
    s_lock_refuse = 2;
    CHECK(pass(&u, NULL) == NULL);
    CHECK_STR(state(&u, 0), "staged " NEW);
    CHECK(s_lock == 0 && A[0].data_in_order);
}

int main(void) {
    test_menu_not_blocked();
    test_end_marker_failed();
    test_job_info_waits();
    test_stage_then_power_on();
    test_staged_found_after_reboot();
    test_reverted_not_restaged();
    test_job();
    test_old_adapter();
    test_restart_outcomes();
    test_backoff_and_record();
    test_pair_order();
    test_status_arrays();
    test_run_steps();
    test_run_cancel();
    test_pending();
    for (int p = 0; p < LINK_PORTS; p++) free(A[p].got);
    if (failures) { printf("test_adapter_update: %d FAILED\n", failures); return 1; }
    printf("test_adapter_update: all passed\n");
    return 0;
}
