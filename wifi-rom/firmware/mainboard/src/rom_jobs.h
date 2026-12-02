#pragma once
/*
 * Runs one ROM job from webadf (src/lib/rom/job-wire.ts) on the adapters and says how it went: the `job` of the
 * status report that follows (rom_report.h). One job at a time, on core0, between polls (net_main.c).
 *
 *   add     {sha256, size, bus}  download the WROM container (GET /api/device/rom/<sha256>) into the image buffer,
 *                                check header, payload crc and sha256, upload to each adapter that lacks it (both on
 *                                a pair: if B fails, A's new copy is deleted again). index: where it is in the next
 *                                reported list.
 *   remove  {crc, size}          DELETE on each adapter holding it (none holding it: done already).
 *   arrange {order[], default}   ARRANGE on each adapter.
 *   restart {crc, size}|{menu}   RESTART on the one adapter of a 16-bit board (a pair is refused).
 *   boot    {sha256, size, bus, crc?}  Boot once: as add, but onto a 16-bit board only (a pair: "restart on 32-bit boards
 *                                comes later"), an adapter of link proto 3 ("... too old for Boot once"), as a once
 *                                image (gone at the next reset), unless it is there already (once or kept); then
 *                                RESTART into it. With crc (8 lower-case hex) an image already there is restarted into
 *                                without the download. index: where it is in the next reported list.
 *   fetch   {crc, size}          READ the image from the first adapter, POST it as a WROM container (rom-upload).
 *   fwadapter {port?: "a"|"b"}   the adapters' own firmware to this board's version now (adapter_update.h au_job): the
 *                                web's "Update now", which the user confirms knowing the Amiga needs a reset after it
 *                                (the adapter's ROM goes dark while it restarts). Without port, every adapter (a pair: B,
 *                                then A); one current already is left alone. Error words: adapter_update.h AU_ERR_*.
 *   rescue  {port: "a"|"b"}      the web's "Rescue adapter" (a board with SWD wires to its adapters: the combined
 *                                board's rev D): the adapter's firmware written over SWD as tools/swd.sh install writes
 *                                it (adapter_rescue.h), the adapter reset; the Amiga needs a reset after it. Error words:
 *                                ROM_JOB_ERR_NO_SWD, adapter_rescue.h RESCUE_ERR_*, or what failed on the way.
 *   menu    {t, c, k, i:[{c,s,n,o,h,l?}]}  the boot menu's settings (title, countdown, start-up trigger, per image
 *                                crc, size, name, note, hidden, and l: 1 for a ROM: library item, not on the board,
 *                                fetched over Wi-Fi when chosen): encoded into menu_config.h's blob (the adapter's own
 *                                encoder, built in here) and written to each adapter (both of a pair; MENU_SET).
 *
 * Not a job: the boot menu's fetch (rom_fetch_*, below). While the Amiga's menu fetches a library ROM, the adapter's
 * HELLO names it (want_crc, want_size: link proto 4); the watch sees it (net_main.c) and, between polls, downloads it
 * by crc and size (GET /api/device/rom/by-ref/<crc>-<size>, its sha256 in the X-Rom-Sha256 header), checks it as an
 * add does and uploads it as a once image (link_upload_fetch: no BUSY wait, no RESTART; the adapter boots it).
 *
 * Nor the menu's ROM: folder (rom_page_*, below): while it wants a page of the library, the adapter's HELLO says from
 * which offset and how many at most (link proto 5); between polls the main board asks the server for that page
 * (GET /api/device/rom/library?offset=&limit=, JSON) and hands it to the adapter as one LIB_PAGE.
 *
 * The network goes through rom_job_env_t, so this runs on the host against a fake link and fake transfers
 * (test/test_jobs.c). Errors are short words for the web: see the ERR_ list in rom_jobs.c.
 */
#include <stdbool.h>
#include <stdint.h>
#include "adapter_link.h"
#include "menu_config.h"
#include "rom_client.h"
#include "rom_report.h"

#define WROM_MAGIC   0x4D4F5257u   // 'WROM', little-endian
#define WROM_VERSION 1u
#define WROM_HEADER  16u
#define ROM_IMAGE_MAX 524288u
#define ROM_WROM_MAX (WROM_HEADER + ROM_IMAGE_MAX)

typedef struct {
    // GET the WROM container of sha256 into buf (cap bytes): true with *len on a whole 200 answer.
    bool (*download)(void *ctx, const char *sha256, uint8_t *buf, uint32_t cap, uint32_t *len);
    // POST a WROM container to rom-upload: true on a 2xx answer.
    bool (*upload)(void *ctx, const uint8_t *wrom, uint32_t len);
    // A warning for the log (may be NULL): what the job's error word can't say (a rollback that failed).
    void (*note)(void *ctx, const char *msg);
    void *ctx;
    uint8_t *buf;   // the image buffer (PSRAM on the board), at least ROM_WROM_MAX; NULL: add and fetch refused
    uint32_t cap;
    // The boot menu's fetch (may be NULL: never fetched): GET the WROM container of the library ROM {crc, size} into
    // buf; true with *len on a whole 200 answer, sha256 its X-Rom-Sha256 header ("" if none).
    bool (*download_ref)(void *ctx, link_ref_t ref, uint8_t *buf, uint32_t cap, uint32_t *len, char sha256[65]);
    // The boot menu's ROM: folder (may be NULL: no pages): GET a page of the library (offset, at most limit entries)
    // into a NUL-terminated body (the client's own buffer, valid until its next request): NULL unless a whole 200
    // answer that fits.
    const char *(*library)(void *ctx, uint32_t offset, uint8_t limit);
    // The fwadapter job (may be NULL: refused as a bad job): update the adapters' firmware now (adapter_update.h
    // au_job): port 0 (A), 1 (B), -1 every powered one. NULL when done, else the error word.
    const char *(*fw_adapter)(void *ctx, int port);
    // The rescue job (may be NULL: a board without SWD to its adapters answers ROM_JOB_ERR_NO_SWD): the adapter's
    // firmware written over SWD (adapter_rescue.h) on port 0 (A) or 1 (B). NULL when done, else the error word.
    const char *(*rescue)(void *ctx, int port);
} rom_job_env_t;
#define ROM_JOB_ERR_NO_SWD "this board has no SWD to the adapters"

// --- the parsed arguments (exposed for the host tests) ---
typedef enum { RJ_ADD, RJ_REMOVE, RJ_ARRANGE, RJ_RESTART, RJ_FETCH, RJ_MENU, RJ_BOOT, RJ_FWADAPTER, RJ_RESCUE } rom_job_kind_t;
typedef struct {
    rom_job_kind_t kind;
    char sha256[65];             // add, boot
    uint32_t size;               // add, boot
    int bus;                     // add, boot
    link_ref_t ref;              // remove, restart (unless menu), fetch; boot when has_crc
    bool has_crc;                // boot: the optional crc was given (ref = {crc, size})
    bool menu;                   // restart into the banner
    link_ref_t order[LINK_MAX_IMAGES];   // arrange
    int n_order;
    bool has_default;
    link_ref_t def;
    menu_config_t cfg;           // menu (~2.3 KB)
    int port;                    // fwadapter: 0 (A), 1 (B), -1 (no port given: every adapter); rescue: 0 or 1
} rom_job_args_t;

// Parses kind + args (the raw JSON object). False if either doesn't fit the wire contract.
bool rom_job_parse(const char *kind, const char *args, rom_job_args_t *a);

// The adapters a job goes to, from a fresh look at them: *bus 16 or 32, ports[] the ports in order (the first is
// the one read from and whose list gives the index). Returns how many (1 or 2), or 0 with *why a short word.
int rom_job_targets(const rom_board_t *b, int *bus, int ports[LINK_PORTS], const char **why);

// The short word for a link failure.
const char *rom_job_link_word(link_status_t s);

// Position of {crc, size} in an adapter's list, -1 if not there.
int rom_list_find(const link_list_t *l, link_ref_t r);

// Runs the job (j->seq > 0; an empty kind is a job whose args didn't parse: refused).
rc_job_result_t rom_job_run(const rc_job_t *j, const rom_job_env_t *env);

// --- the boot menu's fetch ---

// The image the board's boot menu is fetching, from a look at the board (the watch's): a 16-bit board whose one
// adapter speaks proto 4 and names a want of a ROM size. False for anything else (a pair, an older adapter, no want).
bool rom_fetch_wanted(const rom_board_t *b, link_ref_t *want);

// When to start one: the watch sees the same want every few seconds while a fetch it failed (a 404, a sha mismatch) is
// still on the Amiga's screen, so a want once tried is not tried again while it stands. The person choosing again
// makes it a new want: seen gone and back (Esc, Fetch failed) clears the gate at once; one the watch never saw go
// (chosen again within a watch period) is taken as new ROM_FETCH_AGAIN_MS after it was first seen. By then the
// adapter's 60 s no-progress timeout (counted from the choice, which was before the first sighting) has ended the old
// one, so the want standing then can only be a new choice. Counted from the sighting, not the fetch's end: a long
// download that failed doesn't hold a re-choice back.
#define ROM_FETCH_AGAIN_MS 60000u
typedef struct {
    bool seen, tried;
    link_ref_t want;     // the want as last seen
    uint32_t seen_ms;    // when it was first seen (this choice)
    uint8_t fails;       // pages only: failed tries of this want so far (the quick retries)
    uint32_t tried_ms;   // pages only: when the last one failed
} rom_fetch_gate_t;
// True with *want when a fetch should start now (b: the watch's look).
bool rom_fetch_due(rom_fetch_gate_t *g, const rom_board_t *b, uint32_t now_ms, link_ref_t *want);
// A fetch of want ended (either way) at now_ms.
void rom_fetch_tried(rom_fetch_gate_t *g, link_ref_t want, uint32_t now_ms);

// Answers the want: a fresh look (still wanted, still a board that can), the download by ref (env->download_ref),
// header, size, crc (the want's) and sha256 (the X-Rom-Sha256 header's) checked, then the once upload frame by frame
// (link_upload_fetch), stopped at the first frame the adapter refuses (the want gone). Never a RESTART. NULL when the
// image is in (the adapter boots it), else a short word for the log.
const char *rom_fetch_run(link_ref_t want, const rom_job_env_t *env);

// --- the boot menu's ROM: folder: a page of the library ---

typedef struct {
    int port;          // the adapter that wants it
    uint32_t offset;
    uint8_t limit;     // as the adapter asked (1..255); the server is asked for at most LINK_LIB_PAGE_MAX
} rom_page_want_t;

// The page the board's menu wants, from a look at the board: a 16-bit board whose one adapter speaks proto 5 and
// names a page want with a limit of at least 1. False for anything else.
bool rom_page_wanted(const rom_board_t *b, rom_page_want_t *want);
// As rom_fetch_due/rom_fetch_tried, for page wants (keyed by offset and limit; the gate is the caller's own, apart
// from the fetch's). rom_page_tried with ok (the adapter took the page): the gate forgets it, so the same offset asked
// again later (the folder entered again) goes at once. A failed one (a Wi-Fi blip, a server hiccup: a page is small
// and asking again is harmless) is tried again ROM_PAGE_RETRY_MS after each failure while it stands, up to
// ROM_PAGE_RETRIES times; then it waits as a fetch does (gone and back, another want, or ROM_FETCH_AGAIN_MS).
#define ROM_PAGE_RETRY_MS 2500u
#define ROM_PAGE_RETRIES  3
bool rom_page_due(rom_fetch_gate_t *g, const rom_board_t *b, uint32_t now_ms, rom_page_want_t *want);
void rom_page_tried(rom_fetch_gate_t *g, rom_page_want_t want, bool ok, uint32_t now_ms);

// The server's page, {"total":N,"items":[{"c":"crc 8 hex","s":size,"n":"name"},...]} (other members of an item, nested
// values too, are skipped: room for the server to add some): at most limit (and LINK_LIB_PAGE_MAX) items taken, in order (more: the first ones; a prefix is still entries offset.. on). Names from
// UTF-8 (or \u escapes) to Latin-1, anything not printable Latin-1 as '?', cut at LINK_LIB_NAME_MAX bytes. False if
// the JSON doesn't fit that shape (an item without a crc of 8 hex digits, a size or a name; no total).
typedef struct {
    uint32_t total;
    int n;
    link_lib_entry_t e[LINK_LIB_PAGE_MAX];
} rom_lib_page_t;
bool rom_lib_parse(const char *json, uint8_t limit, rom_lib_page_t *page);

// Answers a page want: a fresh HELLO (still that want), the page from the server (env->library), parsed, then one
// LIB_PAGE (link_lib_page: no BUSY wait). NULL when the adapter took it, else a short word for the log (nothing sent
// on a server error or a page that doesn't parse).
const char *rom_page_run(rom_page_want_t want, const rom_job_env_t *env);
