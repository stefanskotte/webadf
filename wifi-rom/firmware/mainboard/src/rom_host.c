/*
 * The ROM host (rom_host.h): the adapter watch, jobs, the boot menu's fetch and folder pages, the adapters' own
 * firmware, the `rom` status object and Transfer over romnet's share of the poll loop. Moved out of net_main.c as it
 * was (the wifirom main board's behaviour unchanged), so the WiFiFloppy's core1 loop can drive it too.
 *
 * The adapter watch: HELLO + LIST on both ports every ROM_HOST_WATCH_MS, also while a poll is held (from the
 * transport's interrupted() hook, which tls_read asks every millisecond while it waits). A change (a default chosen
 * on the Amiga's menu, an adapter coming or going) ends the hold and is reported at once. A console on the other core
 * uses the link too: adapter_link.c's lock keeps the two apart, and the watch skips a round while the console holds it.
 *
 * A delivered job (romJob) is started at once, one at a time, and stepped (rom_jobs.c "the run"): one bounded step per
 * call, from between the polls (rom_host_between_polls; a step that needs the network, a download's slice, instead of
 * the poll: rom_host_instead_of_poll) and from inside a held poll (rom_host_hold_hook: the steps on the link alone, and
 * the timers of a wait for the boot menu). The polls go on meanwhile without romAck (the server sends no job and isn't
 * woken by one while one runs: rom_report.h ROM_ACK_NONE). Its result goes out in a status report, with the adapters'
 * fresh lists, before the next poll (rom_host_take_result: the caller reports until it is in), which then acks it
 * (romAck). The image an add downloads, or a fetch reads back, sits in the board's image buffer (env->image: PSRAM),
 * lent from the job's start to its end, whichever way it ends (rom_host_cancel too).
 *
 * The boot menu's fetch: when the watch finds an adapter's HELLO naming a want (a ROM: library row chosen on the
 * Amiga's menu: link proto 4, a 16-bit board), the hold ends and, between polls, the ROM is downloaded by crc and size
 * and uploaded as a once image, stepped as a job is (rom_fetch_start); the adapter boots it. One run at a time: a job,
 * a fetch, or an adapter's staging (the poll carries no romAck while one runs). A want once tried isn't tried again while it stands
 * (rom_fetch_due); every step and failure goes to the log.
 * The menu's ROM: folder (link proto 5) the same way: a HELLO naming a page want ends the hold and, before the next
 * poll, the page is asked of the server (GET /api/device/rom/library) and handed over as one LIB_PAGE (rom_page_run);
 * one request at a time, fetches and pages alike. While an adapter shows its boot menu the watch looks every
 * ROM_HOST_WATCH_MENU_MS instead of ROM_HOST_WATCH_MS, so pages follow the scrolling.
 *
 * The adapters' own firmware (adapter_update.h): each watch tells it every adapter's version; an adapter whose version
 * isn't this board's (adapter_fw.h, the image it carries) gets the new image staged in its idle slot over the link, a
 * frame a step (au_run_step), whatever the Amiga does (it keeps serving), and takes it by itself at its next power-on; or at
 * once on the web's fwadapter job ("Update now"). Its state goes out as the `rom` object's adapterFwState, "updating
 * NN%" during an upload. A failure for good is saved (env->rec_write) and not tried again by itself. At boot every
 * adapter is asked HELLO first thing (rom_host_boot_hello): one on trial keeps its new firmware.
 */
#include "rom_host.h"
#include "rom_psram.h"

#include <stdio.h>
#include <string.h>
#include "adapter_fw.h"
#include "pico/rand.h"
#include "pico/time.h"
#include "json_scan.h"
#include "net_setting.h"
#include "rom_jobs.h"
#include "rom_xfer.h"
#include "romnet_router.h"
#include "wf_log.h"

// transport_tls.c's (no header of its own: main.c declares it the same way)
bool tls_release_if_unreusable(void);

// A port whose adapter didn't answer in time (HELLO within LINK_WAIT_QUICK, LIST within LINK_WAIT_LIST) (it may just be
// busy: writing its settings after a default chosen on the Amiga's menu) is asked again at the next watch, its last
// answer standing meanwhile. Only after PORT_MISSES misses in a row is it reported as it is, and asked only every
// PORT_RETRY_MS.
#define PORT_MISSES    3
#define PORT_RETRY_MS  60000

static rom_host_env_t s_env;

static ROM_PSRAM_COMBO("rhboard") rom_board_t s_board;   // (rom_host_init clears it)
static bool s_port_wait[LINK_PORTS];
static uint8_t s_port_miss[LINK_PORTS];   // timeouts in a row
static uint32_t s_port_retry_at[LINK_PORTS];
static uint32_t s_watch_at;
static bool s_scanned;
static uint32_t s_rom_ack;            // the last job finished (0: none since boot)
static uint32_t s_boot_id;            // random per boot, sent as romBoot on every poll (rom_poll_path)
static rc_job_result_t s_job_res;     // its result, reported with every status from then on (settling is idempotent)
static bool s_have_res;
// The `rom` object as last built (worst case ~2440 bytes with adapterFw and adapterFwState, test_report.c), and as
// last sent in a status. PSRAM on the combined board (ROM_PSRAM_COMBO: not zeroed there; rom_host_init empties both).
static ROM_PSRAM_COMBO("romjson") char s_rom_json[ROM_HOST_ROM_JSON_MAX];
static ROM_PSRAM_COMBO("romsent") char s_rom_sent[sizeof s_rom_json];
// ... and as a status takes it: with the diag object added (rom_host_status_json).
static ROM_PSRAM_COMBO("romout") char s_rom_out[ROM_HOST_STATUS_JSON_MAX];

// The adapters' own firmware (adapter_update.h): their states, and the failures that stand (env->rec_*).
static ROM_PSRAM_COMBO("rhau") au_t s_au;   // (au_init, from rom_host_init, clears it)

// The one run at a time (rom_jobs.c's job or fetch, or adapter_update.c's staging / fwadapter job), stepped from the
// poll loop. RUN_LOOK: it is over and the adapters are looked at whole (the status reports them as they are now) before
// its end counts. The image buffer is lent for the run's length (s_img).
typedef enum { RUN_NONE, RUN_JOB, RUN_FETCH, RUN_STAGE, RUN_RESCUE } run_kind_t;
static run_kind_t s_run;
static bool s_run_look;           // the run is over: the look at the adapters is the next step
static bool s_fw_job;             // the job is fwadapter: s_aur is its run
static bool s_result_new;         // a job's result is in s_job_res, not yet taken (rom_host_take_result)
static bool s_owe;                // a status is owed (progress, a fetch's or a staging's end): the next report
static uint8_t *s_img;            // the image buffer lent (NULL none)
// A job waiting for the image buffer (env->image_busy): its own copy (the poll's job buffer is reused), asked again
// every second for ROM_HOST_IMAGE_WAIT_MS at most. Only add, boot and fetch wait, whose args are short (a sha256 or a
// crc, a size, a bus): longer args don't wait (they fail as before).
static bool s_mem_wait;
static uint32_t s_mem_since, s_mem_next;
static struct { int seq; char kind[16]; char args[384]; } s_mem_job;
// A Boot once whose buffer came while it waited (round 2 item 4a): not started until the server has heard so -- a report
// carrying "jobGo":{"seq":N} in place of its "jobWait" (built: s_go_built; accepted: s_go_heard, rom_host_status_heard).
// The server sends a Boot once again to a board that rebooted while it waited (rom/jobs.ts nextRomJob: the job's row
// still marked waiting, which only jobGo takes back), so the board must never restart the Amiga for it before the server
// has heard jobGo: else a reboot between the start and the report would restart the Amiga twice. The buffer is held
// meanwhile (the updater can't take it); never heard within ROM_HOST_IMAGE_WAIT_MS of the buffer coming (s_go_since: the
// go phase's own window, not what was left of the wait for the buffer): given back, the job fails "no memory", never run.
static bool s_mem_go, s_go_built, s_go_heard;
static uint32_t s_go_since;
static bool s_json_go;   // the `rom` object rom_host_status_json returned last carries jobGo
static uint32_t s_img_cap;
static uint32_t s_run_t0;
static link_ref_t s_want;         // the fetch's
static ROM_PSRAM_COMBO("rhaur") au_run_t s_aur;   // the staging's, or the fwadapter job's (au_run_begin clears it)
// A rescue over SWD under way (the rescue job's, or RUN_RESCUE: the automatic blank check's): the port it holds (-1
// none: the watch and the folder's pages leave it alone), and RUN_RESCUE's next step (a ROM call under way: a timer).
static int s_rescue_port = -1;
static int s_rescue_pct;          // its progress (rom_host_rescue_progress): "rescuing NN%" in the port's adapterFwState
static bool s_rescue_wait;
static uint32_t s_rescue_at;

static rom_fetch_gate_t s_fetch_gate;   // the boot menu's fetch: which want was tried last (rom_jobs.h)
static rom_fetch_gate_t s_page_gate;    // the menu's ROM: folder: which page want was tried last

static uint32_t now_ms(void) { return s_env.now_ms(s_env.ctx); }
static void service(void) { if (s_env.service) s_env.service(s_env.ctx); }

// Sleeps ms in 50 ms steps, serving the board (env->service).
static void nap(uint32_t ms) {
    uint32_t end = now_ms() + ms;
    while ((int32_t)(end - now_ms()) > 0) {
        service();
        sleep_ms(50);
    }
}

// Writes the record when it changed (a failure for good, or one cleared): rarely, never in a loop.
static void au_rec_save(void) {
    if (!s_au.rec_dirty) return;
    s_au.rec_dirty = false;
    if (!s_env.rec_write) return;
    static uint8_t page[AU_REC_BYTES];
    au_rec_encode(&s_au.rec, page);
    if (!s_env.rec_write(s_env.ctx, page)) wf_logf(WF_ERR, "adapter fw: record NOT saved");
}

void rom_host_init(const rom_host_env_t *env) {
    s_env = *env;
    memset(&s_board, 0, sizeof s_board);   // (ROM_PSRAM_COMBO: not zeroed on the combined board)
    s_rom_json[0] = 0;
    s_rom_sent[0] = 0;
    s_rom_out[0] = 0;
    s_scanned = false;
    static ROM_PSRAM_COMBO("rhrec") au_rec_t rec;   // (au_rec_decode clears it)
    const uint8_t *stored = s_env.rec_read ? s_env.rec_read(s_env.ctx) : NULL;
    bool have_rec = stored && au_rec_decode(stored, &rec);
    au_init(&s_au, adapter_fw_version, have_rec ? &rec : NULL);
    for (int p = 0; p < LINK_PORTS; p++)
        if (s_au.rec.from[p][0])
            wf_logf(WF_INFO, "adapter fw: %s failed on adapter %c (from %s): %s; not tried again by itself",
                    s_au.rec.target, 'A' + p, s_au.rec.from[p], s_au.rec.why[p]);
}

// The watch: HELLO of both ports, and LIST where the HELLO says the list may have changed (rom_list_needed), or every
// port when forced (after a run), into s_board. A step machine (W): one exchange a step without waiting for its answer
// (adapter_link.h link_x_*: sent, then looked for at the next step), its deadlines (LINK_WAIT_QUICK, LINK_WAIT_LIST)
// checked per step, so the poll's hold hook, rom_host_sleep and the loop take it a step at a time. A round is skipped
// while the console holds the link (an upload on the other core): next round.
typedef struct {
    bool on, force, probe;
    int port;
    bool list;           // the port's LIST next (its HELLO answered)
    link_x_t x;
} watch_t;
static watch_t W;
static ROM_PSRAM_COMBO("rhport") rom_port_t s_wn;   // the port's new answers, taken whole into s_board

static void watch_begin(bool force) {
    if (W.on) { W.force |= force; return; }
    s_watch_at = now_ms();
    W.on = true;
    W.force = force;
    W.port = 0;
    W.list = false;
}

// Set aside (a run or a page needs the link now): the exchange in flight given up (its answer dropped), no look taken.
static void watch_abort(void) {
    link_x_cancel(&W.x);
    W.on = false;
}

// The port done: the new answers into s_board as board_scan took them (a busy moment keeps the last answer).
static void watch_port_done(int p) {
    rom_port_t *q = &s_board.port[p];
    rom_port_t *n = &s_wn;
    bool missed = n->hello_st == LINK_E_TIMEOUT || n->list_st == LINK_E_TIMEOUT;
    s_port_miss[p] = missed ? (uint8_t)(s_port_miss[p] < 255 ? s_port_miss[p] + 1 : 255) : 0;
    bool had = q->powered && q->hello_st == LINK_OK && q->list_st == LINK_OK;
    s_port_wait[p] = s_port_miss[p] >= PORT_MISSES;
    if (s_port_wait[p]) s_port_retry_at[p] = now_ms() + PORT_RETRY_MS;
    if (missed && had && s_port_miss[p] < PORT_MISSES) { q->fresh = false; return; }   // a busy moment: the last answer stands
    n->fresh = n->hello_st == LINK_OK;
    *q = *n;
}

// One step of the watch. True when the look is whole (W off again).
static bool watch_step(void) {
    while (W.on && W.port < LINK_PORTS) {
        const int p = W.port;
        rom_port_t *q = &s_board.port[p];
        link_status_t st;
        if (!W.list) {
            if (!link_x_busy(&W.x)) {   // the port's turn: what needs no exchange first
                if (p == s_rescue_port) { q->fresh = false; W.port++; continue; }   // a rescue holds it: its last look stands
                int pw = link_power_state(p);
                if (pw == 0) {
                    memset(q, 0, sizeof *q);
                    s_port_wait[p] = false;
                    s_port_miss[p] = 0;
                    W.port++;
                    continue;
                }
                if (q->powered && s_port_wait[p] && (int32_t)(now_ms() - s_port_retry_at[p]) < 0) {
                    q->fresh = false;
                    W.port++;
                    continue;
                }
                W.probe = pw < 0;   // no 5 V sense, gone quiet: the HELLO is the probe (a timeout: off)
                memset(&s_wn, 0, sizeof s_wn);
                s_wn.powered = true;
            }
            st = link_x_hello(&W.x, p, &s_wn.hello, W.probe ? LINK_PROBE_MS : LINK_WAIT_QUICK);
            if (st == LINK_E_PENDING) return false;
            if (W.probe && st == LINK_E_TIMEOUT) {   // nothing answered: off, as link_powered would have said
                memset(q, 0, sizeof *q);
                s_port_wait[p] = false;
                s_port_miss[p] = 0;
                W.port++;
                continue;
            }
            s_wn.hello_st = st;
            if (st) {
                s_wn.list_st = st;
            } else if (W.force || rom_list_needed(q, &s_wn.hello)) {
                W.list = true;
                return false;   // the LIST next step
            } else {
                s_wn.list = q->list;   // the same HELLO: the same list
                s_wn.list_st = LINK_OK;
            }
        } else {
            st = link_x_list(&W.x, p, &s_wn.list, W.force ? LINK_WAIT_LONG : LINK_WAIT_LIST);
            if (st == LINK_E_PENDING) return false;
            s_wn.list_st = st;
            W.list = false;
        }
        watch_port_done(p);
        W.port++;
        return W.port >= LINK_PORTS ? (W.on = false, true) : false;   // (one exchange a step)
    }
    W.on = false;
    return true;
}

// Rebuilds the `rom` object from the last look and the adapters' update states. True if it differs from the last one
// sent.
static bool rom_rebuild(void) {
    for (int p = 0; p < LINK_PORTS; p++) {
        if (p == s_rescue_port) snprintf(s_board.fw_state[p], sizeof s_board.fw_state[p], "rescuing %d%%", s_rescue_pct);
        else au_state_text(&s_au, p, s_board.fw_state[p], sizeof s_board.fw_state[p]);
    }
    // romnet's switch (net_setting.h) and whether its router runs: a change is news (the web app's save is answered).
    s_board.net.known = true;
    s_board.net.on = net_setting_on(&s_board.net.port);
    s_board.net.ack = net_setting_ack();
    s_board.net.live = romnet_router_on();
    s_board.job_wait_seq = s_run == RUN_JOB && s_mem_wait && !s_mem_go && s_mem_job.seq > 0 ? (uint32_t)s_mem_job.seq : 0;
    s_board.job_go_seq = s_run == RUN_JOB && s_mem_wait && s_mem_go && s_mem_job.seq > 0 ? (uint32_t)s_mem_job.seq : 0;
    if (rom_report_json(s_rom_json, sizeof s_rom_json, &s_board, s_rom_ack, s_have_res ? &s_job_res : NULL) < 0)
        s_rom_json[0] = 0;
    return strcmp(s_rom_json, s_rom_sent) != 0;
}

// The look is whole: last_bus, the adapter update told each one's version, phase and staged state, the `rom` object
// rebuilt. True if it differs from the last one sent.
static bool s_page_look;   // a page went: no page want is taken from the look before a fresh one (run_page)
static bool watch_done(void) {
    for (int p = 0; p < LINK_PORTS; p++) {
        const rom_port_t *q = &s_board.port[p];
        if (q->powered && q->hello_st == LINK_OK && q->list_st == LINK_OK) s_board.last_bus = rom_board_bus(&s_board);
    }
    s_scanned = true;
    s_page_look = false;
    au_observe(&s_au, &s_board, now_ms());
    au_rec_save();   // an adapter seen current again clears what failed on it
    return rom_rebuild();
}

// The watch when due (or under way): a step of it. True when a look completed in it, *changed as watch_done says.
static bool watch_poll(bool due, bool *changed) {
    *changed = false;
    if (!W.on) {
        if (!due) return false;
        if (!link_lock(0)) { s_watch_at = now_ms(); return false; }   // the console has the link: next round
        link_unlock();
        watch_begin(false);
    }
    if (!watch_step()) return false;
    *changed = watch_done();
    return true;
}

// A whole look now, its steps one after another (boot only: before the radio, and the first status if boot didn't).
static bool watch_sync(bool force) {
    watch_abort();
    watch_begin(force);
    while (!watch_step()) sleep_us(100);
    return watch_done();
}

// The watch's period: quicker while a boot menu that pages its folder is up (the last look's HELLOs).
static uint32_t watch_period_ms(void) {
    for (int p = 0; p < LINK_PORTS; p++) {
        const rom_port_t *q = &s_board.port[p];
        if (q->powered && q->hello_st == LINK_OK && q->hello.proto >= LINK_PROTO_PAGE &&
            q->hello.phase == LINK_PHASE_MENU)
            return ROM_HOST_WATCH_MENU_MS;
    }
    return ROM_HOST_WATCH_MS;
}

// The boot menu's fetch: is one to start now (from the watch's look)?
static bool fetch_due(link_ref_t *want) { return rom_fetch_due(&s_fetch_gate, &s_board, now_ms(), want); }
// The menu's ROM: folder: is a page to ask for now (from the watch's look)?
static bool page_due(rom_page_want_t *want) {
    return !s_page_look && !rom_page_active() && rom_page_due(&s_page_gate, &s_board, now_ms(), want);
}

static bool run_due(rom_need_t *need);
// A job waiting on a timer (BUSY: the boot menu or banner holds the adapter, link_retry.h) with nothing of its own on
// the link: the watch's look goes on meanwhile, a step at a time, so the menu's ROM: folder keeps getting its pages --
// a page sent is cleared by the next look (s_page_look), and without one only the first page went until the job's end
// (review 2026-12-02 item 9). Not while a rescue holds a port; the job's next step sets the look aside (run_step).
static bool run_waiting(void) {
    if (s_run != RUN_JOB || s_rescue_port >= 0 || s_run_look || rom_run_link_busy() || rom_page_active()) return false;
    rom_need_t need;
    return !run_due(&need) && need == ROM_NEED_WAIT;
}
// That look's step, when due. True when a look completed (*changed: the `rom` object differs from the last sent).
static bool run_wait_look(bool *changed) {
    *changed = false;
    if (!run_waiting()) return false;
    return watch_poll(now_ms() - s_watch_at >= watch_period_ms(), changed);
}

/*
 * The poll's interrupted() hook: the watch, when due; the hold ends when the adapters changed. But never once the
 * answer has started to arrive: the server marks a job sent as it answers. Two parts narrow that window:
 *   - once any byte of the answer has been read (rc_answer_started), the caller never asks this hook;
 *   - a change the watch finds doesn't end the poll in the same call: s_hold_end is set and the NEXT call ends it.
 *     The transport asks the hook only while nothing is buffered (tls_read hands over what has arrived first), so
 *     an answer that came in during the watch's own link calls (up to seconds) is read, not dropped.
 * What remains is an answer still on the wire when the hold ends (network latency, not the watch's time). That one
 * isn't lost: every poll carries this boot's id (s_boot_id), and the server sends a restart it marked sent again to
 * the same boot (any other job comes again anyway). The poll loop reports the change after the poll however it
 * ended (rom_host_hold_end).
 */
static bool s_hold_end;
static bool s_page_end;   // the hold ended for a page want only (the poll loop answers it; nothing to report)
static bool s_xfer_end;   // ... or for Transfer's reconnect (rom_xfer: the Amiga's driver runs; nothing to report)
static bool s_run_end;    // ... or for the run's step on the network (the poll loop takes it; nothing to report)

static bool run_step(void);
static bool run_due(rom_need_t *need);
static bool page_step(bool net);

void rom_host_hold_begin(void) {
    s_hold_end = false;
    s_page_end = false;
    s_xfer_end = false;
    s_run_end = false;
}

bool rom_host_hold_hook(void) {
    if (s_hold_end || s_page_end || s_run_end) return true;
    if (rom_xfer_reconnect_due()) { s_xfer_end = true; return true; }   // Transfer may have started: connect now
    if (rom_page_active()) {
        // A page under way: its steps on the link here (its HELLO, its LIB_PAGE: no waiting); its request ends the hold
        // (the poll loop takes it between polls; nothing to report).
        if (rom_page_need() == ROM_NEED_NET) { s_page_end = true; return true; }
        (void)page_step(false);   // (its end owes nothing: the fresh look after it reports a change)
        if (rom_page_active() && rom_page_need() == ROM_NEED_NET) s_page_end = true;
        return false;
    }
    if (s_run != RUN_NONE) {
        // The run: a step on the link (or a timer's) here, one per call; one that needs the network ends the hold
        // (the poll loop takes it); its end, or a status it owes (progress), ends it at the NEXT call (an answer that
        // came meanwhile is read first). The watch waits for the run's end (the run looks for itself).
        rom_need_t need;
        if (!run_due(&need)) {
            // Waiting on a timer: the look goes on (run_waiting); a page the menu wants ends the hold, as below.
            bool changed;
            if (run_wait_look(&changed)) {
                rom_page_want_t pw;
                s_hold_end |= changed;
                s_page_end = page_due(&pw);
            }
            return false;
        }
        if (need == ROM_NEED_NET) { s_run_end = true; return true; }
        if (run_step()) s_hold_end = true;
        if (s_owe) s_hold_end = true;
        if (s_run != RUN_NONE && run_due(&need) && need == ROM_NEED_NET) s_run_end = true;
        return false;
    }
    // The watch when due, a step a call (an exchange without waiting: its answer looked for at the next call).
    bool changed;
    if (!watch_poll(now_ms() - s_watch_at >= watch_period_ms(), &changed)) return false;
    link_ref_t w;
    rom_page_want_t pw;
    s_hold_end = changed;
    s_hold_end |= fetch_due(&w);   // the boot menu waits for a ROM: end the hold, the poll loop fetches it
    s_page_end = page_due(&pw);    // ... or for a page of its folder: the same (no status owed for that)
    return false;
}

// Something waits on an adapter's answer (link_x_*): a loop stepping it moves on rather than spin, and sleeps a little.
static bool link_waiting(void);

// The watch found a change, or the run ended or owes a status: reported next, however the poll ended; and a hold this
// hook ended for anything but a page want, Transfer's reconnect or the run's network step is reported too.
bool rom_host_hold_end(bool interrupted) {
    bool owe = s_hold_end || (interrupted && !s_page_end && !s_xfer_end && !s_run_end) || s_owe;
    s_owe = false;
    return owe;
}

bool rom_host_sleep(uint32_t ms) {
    bool changed = false;
    uint32_t end = now_ms() + ms;
    for (;;) {   // (ms 0: one pass, no sleep)
        service();
        bool stepped = false;
        if (rom_page_active() && rom_page_need() != ROM_NEED_NET) {
            (void)page_step(false);   // a page's link steps (its request waits for the loop)
            stepped = true;
        } else if (s_run != RUN_NONE) {
            // the run's steps on the link and its timers go on (its network steps wait for the loop)
            rom_need_t need;
            if (run_due(&need) && need != ROM_NEED_NET) { changed |= run_step(); stepped = true; }
            else {
                bool ch;
                if (run_wait_look(&ch)) changed |= ch;
                stepped = W.on;
            }
        } else {
            bool ch;
            if (watch_poll(now_ms() - s_watch_at >= watch_period_ms(), &ch)) changed |= ch;
            stepped = W.on;
        }
        int32_t left = (int32_t)(end - now_ms());
        if (left <= 0) break;
        if (!stepped) sleep_ms(left < 50 ? (uint32_t)left : 50u);
        else if (link_waiting()) sleep_ms(1);   // an answer not in yet: looked for again in a millisecond
    }
    changed |= s_owe;
    s_owe = false;
    return changed;
}

// The diag object as things are now (rom_report.h rom_diag_t): the watch's last look per port, the link's clocks, and
// romnet's figures from the board (env->net_diag).
static void diag_fill(rom_diag_t *d) {
    memset(d, 0, sizeof *d);
    const int fitted = link_get_board()->ports;
    for (int p = 0; p < LINK_PORTS; p++) {
        rom_diag_port_t *o = &d->port[p];
        const rom_port_t *q = &s_board.port[p];
        o->fitted = p < fitted;
        if (!o->fitted) continue;
        o->powered = q->powered;
        o->hello_st = (int)q->hello_st;
        o->list_st = (int)q->list_st;
        o->miss = s_port_miss[p];
        link_clock_info(p, &o->sck_hz, &o->fell_back);
        o->have_hello = q->powered && q->hello_st == LINK_OK;
        if (o->have_hello) { o->reads = q->hello.reads; o->late = q->hello.late; o->switches = q->hello.switches; }
    }
    if (s_env.net_diag) s_env.net_diag(s_env.ctx, &d->net);
}

const char *rom_host_status_json(void) {
    s_json_go = false;
    if (!s_scanned) {
        // The first look (rom_host_boot_hello takes none): waited for here on the main board, as on master; in steps on
        // the combined board, the `rom` object left out of the status until it is whole (its end owes one).
        if (!s_env.first_look_in_steps) watch_sync(false);
        else return "";
    }
    rom_rebuild();   // (no link calls: the states as they are now, a run's progress and romnet's switch among them)
    if (!s_rom_json[0]) return s_rom_json;
    s_json_go = s_board.job_go_seq != 0;
    // s_rom_json's closing brace, then ,"diag":{...}} (left out if it would not fit: the object as before).
    static ROM_PSRAM_COMBO("romdiag") rom_diag_t d;
    static ROM_PSRAM_COMBO("romdiagj") char dj[ROM_DIAG_JSON_MAX];
    diag_fill(&d);
    const size_t n = strlen(s_rom_json);
    const int k = rom_diag_json(dj, sizeof dj, &d);
    if (k < 0 || n + 9 + (size_t)k + 1 >= sizeof s_rom_out) {
        memcpy(s_rom_out, s_rom_json, n + 1);
        return s_rom_out;
    }
    memcpy(s_rom_out, s_rom_json, n - 1);   // (all but its closing brace)
    memcpy(s_rom_out + n - 1, ",\"diag\":", 8);
    memcpy(s_rom_out + n + 7, dj, (size_t)k);
    s_rom_out[n + 7 + k] = '}';
    s_rom_out[n + 8 + k] = 0;
    return s_rom_out;
}

uint32_t rom_host_net_ack(void) { return net_setting_ack(); }

bool rom_host_take_net(char *body) {
    char obj[64];
    if (!json_object(body, "romNet", obj, sizeof obj, true)) return false;
    uint32_t seq;
    bool on;
    if (!json_u32_strict(obj, "seq", &seq) || !json_bool(obj, "on", &on)) return false;
    // The port, when named and fitted on this board (a port past the board's ports keeps the record's: the combined
    // board's trial has port A only).
    char p[4];
    int want = -1;
    if (json_str(obj, "port", p, sizeof p) && (p[0] == 'A' || p[0] == 'B') && !p[1] && p[0] - 'A' < link_get_board()->ports)
        want = p[0] - 'A';
    if (!net_setting_web(seq, on, want)) return false;
    s_hold_end = true;   // reported after this poll (rom_host_hold_end), the switch in its "net"
    int port;
    const bool now_on = net_setting_on(&port);
    wf_logf(WF_INFO, "romnet: the web app's setting %lu: %s (port %c)", (unsigned long)seq, now_on ? "on" : "off",
            'A' + port);
    return true;
}

const rom_board_t *rom_host_board(void) { return &s_board; }

void rom_host_status_sent(void) {
    memcpy(s_rom_sent, s_rom_json, sizeof s_rom_sent);
    if (s_mem_go && s_json_go) s_go_built = true;   // (built with jobGo in it)
}

void rom_host_status_heard(void) {
    if (s_mem_go && s_go_built) s_go_heard = true;
}

const char *rom_host_up_key(void) { return rom_xfer_up_key(); }

// --- the run ---

static void job_note(void *ctx, const char *msg) { wf_logf(WF_WARN, "job: %s", msg); }

// --- the adapters' own firmware (adapter_update.h) ---

// The adapter update's exchanges without waiting (au_env_t: LINK_E_PENDING until the answer is in; the run steps again).
static link_x_t s_au_x;
static uint8_t s_au_stage;   // au_call: 0 the frame, 1 the HELLO after its BUSY
static int s_au_tries;       // ... compaction BUSYs in a row
static link_status_t au_hello(void *ctx, int port, link_hello_t *h) {
    return link_x_hello(&s_au_x, port, h, LINK_WAIT_QUICK);
}
// One try of an FW_* frame (au_env_t.call): BUSY sorted by HELLO -- its phase not 0: the banner or the menu
// (LINK_E_BUSY_MENU, the run waits for it, or not); HELLO itself BUSY: a romnet session, gone in a few ms
// (LINK_E_BUSY_LOCAL); else a compaction's, tried again at the run's next step as link_retry.h does (LINK_BUSY_TRIES).
static link_status_t au_call(void *ctx, int port, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got) {
    uint32_t ready_ms, max_wait_ms;
    link_upload_waits(req[0], &ready_ms, &max_wait_ms);
    if (s_au_stage == 0) {
        link_status_t s = link_x_call(&s_au_x, port, req, n, out, max, got, ready_ms);
        if (s == LINK_E_PENDING) return s;
        if (s != LINK_E_BUSY) { s_au_tries = 0; return s; }
        s_au_stage = 1;
    }
    link_hello_t h;
    link_status_t hs = link_x_hello(&s_au_x, port, &h, LINK_WAIT_QUICK);
    if (hs == LINK_E_PENDING) return hs;
    s_au_stage = 0;
    if (hs == LINK_E_BUSY) { s_au_tries = 0; return LINK_E_BUSY_LOCAL; }
    if (hs == LINK_OK && h.phase != 0) { s_au_tries = 0; return LINK_E_BUSY_MENU; }
    if (++s_au_tries >= LINK_BUSY_TRIES) { s_au_tries = 0; return LINK_E_BUSY; }
    return LINK_E_PENDING;   // the frame again at the next step
}
static void au_x_cancel(void) { link_x_cancel(&s_au_x); s_au_stage = 0; s_au_tries = 0; }
// The upload holds the link as a sequence across its steps (link_seq_begin): the console's commands wait, romnet's NET
// frames go between (adapter link.c: they don't touch an FW upload under way). Never waited for here.
static bool au_lock(void *ctx) { return link_seq_begin(0); }
static void au_unlock(void *ctx) { link_seq_end(); }
static void au_sleep(void *ctx, uint32_t ms) { nap(ms); }   // (the blocking wrappers' only: never from here)
static uint32_t au_now(void *ctx) { return now_ms(); }
// The upload's progress: logged every 10%, and a status every AU_PROGRESS_STEP% ("updating NN%" on the card), owed
// to the poll loop (the next report: a held poll ends for it).
static void au_progress(void *ctx, int port, uint8_t pct) {
    wf_logf(WF_INFO, "adapter %c: firmware %s: %u%%", 'A' + port, adapter_fw_version, pct);
    static uint8_t last_step = 255;
    uint8_t step = pct / AU_PROGRESS_STEP;
    if (pct == 0) last_step = 0;
    if (step == last_step || pct == 0 || pct == 100) return;   // (0 and 100 go out with the run's own reports)
    last_step = step;
    s_owe = true;
}
static void au_note(void *ctx, const char *msg) { wf_logf(WF_INFO, "%s", msg); }
static const au_env_t s_au_env = {au_hello, au_call, au_lock, au_unlock, au_sleep, au_now, au_progress, au_note, NULL,
                                  adapter_fw, 0, adapter_fw_sha256};
static au_env_t au_env(void) {
    au_env_t e = s_au_env;
    e.len = adapter_fw_len;   // (a const from another unit: not a constant expression for the initializer)
    return e;
}

// The fwadapter job ("Update now": the user accepts the Amiga needs a reset), as the job run's own step machine.
static bool job_fw_begin(void *ctx, int port, const char **err) {
    au_env_t e = au_env();
    bool runs = au_job_begin(&s_au, &e, &s_aur, port, err);
    au_rec_save();
    s_fw_job = runs;
    return runs;
}
static bool job_fw_step(void *ctx, const char **err, rom_need_t *need, uint32_t *at) {
    au_env_t e = au_env();
    bool over = au_run_step(&s_au, &e, &s_aur, err);
    au_rec_save();
    if (over) { s_fw_job = false; return true; }
    *need = au_run_wait(&s_aur, at) ? ROM_NEED_WAIT : ROM_NEED_LOCAL;
    return false;
}
static void job_fw_cancel(void *ctx) {
    au_env_t e = au_env();
    au_x_cancel();
    au_run_cancel(&s_au, &e, &s_aur);
    s_fw_job = false;
}

static uint32_t job_now(void *ctx) { return now_ms(); }

// The rescue (adapter_rescue.h), the board's step machine (env->rescue_*): the port held while it runs.
static bool rescue_begin(int port, bool automatic, const char **err) {
    if (!s_env.rescue_begin(s_env.ctx, port, automatic, err)) return false;
    s_rescue_port = port;
    s_rescue_pct = 0;
    s_rescue_wait = false;
    s_owe = true;   // "rescuing 0%" on the card
    return true;
}

void rom_host_rescue_progress(int pct) {
    if (s_rescue_port < 0) return;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    if (pct / ROM_HOST_RESCUE_STEP != s_rescue_pct / ROM_HOST_RESCUE_STEP) s_owe = true;
    s_rescue_pct = pct;
}
static bool rescue_step(const char **err, bool *wait, uint32_t *at) {
    uint32_t w = 0;
    if (s_env.rescue_step(s_env.ctx, err, &w)) { s_rescue_port = -1; return true; }
    *wait = w != 0;
    *at = now_ms() + w;
    return false;
}
static void rescue_cancel(void) {
    if (s_rescue_port < 0) return;
    s_env.rescue_cancel(s_env.ctx);
    s_rescue_port = -1;
}
// ... as the rescue job's (rom_jobs.h env->rescue_*)
static bool job_rescue_begin(void *ctx, int port, const char **err) { return rescue_begin(port, false, err); }
static bool job_rescue_step(void *ctx, const char **err, rom_need_t *need, uint32_t *at) {
    bool wait = false;
    if (rescue_step(err, &wait, at)) return true;
    *need = wait ? ROM_NEED_WAIT : ROM_NEED_LOCAL;
    return false;
}
static void job_rescue_cancel(void *ctx) { rescue_cancel(); }

// The run's env: the board's requests, the image buffer as lent (NULL: add and fetch answer "no memory").
static rom_job_env_t job_env(void) {
    rom_job_env_t env;
    memset(&env, 0, sizeof env);
    env.part = s_env.part;
    env.upload = s_env.upload;
    env.upload_part = s_env.upload_part;
    env.note = job_note;
    env.ctx = s_env.req_ctx;
    env.buf = s_img;
    env.cap = s_img ? s_img_cap : 0;
    env.library = s_env.library;
    env.fw_begin = job_fw_begin;
    env.fw_step = job_fw_step;
    env.fw_cancel = job_fw_cancel;
    env.now = job_now;
    if (s_env.rescue_begin && s_env.rescue_step && s_env.rescue_cancel) {
        env.rescue_begin = job_rescue_begin;
        env.rescue_step = job_rescue_step;
        env.rescue_cancel = job_rescue_cancel;
    }
    return env;
}

// The image buffer lent for a run that needs it; given back at its end, whichever way it ends.
static void image_take(void) {
    s_img = NULL;
    s_img_cap = 0;
    if (!s_env.image) return;
    uint32_t cap = 0;
    s_img = s_env.image(s_env.ctx, &cap);
    s_img_cap = s_img ? cap : 0;
}
static void image_give_back(void) {
    if (s_img && s_env.image_done) s_env.image_done(s_env.ctx);
    s_img = NULL;
    s_img_cap = 0;
}

// The run is over (its outcome kept): the buffer back; the adapters looked at whole next (run_step).
static void run_over(void) {
    image_give_back();
    s_run_look = true;
}

// What the run's next step needs, and whether it is due now.
static bool run_due(rom_need_t *need) {
    uint32_t at = 0;
    if (s_run_look) { *need = ROM_NEED_LOCAL; return true; }
    if (s_mem_wait) {   // the image buffer asked for again once a second (run_step); a go, once heard
        *need = ROM_NEED_WAIT;
        return (s_mem_go && s_go_heard) || (int32_t)(now_ms() - s_mem_next) >= 0;
    }
    if (s_run == RUN_STAGE) {
        *need = au_run_wait(&s_aur, &at) ? ROM_NEED_WAIT : ROM_NEED_LOCAL;
    } else if (s_run == RUN_RESCUE) {
        *need = s_rescue_wait ? ROM_NEED_WAIT : ROM_NEED_LOCAL;
        at = s_rescue_at;
    } else {
        *need = rom_run_need(&at);
        if (*need == ROM_NEED_DONE) { *need = ROM_NEED_LOCAL; return true; }
    }
    return *need != ROM_NEED_WAIT || (int32_t)(now_ms() - at) >= 0;
}

// The run's end, once the adapters were looked at: the job's result kept for every status from now on and owed
// (rom_host_take_result), the fetch's and the staging's logged and reported.
static void run_end(void) {
    uint32_t ms = now_ms() - s_run_t0;
    if (s_run == RUN_JOB) {
        s_job_res = rom_run_job_result();
        s_have_res = true;
        s_rom_ack = s_job_res.seq;
        s_result_new = true;
        wf_logf(s_job_res.ok ? WF_INFO : WF_WARN, "job %lu: %s%s (index %d, %lu ms)", (unsigned long)s_job_res.seq,
                s_job_res.ok ? "done" : "failed: ", s_job_res.error, s_job_res.index, (unsigned long)ms);
    } else if (s_run == RUN_FETCH) {
        const char *err = rom_run_fetch_result();
        if (err) wf_logf(WF_WARN, "menu fetch: %08lx not sent: %s (%lu ms)", (unsigned long)s_want.crc, err,
                         (unsigned long)ms);
        else wf_logf(WF_INFO, "menu fetch: %08lx sent as a once image, the Amiga boots it (%lu ms)",
                     (unsigned long)s_want.crc, (unsigned long)ms);
    }
    s_owe = true;
    s_run = RUN_NONE;
    s_run_look = false;
}

// One step of the run (rom_jobs.h, adapter_update.h). True when it ended in this step (its result in).
static bool run_step(void) {
    if (s_run_look) {
        // The adapters as they are now, every port asked (a port waiting out a timeout too): the web settles the job
        // against this list. The watch forced, a step at a time (each exchange without waiting).
        if (!W.on || !W.force) {
            watch_abort();
            memset(s_port_wait, 0, sizeof s_port_wait);
            memset(s_port_miss, 0, sizeof s_port_miss);
            watch_begin(true);
        }
        if (!watch_step()) return false;
        watch_done();
        run_end();
        return true;
    }
    if (W.on && !W.force) watch_abort();   // a look taken while it waited (run_waiting): the run's turn on the link
    if (s_mem_wait) {
        if (s_mem_go) {
            // A Boot once holding its buffer: started once the server has heard it no longer waits (s_mem_go's note).
            if (!s_go_heard) {
                if (now_ms() - s_go_since < ROM_HOST_IMAGE_WAIT_MS) {
                    s_mem_next = now_ms() + 1000u;
                    return false;
                }
                wf_logf(WF_WARN, "job %d: the server never heard the buffer came: not run", s_mem_job.seq);
                image_give_back();   // (fails "no memory": never a restart the server may send again)
            }
        } else {
            // The image buffer again: taken, or its holder no longer one that lets go, or the wait's cap reached -- the
            // job starts (without a buffer it fails "no memory", as it would have at once); else again in a second.
            image_take();
            const bool busy = !s_img && s_env.image_busy && s_env.image_busy(s_env.ctx);
            if (busy && now_ms() - s_mem_since < ROM_HOST_IMAGE_WAIT_MS) {
                s_mem_next = now_ms() + 1000u;
                return false;
            }
            if (s_img && !strcmp(s_mem_job.kind, "boot")) {   // a restart: the server hears first (s_mem_go)
                s_mem_go = true;
                s_go_built = s_go_heard = false;
                s_go_since = now_ms();
                s_owe = true;   // ("jobWait" gone from the `rom` object: the report that takes it back)
                s_mem_next = now_ms() + 1000u;
                wf_logf(WF_INFO, "job %d: the buffer free after %lu ms: starting once the server has heard", s_mem_job.seq,
                        (unsigned long)(now_ms() - s_mem_since));
                return false;
            }
        }
        s_mem_wait = false;
        s_mem_go = false;
        s_owe = true;   // ("jobWait" gone from the `rom` object)
        wf_logf(s_img ? WF_INFO : WF_WARN, "job %d: %s after %lu ms waiting for the image buffer", s_mem_job.seq,
                s_img ? "the buffer free" : "still not free", (unsigned long)(now_ms() - s_mem_since));
        rom_job_env_t env = job_env();
        env.library = NULL;
        rom_job_start_args(s_mem_job.seq, s_mem_job.kind, s_mem_job.args, false, &env);
        if (!rom_run_active()) run_over();
        return false;
    }
    if (s_run == RUN_STAGE) {
        au_env_t e = au_env();
        const char *why = NULL;
        bool over = au_run_step(&s_au, &e, &s_aur, &why);
        au_rec_save();
        if (!over) return false;
        wf_logf(why && why != AU_MENU_WAIT ? WF_WARN : WF_INFO, "adapter fw: %s (%lu ms)",
                !why ? "staged" : why == AU_MENU_WAIT ? "waiting for the boot menu to close" : why,
                (unsigned long)(now_ms() - s_run_t0));
        run_over();
        return false;
    }
    if (s_run == RUN_RESCUE) {
        const char *why = NULL;
        if (!rescue_step(&why, &s_rescue_wait, &s_rescue_at)) return false;
        wf_logf(why ? WF_WARN : WF_INFO, "adapter rescue (automatic): %s (%lu ms)", why ? why : "done",
                (unsigned long)(now_ms() - s_run_t0));
        run_over();
        return false;
    }
    rom_job_env_t env = job_env();
    if (rom_run_step(&env) != ROM_NEED_DONE) return false;
    if (s_run == RUN_FETCH) rom_fetch_tried(&s_fetch_gate, s_want, now_ms());
    run_over();
    return false;
}

// Steps while they are due and on the link alone, for budget_ms at most (at least one, if one is due); a network step
// too when net. True when the run ended (a status owed).
#define RUN_BUDGET_MS 10u
static bool run_some(bool net) {
    uint32_t t0 = now_ms();
    bool ended = false;
    do {
        rom_need_t need;
        if (s_run == RUN_NONE || !run_due(&need)) break;
        if (need == ROM_NEED_NET && !net) break;
        ended |= run_step();
        if (need == ROM_NEED_NET) break;   // one request a call
        if (link_waiting()) break;         // an answer not in yet: the next call looks for it
    } while (now_ms() - t0 < RUN_BUDGET_MS);
    return ended;
}

bool rom_host_run_job(const rc_job_t *job) {
    if (s_run != RUN_NONE) {   // (never: the poll carries no romAck while a run runs; it comes again)
        wf_logf(WF_WARN, "job %d: a run is under way: not now", job->seq);
        return false;
    }
    wf_logf(WF_INFO, "job %d: %s %.200s", job->seq, job->kind[0] ? job->kind : "(unreadable)", job->args);
    watch_abort();   // (the run looks at the adapters itself)
    s_run = RUN_JOB;
    s_run_look = false;
    s_run_t0 = now_ms();
    // the image buffer for the kinds that use it (an add, a Boot once, a copy back), lent until the job's end
    if (!strcmp(job->kind, "add") || !strcmp(job->kind, "boot") || !strcmp(job->kind, "fetch")) {
        image_take();
        // Held for now by something that lets it go (an update, a quick boot store): the job waits for it, a run
        // holding nothing yet (rom_host_job_waiting_memory), stepped by run_due/run_step (review 2026-12-02 item 19).
        if (!s_img && s_env.image_busy && s_env.image_busy(s_env.ctx) && strlen(job->args) < sizeof s_mem_job.args) {
            s_mem_job.seq = job->seq;
            snprintf(s_mem_job.kind, sizeof s_mem_job.kind, "%s", job->kind);
            memcpy(s_mem_job.args, job->args, strlen(job->args) + 1);
            s_mem_wait = true;
            s_mem_since = now_ms();
            s_mem_next = s_mem_since + 1000u;
            s_owe = true;   // "jobWait" in the `rom` object
            wf_logf(WF_INFO, "job %d: waiting for the image buffer (held by an update or a quick boot store)", job->seq);
            return true;
        }
    }
    rom_job_env_t env = job_env();
    env.library = NULL;   // (a job asks for no folder pages)
    rom_job_start(job, &env);
    if (!rom_run_active()) run_over();   // over at once (a bad job)
    return true;
}

bool rom_host_take_result(void) {
    bool r = s_result_new;
    s_result_new = false;
    return r;
}

bool rom_host_job_busy(void) { return s_run != RUN_NONE; }

bool rom_host_job_waiting_memory(void) { return s_run == RUN_JOB && s_mem_wait && !s_mem_go; }

void rom_host_cancel(void) {
    if (s_run == RUN_NONE) return;
    wf_logf(WF_WARN, "rom: the run under way given up (pairing again)");
    if (s_run == RUN_STAGE || s_fw_job) {
        au_env_t e = au_env();
        au_x_cancel();
        au_run_cancel(&s_au, &e, &s_aur);
        au_rec_save();
        s_fw_job = false;
    }
    if (s_run == RUN_RESCUE) rescue_cancel();
    if (s_mem_wait) s_mem_wait = s_mem_go = false;   // (nothing started: nothing to cancel in the runner)
    else if (s_run != RUN_STAGE && s_run != RUN_RESCUE) {
        rom_job_env_t env = job_env();
        rom_run_cancel(&env);   // (a rescue job's: env->rescue_cancel)
    }
    image_give_back();
    s_run = RUN_NONE;
    s_run_look = false;
    s_result_new = false;   // (its seq not acked: the server's copy expires, or comes again to this token's board)
}

// The boot menu's want (rom_fetch_start): download, check, once upload; the adapter boots it. Then the adapters as
// they are now (a once image in), reported before the next poll.
static void start_fetch(link_ref_t want) {
    wf_logf(WF_INFO, "menu fetch: adapter wants %08lx (%lu KB): downloading it from ROM:", (unsigned long)want.crc,
            (unsigned long)(want.size / 1024));
    watch_abort();
    s_run = RUN_FETCH;
    s_run_look = false;
    s_run_t0 = now_ms();
    s_want = want;
    image_take();
    rom_job_env_t env = job_env();
    env.library = NULL;
    env.fw_begin = NULL;
    env.fw_step = NULL;
    rom_fetch_start(want, &env);
    if (!rom_run_active()) { rom_fetch_tried(&s_fetch_gate, want, now_ms()); run_over(); }
}

// The automatic rescue (env->rescue_due): a powered adapter silent since its 5 V came, looked at over SWD (installed
// only if its flash holds no bootable install: adapter_rescue_needed), stepped as a job is. Then the adapters as they are now.
static void start_rescue(int port) {
    wf_logf(WF_WARN, "adapter %c: powered and silent: a blank check over SWD (stepped)", 'A' + port);
    watch_abort();
    s_run = RUN_RESCUE;
    s_run_look = false;
    s_run_t0 = now_ms();
    const char *err = NULL;
    if (!rescue_begin(port, true, &err)) {
        wf_logf(WF_WARN, "adapter %c rescue (automatic): %s", 'A' + port, err ? err : "not started");
        run_over();
    }
}

// The adapters by themselves: due ones staged now (au_begin; the adapter takes it at its next power-on), the states
// reported first ("updating 0%") and on the way, then the adapters as they are now.
static bool start_staging(void) {
    int ports[LINK_PORTS];
    int n = au_begin(&s_au, now_ms(), ports);
    if (!n) return false;
    wf_logf(WF_INFO, "adapter fw: staging %s on %d adapter%s (taken at the next power-on)", adapter_fw_version, n,
            n == 1 ? "" : "s");
    watch_abort();
    s_run = RUN_STAGE;
    s_run_look = false;
    s_run_t0 = now_ms();
    au_run_begin(&s_aur, ports, n, false);
    return true;   // "updating 0%" owed first (the run's steps follow the report)
}

// Answers a page want (rom_jobs.h rom_page_start): a HELLO (still that want), the page from the server, one LIB_PAGE, a
// step each (the exchanges without waiting, the request between polls only). Then a fresh look, due at once, before any
// page want is taken again (so this one isn't taken for a new one: s_page_look).
static uint32_t s_page_t0;
static void start_page(rom_page_want_t want) {
    watch_abort();   // (its exchange would only hold the port the page asks on)
    rom_job_env_t env = job_env();
    env.fw_begin = NULL;
    env.fw_step = NULL;
    s_page_t0 = now_ms();
    rom_page_start(want, &env);
}
// One step of the page (a network one only with net). True when it ended in it.
static bool page_step(bool net) {
    if (!rom_page_active()) return false;
    if (rom_page_need() == ROM_NEED_NET && !net) return false;
    rom_job_env_t env = job_env();
    env.fw_begin = NULL;
    env.fw_step = NULL;
    if (rom_page_step(&env) != ROM_NEED_DONE) return false;
    const char *err = rom_page_result();
    const rom_page_want_t pw = rom_page_current();   // the want it answered (the gate's key)
    rom_page_tried(&s_page_gate, pw, err == NULL, now_ms());
    if (err) wf_logf(WF_WARN, "menu folder: page %lu (up to %u) not sent: %s (%lu ms)", (unsigned long)pw.offset,
                     pw.limit, err, (unsigned long)(now_ms() - s_page_t0));
    else wf_logf(WF_INFO, "menu folder: page %lu sent (%lu ms)", (unsigned long)pw.offset,
                 (unsigned long)(now_ms() - s_page_t0));
    s_page_look = true;
    s_watch_at = now_ms() - watch_period_ms();   // a fresh look next (the hold hook, the sleep, the loop)
    return true;
}
// Steps the page while due, for RUN_BUDGET_MS at most (one request at most). True when it ended.
static bool page_some(void) {
    uint32_t t0 = now_ms();
    bool ended = false;
    while (rom_page_active() && now_ms() - t0 < RUN_BUDGET_MS) {
        bool net = rom_page_need() == ROM_NEED_NET;
        ended |= page_step(true);
        if (net || link_waiting()) break;
    }
    return ended;
}

static bool link_waiting(void) {
    return link_x_busy(&W.x) || link_x_busy(&s_au_x) || rom_run_link_busy() || rom_page_link_busy();
}

bool rom_host_between_polls(void) {
    bool owe = false;
    service();
    if (s_run != RUN_NONE) {
        rom_need_t need;
        // a run's steps on the link (its network steps: rom_host_instead_of_poll, after the status)
        if (run_due(&need) && need != ROM_NEED_NET) owe |= run_some(false);
        // The menu's folder may want a page while a job waits for that very menu to close (it answers BUSY: a timer):
        // one page between its tries (one request, a HELLO and a LIB_PAGE: the job's frames don't mind it, link.c).
        rom_page_want_t page;
        // (none while a rescue holds a port: its adapter is halted, a page to it would only wait out its timeouts)
        if (rom_page_active()) (void)page_some();
        else if (s_run != RUN_NONE && s_rescue_port < 0 && run_due(&need) == false && need == ROM_NEED_WAIT &&
                 !rom_run_link_busy() && page_due(&page)) {
            start_page(page);
            (void)page_some();
        } else {
            bool ch;   // the look while the job waits (run_waiting): the next page's want comes from it
            if (run_wait_look(&ch)) owe |= ch;
        }
    } else {
        link_ref_t want;
        int port;
        rom_page_want_t page;
        if (rom_page_active()) {   // a page under way first (one request at a time, fetches and pages alike)
            (void)page_some();
        } else if (fetch_due(&want)) {   // the Amiga's menu waits for it: before the status and the poll
            start_fetch(want);
            owe = true;
        } else if (s_env.rescue_due && s_env.rescue_begin && s_env.rescue_due(s_env.ctx, &port)) {
            start_rescue(port);   // a blank adapter: its firmware over SWD (the run's steps from the next call)
        } else if (start_staging()) {   // an adapter behind: staged (taken at its next power-on)
            owe = true;
        } else if (page_due(&page)) {   // the folder waits for it
            start_page(page);
            (void)page_some();
        }
    }
    owe |= s_owe;
    s_owe = false;
    return owe;
}

bool rom_host_instead_of_poll(bool *owe_status) {
    // The run: a step that needs the network (a download's slice, a copy back's POST) instead of the poll, one a pass,
    // as Transfer's chunks are (the poll can't share the connection with it).
    if (s_run != RUN_NONE) {
        rom_need_t need;
        if (run_due(&need) && need == ROM_NEED_NET) {
            if (run_some(true)) *owe_status = true;
            *owe_status |= s_owe;
            s_owe = false;
            return true;
        }
    }
    // Transfer over romnet: the cheap work every pass; while a file moves (or a reply, the queue, an outcome is owed),
    // one request instead of the long poll, as on the floppy. The adapters' watch keeps its pace meanwhile (no poll
    // hold runs it).
    rom_xfer_tick();
    if (!rom_xfer_has_work()) return false;
    // the watch every 30 s at most while a file moves: its link calls (~0.5 s) hold the link the romnet pump needs
    // (bench 2026-11-30: the longest tick gap 453 ms); a run's steps instead, while one runs
    if (s_run != RUN_NONE) {
        *owe_status |= run_some(false);
    } else {
        uint32_t wp = watch_period_ms();
        bool ch;
        if (watch_poll(now_ms() - s_watch_at >= (wp > 30000 ? wp : 30000), &ch)) *owe_status |= ch;
    }
    if (!rom_xfer_step()) sleep_ms(20);
    return true;
}

// rom_host_job_skip's quiet: no romAck on the polls until s_quiet_until (now_ms), while s_quiet.
static bool s_quiet;
static uint32_t s_quiet_until;
static bool job_quiet(void) {
    if (s_quiet && (int32_t)(now_ms() - s_quiet_until) >= 0) s_quiet = false;
    return s_quiet;
}
void rom_host_job_skip(void) {
    s_quiet = true;
    s_quiet_until = now_ms() + ROM_HOST_JOB_PACE_MS;
}

void rom_host_poll_params(uint32_t *rom_ack, uint32_t *rom_boot, const rom_poll_xfer_t **xfer) {
    // No romAck while a run is under way (rom_report.h ROM_ACK_NONE): no job comes, none wakes the hold; nor while a
    // result is still to be reported (the caller doesn't poll then anyway: its ack would settle the job without it)
    *rom_ack = s_run != RUN_NONE || s_result_new || job_quiet() ? ROM_ACK_NONE : s_rom_ack;
    *rom_boot = s_boot_id;
    *xfer = rom_xfer_poll();
}

uint32_t rom_host_ack(void) { return s_rom_ack; }

void rom_host_take_job(char *body, rc_job_t *job) { rc_take_job(body, job); }

// Transfer's cursors (xfer.v, req.v); the web app's romnet switch (romNet, lifted out and blanked first). A changed
// switch is reported with the next status: the watch's next look sees it differ from the last one sent.
void rom_host_take_body(char *body) {
    (void)rom_host_take_net(body);
    rom_xfer_body_take(body);
}

// The boot HELLO's window for a port with no 5 V sense (the combined board's trial pins). The adapter and this board
// are powered together and an adapter is serving ~5 ms after its boot, so 1 s is ample; the whole 5 s window would
// delay the radio 5 s at every power-on of a board with no adapter fitted (review 2026-12-02). A port WITH a sense keeps
// the 5 s rule: it is off (done at once) or powered and asked until it answers.
#define BOOT_HELLO_MS          5000u
#define BOOT_HELLO_UNSENSED_MS 1000u

void rom_host_boot_hello(void) {
    bool done[LINK_PORTS] = {false};
    for (uint32_t t0 = now_ms(); now_ms() - t0 < BOOT_HELLO_MS;) {
        bool all = true;
        link_lock(UINT32_MAX);   // (each call takes it too; held over the round so a console waits between)
        for (int p = 0; p < LINK_PORTS; p++) {
            if (done[p]) continue;
            if (!link_powered(p)) {
                // Off, by its 5 V sense: done. A port with no sense (the combined board's trial pins) reads as unpowered
                // until its adapter answers, so it is asked again (a LINK_PROBE_MS HELLO, link_powered's) for
                // BOOT_HELLO_UNSENSED_MS, then taken as empty (review 2026-12-02 LOW 6, and the follow-up).
                if (link_power_unsensed(p) && now_ms() - t0 < BOOT_HELLO_UNSENSED_MS) all = false;
                else done[p] = true;
                continue;
            }
            link_hello_t h;
            link_status_t st = link_hello_ms(p, &h, 100);
            done[p] = st == LINK_OK && !(h.fw_known && h.fw_trial);
            if (st == LINK_OK && h.fw_trial)
                wf_logf(WF_INFO, "adapter %c: new firmware on trial: HELLO answered (it keeps itself)", 'A' + p);
            all &= done[p];
        }
        link_unlock();
        if (all) break;
        sleep_ms(100);
    }
    s_boot_id = get_rand_32();
    // The first whole look comes after the radio, as on master (review 2026-12-02 item 18: here, before the Wi-Fi, a
    // slow adapter's LISTs held the join up 1-7 s): the first status takes it (rom_host_status_json), or, with
    // first_look_in_steps, the watch takes it in steps, due at once.
    s_watch_at = now_ms() - ROM_HOST_WATCH_MS;
}

// The console's (another core's) view of the watch's ports. s_board and s_port_miss are written by board_scan under
// the link lock: read under it too, so a line never mixes two scans.
void rom_host_ports_line(char *out, int cap) {
    if (cap <= 0) return;
    out[0] = 0;
    if (!link_lock(1000)) { snprintf(out, (size_t)cap, "(the link is busy: ask again)"); return; }
    int o = 0;
    for (int p = 0; p < LINK_PORTS && o < cap; p++) {
        const rom_port_t *q = &s_board.port[p];
        o += snprintf(out + o, cap - o, "%s%c: %s hello %d list %d miss %u", p ? "; " : "", 'A' + p,
                      q->powered ? "powered" : "off", (int)q->hello_st, (int)q->list_st, s_port_miss[p]);
    }
    link_unlock();
}

const rom_port_t *rom_host_port_look(int port) {
    return port >= 0 && port < (int)link_get_board()->ports ? &s_board.port[port] : NULL;
}

void rom_host_adapter_fw_state(int port, char *out, size_t cap) { au_state_text(&s_au, port, out, cap); }

// --- the requests through a rom_client ---

static bool rc_part(void *ctx, const char *sha256, link_ref_t ref, uint32_t off, uint32_t len, uint8_t *buf,
                    uint32_t cap, uint32_t *got, char sha_out[65]) {
    rom_host_rc_t *n = ctx;
    rc_result_t r = rc_get_rom_part(n->c, *n->token, sha256, ref.crc, ref.size, off, len, buf, cap, got, sha_out);
    tls_release_if_unreusable();
    if (r != RC_OK) {
        if (sha256) wf_logf(WF_WARN, "job: download %.12s at %lu failed (%d, HTTP %lu)", sha256, (unsigned long)off,
                            (int)r, (unsigned long)n->c->http_status);
        else wf_logf(WF_WARN, "menu fetch: download %08lx-%lu at %lu failed (%d, HTTP %lu)", (unsigned long)ref.crc,
                     (unsigned long)ref.size, (unsigned long)off, (int)r, (unsigned long)n->c->http_status);
    }
    return r == RC_OK;
}

static bool rc_upload(void *ctx, const uint8_t *wrom, uint32_t len) {
    rom_host_rc_t *n = ctx;
    rc_result_t r = rc_put_rom(n->c, *n->token, wrom, len);
    tls_release_if_unreusable();
    if (r != RC_OK) wf_logf(WF_WARN, "job: rom-upload failed (%d, HTTP %lu)", (int)r, (unsigned long)n->c->http_status);
    return r == RC_OK;
}

static bool rc_upload_part(void *ctx, const uint8_t *part, uint32_t off, uint32_t len, uint32_t total,
                           const char *sha_hex) {
    rom_host_rc_t *n = ctx;
    rc_result_t r = rc_put_rom_part(n->c, *n->token, part, off, len, total, sha_hex);
    tls_release_if_unreusable();
    if (r != RC_OK) wf_logf(WF_WARN, "job: rom-upload part at %lu failed (%d, HTTP %lu)", (unsigned long)off, (int)r,
                            (unsigned long)n->c->http_status);
    return r == RC_OK;
}

static const char *rc_library(void *ctx, uint32_t offset, uint8_t limit) {
    rom_host_rc_t *n = ctx;
    const char *body;
    rc_result_t r = rc_get_library(n->c, *n->token, offset, limit, &body);
    tls_release_if_unreusable();
    if (r != RC_OK) wf_logf(WF_WARN, "menu folder: page %lu+%u failed (%d, HTTP %lu)", (unsigned long)offset, limit,
                            (int)r, (unsigned long)n->c->http_status);
    return r == RC_OK ? body : NULL;
}

void rom_host_rc_env(rom_host_env_t *env, rom_host_rc_t *rc) {
    env->part = rc_part;
    env->library = rc_library;
    env->upload = rc_upload;
    env->upload_part = rc_upload_part;
    env->req_ctx = rc;
}
