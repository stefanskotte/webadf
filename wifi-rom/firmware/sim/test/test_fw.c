// The adapter's own firmware update (fw_slot.c, link.c FW_*): the A/B slots, the upload of the idle slot over the link,
// its power-safe order (a cut at any flash operation leaves the old firmware booting), the reboot into it on trial, and
// the trial's buy. The boot ROM is a small model of what the floppy measured (M5-M8): a slot boots if its first 4 KB
// holds an IMAGE_DEF; a TBYB one only through a flash-update reboot into that slot.
// Run: make -C wifi-rom/firmware/sim/test
#include <stdlib.h>
#include <string.h>
#include "flash_host.h"
#include "fw_slot.h"
#include "harness.h"
#include "hardware/flash.h"
#include "link.h"
#include "linkstub/link_stub.h"
#include "pico/platform.h"
#include "rom_bus.h"
#include "romswitch.h"
#include "fw_sha256.h"

// ---- the stand-ins test_menu_run.c gives romswitch.c and link.c

static uint16_t table[ROM_TABLE_WORDS];
uint16_t *wifirom_sim_table = table;
int wifirom_sim_role_cache = -1;
static uint64_t now_us;
uint64_t time_us_64(void) { return now_us; }
uint32_t wifirom_sim_fine_us(void) { return (uint32_t)now_us; }
void wifirom_sim_menu_event(int ev) { (void)ev; }
uint32_t rom_bus_reads(void) { return 0; }
uint32_t rom_bus_last_word_index(void) { return 0; }
uint32_t rom_bus_late(void) { return 0; }
link_stub_dma_t link_stub_dma;
bool link_stub_ncs = true, link_stub_ready;

// ---- the boot ROM and the watchdog (fw_hw_*)

static int wd_starts, wd_feeds, wd_stops, reboots;
static uint32_t reboot_off, reboot_ms;
void fw_hw_watchdog_start(uint32_t ms) { CHECK(ms == FW_WATCHDOG_MS); wd_starts++; }
void fw_hw_watchdog_feed(void) { wd_feeds++; }
void fw_hw_watchdog_stop(void) { wd_stops++; }
int fw_hw_reboot_flash_update(uint32_t off, uint32_t ms) { reboots++; reboot_off = off; reboot_ms = ms; return 0; }

#define SLOT_BOOTS(s) (1 << (s))
// Which slots an ordinary power-on can boot (bit 0 A, bit 1 B): those whose first 4 KB holds an IMAGE_DEF that is no
// TBYB one. (Both: either may be picked; neither: the board would sit in BOOTSEL.)
static int bootable(void) {
    int m = 0;
    for (int s = 0; s < 2; s++) {
        int32_t t = fw_image_type(fw_slot_off(s), FW_STAGE_LEN, NULL);
        if (t >= 0 && !(t & FW_TYPE_TBYB)) m |= SLOT_BOOTS(s);
    }
    return m;
}
// A flash-update reboot into slot s: it boots if it holds an IMAGE_DEF (a TBYB one on trial).
static bool update_boots(int s) { return fw_image_type(fw_slot_off(s), FW_STAGE_LEN, NULL) >= 0; }

// ---- images: an IMAGE_DEF at 0x138 as the SDK's crt0 puts it (marker, IMAGE_TYPE, LAST, link, end marker)

#define IMG_TYPE 0x1021u   // EXE | ARM | RP2350, as romserve's
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void make_image(uint8_t *b, uint32_t size, bool tbyb, unsigned seed) {
    uint32_t x = seed * 2654435761u + 1;
    for (uint32_t i = 0; i < size; i++) { x = x * 1103515245u + 12345u; b[i] = (uint8_t)(x >> 16); }
    for (uint32_t i = 0; i + 4 <= size; i += 4)   // no stray block markers in the noise
        if (b[i] == 0xd3 && b[i + 1] == 0xde) b[i] = 0;
    wr32(b + 0x138, FW_BLOCK_START);
    wr32(b + 0x13c, 0x42 | 1u << 8 | (IMG_TYPE | (tbyb ? FW_TYPE_TBYB : 0)) << 16);
    wr32(b + 0x140, 0x1ff);
    wr32(b + 0x144, 0);
    wr32(b + 0x148, FW_BLOCK_END);
}
// Puts an image straight into a slot (what swd.sh install or an earlier update left).
static void put_slot(int s, const uint8_t *b, uint32_t size) {
    uint32_t off = fw_slot_off(s);
    flash_range_erase(off, FW_SLOT_LEN);
    uint8_t pg[FLASH_PAGE_SIZE];
    for (uint32_t p = 0; p < size; p += FLASH_PAGE_SIZE) {
        memset(pg, 0xff, sizeof pg);
        memcpy(pg, b + p, size - p < FLASH_PAGE_SIZE ? size - p : FLASH_PAGE_SIZE);
        flash_range_program(off + p, pg, FLASH_PAGE_SIZE);
    }
}
static bool slot_is(int s, const uint8_t *b, uint32_t size) { return !memcmp(wifirom_sim_flash + fw_slot_off(s), b, size); }

// ---- the link, as the main board drives it (test_menu_run.c's link_call)

static romswitch_t sw;
static link_buf_t lb;
static fw_slot_t fw;

static int link_call(const uint8_t *req, uint32_t n, uint32_t *plen) {
    memcpy(lb.rx, req, n);
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - n;
    link_poll();
    if (!link_stub_ready) return -1;
    uint32_t len = lb.tx[0] | lb.tx[1] << 8;
    int st = lb.tx[3];
    if (plen) *plen = len - 2;
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - (2 + len);
    link_poll();   // the answer read: idle again (and FW_BOOT's reboot)
    CHECK(!link_stub_ready);
    return st;
}
static int call0(uint8_t cmd) { return link_call(&cmd, 1, NULL); }

static uint8_t req[LINK_RX_MAX];
static int fw_begin(uint32_t size, const uint8_t sha[32]) {
    req[0] = 0x13; wr32(req + 1, size); memcpy(req + 5, sha, 32);
    return link_call(req, 37, NULL);
}
static int fw_data(uint32_t pos, const uint8_t *d, uint32_t n) {
    req[0] = 0x14; wr32(req + 1, pos); memcpy(req + 5, d, n);
    return link_call(req, 5 + n, NULL);
}
// The whole upload in frames of `chunk` bytes; the first status that isn't OK, else FW_END's.
static int upload(const uint8_t *b, uint32_t size, const uint8_t sha[32], uint32_t chunk) {
    int st = fw_begin(size, sha);
    for (uint32_t p = 0; st == 0 && p < size; p += chunk) st = fw_data(p, b + p, size - p < chunk ? size - p : chunk);
    return st ? st : call0(0x15);
}
static void sha_of(const uint8_t *b, uint32_t n, uint8_t out[32]) { fw_sha256_t s; fw_sha256_init(&s); fw_sha256_update(&s, b, n); fw_sha256_final(&s, out); }

// A board with slot A running (an ordinary, bought image), a ROM store with nothing in it, the link up.
#define OLD_SIZE 9000u
#define NEW_SIZE 21000u   // across the stage's 4 KB and several slot sectors
static uint8_t old_img[OLD_SIZE], new_img[NEW_SIZE], new_sha[32];
static void boot(int partition, bool pending) {
    memset(&sw, 0, sizeof sw);
    romswitch_init(&sw);
    link_init(&lb, &sw);
    wd_starts = wd_feeds = wd_stops = reboots = 0;
    reboot_off = 0;
    fw_slot_init(&fw, partition, pending);
    link_fw_init(&fw);
}
static void setup(void) {
    host_reset_flash();
    make_image(old_img, OLD_SIZE, false, 1);   // the first install: not TBYB
    make_image(new_img, NEW_SIZE, true, 2);    // an update: TBYB
    sha_of(new_img, NEW_SIZE, new_sha);
    put_slot(0, old_img, OLD_SIZE);
    boot(0, false);
}
// HELLO's fw byte (proto 6): bits 0-1 the slot (3 none), bit 2 on trial, bit 3 an image waiting; proto 7: bit 4 staged,
// bit 5 the staged one reverted.
static uint8_t hello_fw(void) { uint32_t n; CHECK(link_call((uint8_t[]){0x01}, 1, &n) == 0); return lb.tx[4 + n - 1]; }
static uint8_t hello_slot(void) { return hello_fw() & 3; }
static uint8_t hello_flags(void) { return hello_fw() >> 2; }   // bit 0 trial, bit 1 waiting, bit 2 staged, bit 3 reverted
#define F_TRIAL 1
#define F_READY 2
#define F_STAGED 4
#define F_REVERTED 8

// ---- tests

static void t_sha256(void) {
    uint8_t h[32];
    static const uint8_t abc[32] = {0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea, 0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
                                    0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c, 0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad};
    static const uint8_t empty[32] = {0xe3, 0xb0, 0xc4, 0x42, 0x98, 0xfc, 0x1c, 0x14, 0x9a, 0xfb, 0xf4, 0xc8, 0x99, 0x6f, 0xb9, 0x24,
                                      0x27, 0xae, 0x41, 0xe4, 0x64, 0x9b, 0x93, 0x4c, 0xa4, 0x95, 0x99, 0x1b, 0x78, 0x52, 0xb8, 0x55};
    static const uint8_t two[32] = {0x24, 0x8d, 0x6a, 0x61, 0xd2, 0x06, 0x38, 0xb8, 0xe5, 0xc0, 0x26, 0x93, 0x0c, 0x3e, 0x60, 0x39,
                                    0xa3, 0x3c, 0xe4, 0x59, 0x64, 0xff, 0x21, 0x67, 0xf6, 0xec, 0xed, 0xd4, 0x19, 0xdb, 0x06, 0xc1};
    static const uint8_t mil[32] = {0xcd, 0xc7, 0x6e, 0x5c, 0x99, 0x14, 0xfb, 0x92, 0x81, 0xa1, 0xc7, 0xe2, 0x84, 0xd7, 0x3e, 0x67,
                                    0xf1, 0x80, 0x9a, 0x48, 0xa4, 0x97, 0x20, 0x0e, 0x04, 0x6d, 0x39, 0xcc, 0xc7, 0x11, 0x2c, 0xd0};
    sha_of((const uint8_t *)"abc", 3, h);
    CHECK(!memcmp(h, abc, 32));
    sha_of(NULL, 0, h);
    CHECK(!memcmp(h, empty, 32));
    const char *m = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";   // 56 bytes: padding into a second block
    sha_of((const uint8_t *)m, strlen(m), h);
    CHECK(!memcmp(h, two, 32));
    fw_sha256_t s;   // a million 'a', fed in odd pieces
    fw_sha256_init(&s);
    uint8_t a[997];
    memset(a, 'a', sizeof a);
    for (uint32_t left = 1000000; left;) { uint32_t k = left < sizeof a ? left : sizeof a; fw_sha256_update(&s, a, k); left -= k; }
    fw_sha256_final(&s, h);
    CHECK(!memcmp(h, mil, 32));
}

// partitions.json says what fw_slot.h says: A at 32K, B at 512K, 480K each, below the menu config and settings.
static void t_partitions_json(void) {
    FILE *f = fopen("../../adapter/partitions.json", "r");
    CHECK(f != NULL);
    if (!f) return;
    char buf[4096];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    CHECK(strstr(buf, "\"name\": \"A\", \"id\": 0, \"start\": \"32K\", \"size\": \"480K\"") != NULL);
    CHECK(strstr(buf, "\"name\": \"B\", \"id\": 1, \"start\": \"512K\", \"size\": \"480K\"") != NULL);
    CHECK(strstr(buf, "\"unpartitioned\": { \"families\": [\"absolute\"], \"permissions\": { \"secure\": \"rw\", \"nonsecure\": \"rw\", \"bootloader\": \"rw\" } }") != NULL);
    CHECK(FW_SLOT_A == 32u * 1024 && FW_SLOT_B == 512u * 1024 && FW_SLOT_LEN == 480u * 1024);
    CHECK(FW_SLOT_A + FW_SLOT_LEN <= FW_SLOT_B && FW_SLOT_B + FW_SLOT_LEN <= 0xF8000u && 0xF8000u <= ROM_MENU_A);
    CHECK(FW_IMAGE_MAX == 0x77000u);   // flash_limit.ld's limit: 0x10000000 + FW_IMAGE_MAX
}

static void t_image_type(void) {
    host_reset_flash();
    make_image(new_img, NEW_SIZE, true, 3);
    put_slot(1, new_img, NEW_SIZE);
    uint32_t at = 0;
    CHECK(fw_image_type(FW_SLOT_B, FW_STAGE_LEN, &at) == (int32_t)(IMG_TYPE | FW_TYPE_TBYB) && at == FW_SLOT_B + 0x13c);
    make_image(old_img, OLD_SIZE, false, 4);
    put_slot(0, old_img, OLD_SIZE);
    CHECK(fw_image_type(FW_SLOT_A, FW_STAGE_LEN, NULL) == (int32_t)IMG_TYPE);
    uint8_t z[FLASH_PAGE_SIZE];   // the end marker gone: no block
    memset(z, 0xff, sizeof z);
    z[0x48] = 0;
    flash_range_program(FW_SLOT_A + 0x100, z, sizeof z);
    CHECK(fw_image_type(FW_SLOT_A, FW_STAGE_LEN, NULL) == -1);
    CHECK(fw_image_type(FW_SLOT_A + FW_SLOT_LEN - FW_STAGE_LEN, FW_STAGE_LEN, NULL) == -1);   // erased
}

// HELLO: proto 7; every field before as in proto 5 (same offsets); after the want, the slot and the fw flags.
static void t_hello(void) {
    setup();
    uint32_t n;
    CHECK(link_call((uint8_t[]){0x01}, 1, &n) == 0);
    const uint8_t *h = lb.tx + 4;
    CHECK(h[0] == 7 && h[1] == ROM_ROLE_16 && h[2] == 0 && (int8_t)h[3] == -1 && (int8_t)h[4] == -1 && h[5] == ROMSWITCH_IDLE);
    CHECK(!memcmp(h + 26, "romserve ", 9));
    size_t fl = strlen((const char *)h + 26);
    CHECK(n == 26 + fl + 1 + 1 + 1);           // fw string, NUL, want kind 0, the fw byte: 2 after the NUL, never 8
    CHECK(h[26 + fl + 1] == 0);                // no want
    CHECK(h[n - 1] == 0);                      // slot A, not on trial, nothing waiting
    boot(-1, false);                           // unpartitioned: slot 3 (none); FW_* unknown (needs an SWD install)
    CHECK(hello_slot() == 3 && hello_fw() == 3);
    CHECK(fw_begin(NEW_SIZE, new_sha) == 1 && call0(0x14) == 1 && call0(0x15) == 1 && call0(0x16) == 1);
    link_init(&lb, &sw);                       // no slots given at all (the WinUAE model, older tests): the same
    CHECK(hello_fw() == 3);
    CHECK(fw_begin(NEW_SIZE, new_sha) == 1 && call0(0x16) == 1);
}

// The whole update: upload into B, FW_END checks it, FW_BOOT answers and then reboots into B on trial; the trial's
// HELLO buys it; from then on B boots on every power-on and A is gone.
static void t_update_then_buy(void) {
    setup();
    CHECK(bootable() == SLOT_BOOTS(0));
    CHECK(call0(0x16) == 5);                                 // FW_BOOT before any upload: out of order
    CHECK(fw_begin(NEW_SIZE, new_sha) == 0 && lb.tx[4] == 1);   // into slot B
    CHECK(call0(0x16) == 5);                                 // FW_BOOT with the upload open
    for (uint32_t p = 0; p < NEW_SIZE; p += 1000) CHECK(fw_data(p, new_img + p, NEW_SIZE - p < 1000 ? NEW_SIZE - p : 1000) == 0);
    CHECK(bootable() == SLOT_BOOTS(0) && !update_boots(1));  // nothing in B's first sector until FW_END
    CHECK(call0(0x15) == 0);
    CHECK(slot_is(1, new_img, NEW_SIZE) && slot_is(0, old_img, OLD_SIZE));
    CHECK(bootable() == SLOT_BOOTS(0) && update_boots(1));   // B: only by a flash-update reboot (TBYB)
    CHECK(hello_flags() == (F_READY | F_STAGED));            // ready to boot, and staged for the next power-on
    CHECK(call0(0x16) == 0 && reboots == 1 && reboot_off == FW_SLOT_B);   // answered, then rebooted
    // The trial boot: B, buy pending.
    boot(1, true);
    CHECK(fw.trial && wd_starts == 1 && hello_slot() == 1);
    CHECK(hello_flags() == 1);                               // on trial
    CHECK(fw_begin(NEW_SIZE, new_sha) == 7);                 // the idle slot is the one to go back to: BUSY
    uint8_t wb[9] = {0x10};                                  // a ROM upload left open (its page buffer busy) ...
    wr32(wb + 1, 256 * 1024); wr32(wb + 5, 0x12345678);
    CHECK(link_call(wb, 9, NULL) == 0 && lb.writing);
    fw_slot_poll(&fw, 101, true);                            // ... doesn't hold the buy off: it has its own page
    CHECK(!fw.trial && wd_stops == 1 && wd_feeds == 1);
    CHECK(lb.writing);                                       // (and the ROM upload is untouched)
    boot(1, false);
    CHECK(fw_image_type(FW_SLOT_B, FW_STAGE_LEN, NULL) == (int32_t)IMG_TYPE);   // the flag cleared, nothing else changed
    uint8_t want[NEW_SIZE];
    memcpy(want, new_img, NEW_SIZE);
    want[0x13f] &= 0x7f;
    CHECK(slot_is(1, want, NEW_SIZE));
    CHECK(bootable() == SLOT_BOOTS(1) && !update_boots(0));  // B on every power-on; A's first sector erased
    CHECK(hello_flags() == 0);
    int feeds = wd_feeds;
    fw_slot_poll(&fw, 200, true);
    fw_slot_feed(&fw);
    CHECK(wd_feeds == feeds);                                // bought: the watchdog is off, nothing feeds it
    // The next update goes to A (the idle one now).
    make_image(new_img, NEW_SIZE, true, 5);
    sha_of(new_img, NEW_SIZE, new_sha);
    CHECK(fw_begin(NEW_SIZE, new_sha) == 0 && lb.tx[4] == 0);
    CHECK(upload(new_img, NEW_SIZE, new_sha, 1024) == 0 && slot_is(0, new_img, NEW_SIZE) && slot_is(1, want, NEW_SIZE));
}

// A trial with no main board: it buys after 60 s of serving ROM reads (not counting time without an image); until
// then it is fed; a trial whose image is not a TBYB one any more (bought already) is no trial.
static void t_trial_60s_and_feeding(void) {
    setup();
    make_image(new_img, NEW_SIZE, true, 6);
    put_slot(1, new_img, NEW_SIZE);
    boot(1, true);
    CHECK(fw.trial && wd_starts == 1);
    for (uint32_t t = 0; t < 30000; t += 500) fw_slot_poll(&fw, t, false);   // no image served: no clock
    CHECK(fw.trial);
    fw_slot_poll(&fw, 30000, true);
    fw_slot_poll(&fw, 30000 + FW_TRIAL_BUY_MS - 1, true);
    CHECK(fw.trial && wd_feeds == 62);
    fw_slot_feed(&fw);   // romswitch's follow loop feeds it too
    CHECK(wd_feeds == 63);
    fw_slot_poll(&fw, 30000 + FW_TRIAL_BUY_MS, true);
    CHECK(!fw.trial && bootable() == SLOT_BOOTS(1));
    boot(1, true);   // a flash-update boot of a slot already bought: no trial, no watchdog
    CHECK(!fw.trial && wd_starts == 0);
    boot(1, false);
    CHECK(!fw.trial && wd_starts == 0 && hello_flags() == 0);
}

// A buy that can't happen (the image's block is damaged): the watchdog is no longer fed, so the old slot comes back.
static void t_buy_fails_reverts(void) {
    setup();
    make_image(new_img, NEW_SIZE, true, 7);
    put_slot(1, new_img, NEW_SIZE);
    boot(1, true);
    uint8_t z[FLASH_PAGE_SIZE];
    memset(z, 0xff, sizeof z);
    z[0x48] = 0;   // the end marker
    flash_range_program(FW_SLOT_B + 0x100, z, sizeof z);
    CHECK(call0(0x01) == 0);
    fw_slot_poll(&fw, 10, true);
    CHECK(fw.trial && fw.reverting);
    int feeds = wd_feeds;
    fw_slot_poll(&fw, 20, true);
    fw_slot_feed(&fw);
    CHECK(wd_feeds == feeds && wd_stops == 0);
    CHECK(slot_is(0, old_img, OLD_SIZE) && bootable() == SLOT_BOOTS(0));
}

// FW_END's checks: a wrong SHA-256 (4), a non-TBYB image (2): the slot stays empty, FW_BOOT refused (5). Frames out of
// order or too long (2), FW_DATA/END without FW_BEGIN (5), size 0 (2), too big (3).
static void t_end_checks_and_args(void) {
    setup();
    uint8_t bad[32];
    memcpy(bad, new_sha, 32);
    bad[7] ^= 1;
    CHECK(upload(new_img, NEW_SIZE, bad, 1024) == 4);
    CHECK(!update_boots(1) && bootable() == SLOT_BOOTS(0) && call0(0x16) == 5 && call0(0x15) == 5);
    uint8_t plain[NEW_SIZE], psha[32];
    make_image(plain, NEW_SIZE, false, 8);
    sha_of(plain, NEW_SIZE, psha);
    CHECK(upload(plain, NEW_SIZE, psha, 1024) == 2);
    CHECK(!update_boots(1) && bootable() == SLOT_BOOTS(0) && call0(0x16) == 5);
    CHECK(fw_data(0, new_img, 16) == 5);                     // no upload open
    CHECK(fw_begin(0, new_sha) == 2 && fw_begin(FW_IMAGE_MAX + 4, new_sha) == 3);
    CHECK(link_call((uint8_t[]){0x13, 1, 0, 0, 0}, 5, NULL) == 2);   // no sha
    CHECK(fw_begin(NEW_SIZE, new_sha) == 0);
    CHECK(fw_data(4, new_img + 4, 16) == 2);                 // not at the stream's position
    CHECK(fw_data(0, new_img, 1024) == 0 && call0(0x15) == 5);   // FW_END before the last byte: out of order
    CHECK(upload(new_img, NEW_SIZE, new_sha, 1024) == 0 && hello_flags() == (F_READY | F_STAGED));   // a new FW_BEGIN starts over
    CHECK(fw_begin(NEW_SIZE, new_sha) == 0 && hello_flags() == 0);   // ... and the image waiting is gone with it
    CHECK(call0(0x16) == 5 && !update_boots(1));
    // An image of the largest size fits, the stage included.
    static uint8_t big[FW_IMAGE_MAX], bsha[32];
    make_image(big, FW_IMAGE_MAX, true, 9);
    sha_of(big, FW_IMAGE_MAX, bsha);
    CHECK(upload(big, FW_IMAGE_MAX, bsha, 1024) == 0 && slot_is(1, big, FW_IMAGE_MAX) && slot_is(0, old_img, OLD_SIZE));
    CHECK(fw_slot_off(1) + FW_SLOT_LEN <= ROM_MENU_A);
}

// FW_BEGIN drops a ROM upload left open (proto 7: it used to answer BUSY until a reset); WRITE_BEGIN drops an open
// firmware upload; and both, and every FW_*, are BUSY while the banner (or the menu) is up: the menu's fetch, the one
// open ROM upload that matters, is never dropped.
static void t_rom_upload_and_busy(void) {
    setup();
    uint8_t wb[10] = {0x10};
    wr32(wb + 1, 256 * 1024); wr32(wb + 5, 0x12345678);
    CHECK(link_call(wb, 9, NULL) == 0);                      // a ROM upload open
    uint8_t wd0[5 + 16] = {0x11};
    wr32(wd0 + 1, 0);
    CHECK(link_call(wd0, sizeof wd0, NULL) == 0 && lb.writing);   // part of it in, then nothing more (left open)
    sw.phase = ROMSWITCH_MENU;                               // the menu up: BUSY, the upload kept
    CHECK(fw_begin(NEW_SIZE, new_sha) == 7 && lb.writing);
    sw.phase = ROMSWITCH_IDLE;
    CHECK(fw_begin(NEW_SIZE, new_sha) == 0 && !lb.writing);  // dropped: the firmware upload starts
    wr32(wd0 + 1, 16);
    CHECK(link_call(wd0, sizeof wd0, NULL) == 5);            // the ROM upload is gone: out of order
    uint8_t we[1] = {0x12};
    CHECK(link_call(we, 1, NULL) == 5);
    CHECK(upload(new_img, NEW_SIZE, new_sha, 1024) == 0 && slot_is(1, new_img, NEW_SIZE));
    CHECK(fw_begin(NEW_SIZE, new_sha) == 0 && fw_data(0, new_img, 1024) == 0);
    CHECK(link_call(wb, 9, NULL) == 0);                      // a ROM upload: the firmware upload is dropped
    CHECK(fw_data(1024, new_img + 1024, 1024) == 5 && call0(0x15) == 5 && !update_boots(1));
    uint8_t wd[5 + 16] = {0x11};                             // the ROM upload goes on as ever
    wr32(wd + 1, 0);
    CHECK(link_call(wd, sizeof wd, NULL) == 0 && lb.w_pos == 16);
    boot(0, false);
    CHECK(upload(new_img, NEW_SIZE, new_sha, 1024) == 0);
    sw.phase = ROMSWITCH_SHOWING;                            // the banner shows: BUSY, nothing changes
    CHECK(fw_begin(NEW_SIZE, new_sha) == 7 && fw_data(0, new_img, 16) == 7 && call0(0x15) == 7 && call0(0x16) == 7);
    CHECK(reboots == 0 && update_boots(1) && hello_flags() == (F_READY | F_STAGED));
    sw.phase = ROMSWITCH_MENU;
    CHECK(fw_begin(NEW_SIZE, new_sha) == 7 && call0(0x16) == 7 && call0(0x17) == 7 && hello_flags() == (F_READY | F_STAGED));
    sw.phase = ROMSWITCH_IDLE;
    CHECK(call0(0x16) == 0 && reboots == 1 && reboot_off == FW_SLOT_B);
}

// FW_BOOT whose answer is never read: the reboot comes FW_BOOT_WAIT_MS later from the main loop.
static void t_boot_answer_unread(void) {
    setup();
    CHECK(upload(new_img, NEW_SIZE, new_sha, 1024) == 0);
    lb.rx[0] = 0x16;
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - 1;
    link_poll();
    CHECK(link_stub_ready && lb.tx[3] == 0 && reboots == 0);
    fw.boot_req_ms = 1000;
    fw_slot_poll(&fw, 1000 + FW_BOOT_WAIT_MS - 1, true);
    CHECK(reboots == 0);
    fw_slot_poll(&fw, 1000 + FW_BOOT_WAIT_MS, true);
    CHECK(reboots == 1 && reboot_off == FW_SLOT_B);
}

// A power cut at every flash operation of an upload: the old firmware boots every time, untouched, and nothing in B can
// be booted by an ordinary power-on. A cut in the first-sector copy at FW_END may leave a partial TBYB image: harmless.
static void t_cut_upload(void) {
    setup();
    flash_host_cut_after(0, 0);
    CHECK(upload(new_img, NEW_SIZE, new_sha, 1024) == 0);
    int ops = flash_host_ops();
    CHECK(ops > 10);
    for (int k = 1; k <= ops; k++)
        for (size_t tear = 0; tear <= 4096; tear += 2048 - 1) {   // nothing, part of a page, a whole page or more
            setup();
            flash_host_cut_after(k, tear);
            if (!setjmp(flash_host_cut_jmp)) {
                upload(new_img, NEW_SIZE, new_sha, 1024);
                CHECK(0);   // (the cut always comes)
            }
            flash_host_cut_after(0, 0);
            CHECK(bootable() == SLOT_BOOTS(0) && slot_is(0, old_img, OLD_SIZE));
            boot(0, false);   // the adapter restarts on A (a power-on): it takes B only if B is the whole new image
            uint8_t pg[FLASH_PAGE_SIZE];
            fw.reset = FW_RESET_POWER_ON;
            if (fw_slot_at_boot(&fw, pg)) CHECK(slot_is(1, new_img, NEW_SIZE) && reboot_off == FW_SLOT_B);
            boot(0, false);   // an upload from scratch works
            CHECK(upload(new_img, NEW_SIZE, new_sha, 1024) == 0 && slot_is(1, new_img, NEW_SIZE));
        }
}

// Tear lengths for the cut sweeps: every byte up to past the IMAGE_DEF block (0x138-0x14b: for a page program the tear
// counts from the page's start, 0x100, for an erase from the sector's), then whole pages up to the sector.
static size_t next_tear(size_t t) { return t < 0x200 ? t + 1 : t + FLASH_PAGE_SIZE; }

// Every slot an ordinary power-on could boot holds a whole image (a or b as given, NULL: none may boot from it): never a
// half-erased one whose IMAGE_DEF survived (no hash: the boot ROM would start it and fault at every power-on).
static bool boots_only_whole(const uint8_t *a, uint32_t na, const uint8_t *b, uint32_t nb) {
    int m = bootable();
    if (m & SLOT_BOOTS(0) && !(a && slot_is(0, a, na))) return false;
    if (m & SLOT_BOOTS(1) && !(b && slot_is(1, b, nb))) return false;
    return m != 0;
}

// A power cut at every flash operation of the buy (the flag's program; the old slot's invalidating program; its erase),
// torn at every length up to past the IMAGE_DEF (next_tear; it is at 0x138): some slot always boots by
// itself, and only a whole image: the old one until the flag is cleared, then the new one, the old one as well only
// while it is untouched.
static void t_cut_buy(void) {
    uint8_t bought[NEW_SIZE];
    for (int k = 1; k <= 3; k++)
        for (size_t tear = 0; tear <= 4096; tear = next_tear(tear)) {
            setup();
            put_slot(1, new_img, NEW_SIZE);
            boot(1, true);
            CHECK(call0(0x01) == 0);
            flash_host_cut_after(k, tear);
            if (!setjmp(flash_host_cut_jmp)) {
                fw_slot_poll(&fw, 10, true);
                CHECK(0);
            }
            flash_host_cut_after(0, 0);
            memcpy(bought, new_img, NEW_SIZE);
            bought[0x13f] &= 0x7f;
            CHECK(boots_only_whole(old_img, OLD_SIZE, bought, NEW_SIZE));
            if (k == 1) CHECK(bootable() & SLOT_BOOTS(0));   // the flag's program cut: A is whole
            else CHECK(bootable() & SLOT_BOOTS(1));          // the flag cleared: B boots
            boot(1, true);                          // the next boot: a trial again if the flag held; it buys
            if (fw.trial) { CHECK(call0(0x01) == 0); fw_slot_poll(&fw, 10, true); }
            CHECK(!fw.trial);
        }
}

// FW_BEGIN over an idle slot holding a PLAIN image (a cut between the buy's two steps left both slots plain, and the
// board came up on B): a cut at each of its flash operations, at every tear length (next_tear), leaves B booting and A either
// whole or no image at all.
static void t_cut_begin_over_plain(void) {
    uint8_t plain[NEW_SIZE];
    make_image(plain, NEW_SIZE, false, 10);
    for (int k = 1; k <= 3; k++)   // the invalidating program, the first sector's erase, the stage's erase
        for (size_t tear = 0; tear <= 4096; tear = next_tear(tear)) {
            setup();
            put_slot(1, plain, NEW_SIZE);
            boot(1, false);
            flash_host_cut_after(k, tear);
            if (!setjmp(flash_host_cut_jmp)) {
                fw_begin(NEW_SIZE, new_sha);
                CHECK(0);
            }
            flash_host_cut_after(0, 0);
            CHECK(boots_only_whole(old_img, OLD_SIZE, plain, NEW_SIZE) && (bootable() & SLOT_BOOTS(1)));
            if (k > 1) CHECK(!(bootable() & SLOT_BOOTS(0)));   // invalidated: A holds no image any more
        }
}

static int s_info_tries;   // the last FW_INFO's attempts used
// The adapter booting by reset kind (FW_RESET_*): fw_slot_at_boot's decision, as the first lines of main make it.
static bool at_boot(uint8_t kind) {
    uint8_t pg[FLASH_PAGE_SIZE];
    fw.reset = kind;
    return fw_slot_at_boot(&fw, pg);
}
static int fw_info(uint32_t *size, uint8_t sha[32]) {
    uint32_t n;
    CHECK(link_call((uint8_t[]){0x17}, 1, &n) == 0 && n == 38);
    const uint8_t *a = lb.tx + 4;
    *size = a[1] | a[2] << 8 | a[3] << 16 | (uint32_t)a[4] << 24;
    memcpy(sha, a + 5, 32);
    s_info_tries = a[37];
    return a[0];
}

// Staged (proto 7): FW_END stages the image; at the next POWER-ON the adapter reboots into it on trial before it
// serves (fw_slot_at_boot, 1 ms); a RUN or debugger reset (OTHER) never does; the trial's HELLO buys it.
static void t_staged_power_on(void) {
    setup();
    uint32_t size;
    uint8_t sha[32];
    CHECK(fw_info(&size, sha) == FW_STAGE_NONE && size == 0);
    CHECK(upload(new_img, NEW_SIZE, new_sha, 1024) == 0);
    CHECK(fw_info(&size, sha) == FW_STAGE_STAGED && size == NEW_SIZE && !memcmp(sha, new_sha, 32) && s_info_tries == 0);
    CHECK(slot_is(1, new_img, NEW_SIZE) && bootable() == SLOT_BOOTS(0));   // the marker took the stage, not the image
    boot(0, false);   // a reset that isn't a power-on: the old firmware serves on, staged kept
    CHECK(!at_boot(FW_RESET_OTHER) && reboots == 0 && hello_flags() == F_STAGED);
    boot(0, false);   // a watchdog reset with nothing tried yet: nothing either
    CHECK(!at_boot(FW_RESET_WATCHDOG) && reboots == 0 && fw.stage == FW_STAGE_STAGED);
    boot(0, false);   // the power-on
    CHECK(at_boot(FW_RESET_POWER_ON) && reboots == 1 && reboot_off == FW_SLOT_B && reboot_ms == 1);
    boot(1, true);    // the trial (the boot ROM's flash-update boot)
    CHECK(fw.trial && fw.stage == FW_STAGE_NONE && !at_boot(FW_RESET_POWER_ON));   // (a trial never switches)
    CHECK(call0(0x01) == 0);
    fw_slot_poll(&fw, 10, true);
    CHECK(!fw.trial && bootable() == SLOT_BOOTS(1));
    boot(1, false);   // every power-on from now: B, nothing staged
    CHECK(fw.stage == FW_STAGE_NONE && !at_boot(FW_RESET_POWER_ON) && reboots == 0 && hello_flags() == 0);
    CHECK(fw_info(&size, sha) == FW_STAGE_NONE);
}

// A try that crashed (the old image boots by the watchdog: the trial's timeout, the boot ROM's revert): failed for
// good, reported, never tried again (no loop at every power-on); the next FW_BEGIN clears it. FW_BOOT uses an attempt
// the same way, of an image staged in an earlier boot too (its RAM state gone).
static void t_staged_revert_no_loop(void) {
    setup();
    CHECK(upload(new_img, NEW_SIZE, new_sha, 1024) == 0);
    uint8_t sha[32];
    uint32_t size;
    boot(0, false);
    CHECK(at_boot(FW_RESET_POWER_ON) && reboots == 1);
    boot(0, false);   // the trial hung: the watchdog, the boot ROM back on A
    CHECK(!at_boot(FW_RESET_WATCHDOG) && fw.stage == FW_STAGE_REVERTED);
    for (int i = 0; i < 3; i++) {
        boot(0, false);
        CHECK(fw.stage == FW_STAGE_REVERTED && !at_boot(FW_RESET_POWER_ON) && reboots == 0);
    }
    CHECK(hello_flags() == F_REVERTED && fw_info(&size, sha) == FW_STAGE_REVERTED && !memcmp(sha, new_sha, 32));
    CHECK(call0(0x16) == 5);   // FW_BOOT: nothing staged to take
    CHECK(fw_begin(NEW_SIZE, new_sha) == 0 && hello_flags() == 0 && fw_info(&size, sha) == FW_STAGE_NONE);
    // FW_BOOT of an image staged in an earlier boot: accepted, an attempt used first; a crash: failed
    CHECK(upload(new_img, NEW_SIZE, new_sha, 1024) == 0);
    boot(0, false);
    CHECK(!fw.ready && fw.stage == FW_STAGE_STAGED);
    CHECK(call0(0x16) == 0 && reboots == 1 && reboot_off == FW_SLOT_B && reboot_ms == 10);
    boot(0, false);
    CHECK(fw_info(&size, sha) == FW_STAGE_STAGED && s_info_tries == 1);
    CHECK(!at_boot(FW_RESET_WATCHDOG) && fw.stage == FW_STAGE_REVERTED && !at_boot(FW_RESET_POWER_ON));
}

// A power-off while the new image's trial waits (the start-up check, the banner or the menu holding the adapter's main
// loop, a bouncing switch): the old image comes back by a POWER-ON, not the watchdog: tried again at this power-on, up
// to FW_MARK_TRIES times in all; then failed. A RUN reset between tries changes nothing.
static void t_power_cut_retries(void) {
    setup();
    CHECK(upload(new_img, NEW_SIZE, new_sha, 1024) == 0);
    uint32_t size;
    uint8_t sha[32];
    for (uint32_t k = 1; k <= FW_MARK_TRIES; k++) {
        boot(0, false);
        CHECK(fw.stage == FW_STAGE_STAGED);
        CHECK(at_boot(FW_RESET_POWER_ON) && reboots == 1);
        boot(0, false);   // the trial cut by a power-off (no buy): A again ...
        CHECK(fw_info(&size, sha) == (k < FW_MARK_TRIES ? FW_STAGE_STAGED : FW_STAGE_REVERTED) && s_info_tries == (int)k);
        CHECK(!at_boot(FW_RESET_OTHER) && reboots == 0);   // (a RUN reset: nothing)
    }
    boot(0, false);   // every attempt used: failed, never again
    CHECK(fw.stage == FW_STAGE_REVERTED && !at_boot(FW_RESET_POWER_ON) && reboots == 0 && hello_flags() == F_REVERTED);
    // a cut try, then the next one that keeps itself
    setup();
    CHECK(upload(new_img, NEW_SIZE, new_sha, 1024) == 0);
    boot(0, false);
    CHECK(at_boot(FW_RESET_POWER_ON));
    boot(0, false);
    CHECK(at_boot(FW_RESET_POWER_ON) && reboots == 1);
    boot(1, true);
    CHECK(call0(0x01) == 0);
    fw_slot_poll(&fw, 10, true);
    CHECK(!fw.trial && bootable() == SLOT_BOOTS(1));
}

// The buy from romswitch's follow loop (the banner armed, the menu): only once a HELLO proved the trial.
static void t_buy_early(void) {
    setup();
    put_slot(1, new_img, NEW_SIZE);
    boot(1, true);
    fw_slot_buy_early(&fw);
    CHECK(fw.trial);   // no HELLO yet
    CHECK(call0(0x01) == 0 && fw.trial && fw.hello);   // a HELLO answered from inside that loop: only the proof
    fw_slot_buy_early(&fw);
    CHECK(!fw.trial && bootable() == SLOT_BOOTS(1));
    fw_slot_buy_early(&fw);   // (nothing more)
    CHECK(!fw.trial);
}

// A power cut in each of the marker's programs (attempt 1, 2, 3, failed) at every tear length: A boots untouched, the
// image in B stays whole; each power-on after it takes at most one more attempt, so in all at most FW_MARK_TRIES
// switches: never a loop, never a switch to anything but the whole image.
static void t_cut_marks(void) {
    for (int c = 0; c <= (int)FW_MARK_TRIES; c++)   // c < TRIES: attempt c+1's program; c == TRIES: the failed word's
        for (size_t tear = 0; tear <= FLASH_PAGE_SIZE; tear += tear < 64 ? 1 : 16) {
            setup();
            CHECK(upload(new_img, NEW_SIZE, new_sha, 1024) == 0);
            int switches = 0, before = c < (int)FW_MARK_TRIES ? c : 1;   // attempts used before the cut one
            for (int k = 0; k < before; k++) { boot(0, false); switches += at_boot(FW_RESET_POWER_ON); }
            boot(0, false);
            uint8_t kind = c < (int)FW_MARK_TRIES ? FW_RESET_POWER_ON : FW_RESET_WATCHDOG;
            flash_host_cut_after(1, tear);
            if (!setjmp(flash_host_cut_jmp)) {
                fw.reset = kind;
                uint8_t pg[FLASH_PAGE_SIZE];
                fw_slot_at_boot(&fw, pg);
                CHECK(0);   // (the cut always comes)
            }
            flash_host_cut_after(0, 0);
            CHECK(bootable() == SLOT_BOOTS(0) && slot_is(0, old_img, OLD_SIZE) && slot_is(1, new_img, NEW_SIZE));
            for (int k = 0; k < 10; k++) {
                boot(0, false);
                CHECK(fw.stage == FW_STAGE_STAGED || fw.stage == FW_STAGE_REVERTED);
                bool sw_ = at_boot(FW_RESET_POWER_ON);
                if (sw_) CHECK(slot_is(1, new_img, NEW_SIZE) && reboot_off == FW_SLOT_B);
                switches += sw_;
            }
            CHECK(switches <= (int)FW_MARK_TRIES);
        }
}

int main(void) {
    static const harness_test_t tests[] = {
        {"fw: SHA-256 test vectors", t_sha256},
        {"fw: partitions.json matches fw_slot.h (A 32K, B 512K, 480K each, below the config)", t_partitions_json},
        {"fw: IMAGE_DEF's IMAGE_TYPE flags found (and not, in a broken block)", t_image_type},
        {"fw: HELLO proto 7, old fields unchanged, slot and flags after the want; no slots: unknown", t_hello},
        {"fw: upload into B, FW_BOOT reboots into it on trial, HELLO buys it (a ROM upload open or not), then A is idle", t_update_then_buy},
        {"fw: a trial buys after 60 s serving; fed until then; a bought image is no trial", t_trial_60s_and_feeding},
        {"fw: a buy that fails stops feeding the watchdog (the old slot comes back)", t_buy_fails_reverts},
        {"fw: FW_END's SHA-256 and TBYB checks; FW_BOOT refused before a good FW_END; bad frames", t_end_checks_and_args},
        {"fw: FW_BEGIN drops a ROM upload left open (BUSY under the menu: its fetch); WRITE_BEGIN drops FW; BUSY under the banner/menu", t_rom_upload_and_busy},
        {"fw: FW_BOOT's answer never read: it reboots 2 s later", t_boot_answer_unread},
        {"fw: a cut at every flash op of an upload leaves the old slot booting", t_cut_upload},
        {"fw: a cut at every flash op of the buy leaves a bootable slot, and only whole images bootable", t_cut_buy},
        {"fw: a cut in FW_BEGIN's erase of a plain idle image never leaves a startable half-image", t_cut_begin_over_plain},
        {"fw: staged by FW_END; a power-on switches to it before serving, a watchdog/RUN reset doesn't; the trial buys", t_staged_power_on},
        {"fw: a try that crashed (watchdog) fails for good, reported, never again; FW_BOOT uses an attempt", t_staged_revert_no_loop},
        {"fw: a power-off during the trial is tried again at the next power-on, at most 3 times; then failed", t_power_cut_retries},
        {"fw: the buy from the banner/menu loop, once a HELLO proved the trial", t_buy_early},
        {"fw: a cut in any marker program (attempts, failed) never loops and never switches to a half image", t_cut_marks},
    };
    return run_tests(tests, sizeof tests / sizeof tests[0]);
}
