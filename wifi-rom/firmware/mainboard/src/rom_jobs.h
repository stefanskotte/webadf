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
 *   menu    {t, c, k, i:[{c,s,n,o,h}]}  the boot menu's settings (title, countdown, start-up trigger, per image crc,
 *                                size, name, note, hidden): encoded into menu_config.h's blob (the adapter's own
 *                                encoder, built in here) and written to each adapter (both of a pair; MENU_SET).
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
} rom_job_env_t;

// --- the parsed arguments (exposed for the host tests) ---
typedef enum { RJ_ADD, RJ_REMOVE, RJ_ARRANGE, RJ_RESTART, RJ_FETCH, RJ_MENU, RJ_BOOT } rom_job_kind_t;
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
