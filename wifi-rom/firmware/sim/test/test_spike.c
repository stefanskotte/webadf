// SPIKE (boot menu phase 1): host test of the adapter's side of the chip RAM backup channel (spike.c),
// with a C model of banner/spike.S as the 68000 and a lossy model of the adapter's bus sampling.
// Run: make -C wifi-rom/firmware/sim/test
#include <stdlib.h>
#include <string.h>
#include "banner_layout.h"
#include "banner_rom.h"
#include "harness.h"
#include "rom_bus.h"
#include "spike.h"
#include "spike_layout.h"
#include "spike_rom.h"

static uint16_t table[ROM_TABLE_WORDS];
uint16_t *wifirom_sim_table = table;
int wifirom_sim_role_cache = -1;   // rom_store.c built with WIFIROM_SIM

#define P_IDX    (BANNER_PARAMS / 2)
#define BUF_IDX  (SPIKE_BUF / 2)
#define CHAN_IDX (SPIKE_CHAN / 2)

typedef struct {
    spike_t k;
    uint32_t us;
    unsigned miss_pct;    // the adapter's sampling misses this share of reads
    int corrupt_at;       // byte number whose first read hits the wrong channel word (-1: none)
    bool dead;            // the adapter never answers
    int reset_after;      // a reset stops the program after this many bytes sent (-1: never)
    bool twice;           // the adapter samples every read twice (a read outlasts a sample)
    int reset_in_show;    // reset while the pattern shows
    // the 68000's registers
    uint32_t n, retries, sum;
    bool gone;            // reset hit: the program stopped
} rig_t;

static uint8_t ram[SPIKE_LEN], orig[SPIKE_LEN];

static uint16_t ack(void) { return rom_table_get(P_IDX + SK_ACK / 2); }
static uint32_t get32(uint32_t off) { return (uint32_t)rom_table_get(P_IDX + off / 2) << 16 | rom_table_get(P_IDX + off / 2 + 1); }

static void bus_read(rig_t *r, uint32_t idx) {
    r->us += 2;
    if (r->dead || (unsigned)(rand() % 100) < r->miss_pct) return;
    spike_read(&r->k, idx, r->us);
    if (r->twice) spike_read(&r->k, idx, r->us);
}

// send of spike.S: true when acked, false on a timeout.
static bool send(rig_t *r, uint8_t b) {
    if (r->reset_after >= 0 && r->n == (uint32_t)r->reset_after) { r->gone = true; return false; }
    uint8_t wire = b;
    if ((int)r->n == r->corrupt_at) wire ^= 0x10;
    uint32_t idx = CHAN_IDX + ((r->n & 1) << 8 | wire);
    r->n++;
    for (int t = 0; t <= 0xffff; t++) {
        bus_read(r, idx);
        idx = CHAN_IDX + (((r->n - 1) & 1) << 8 | b);   // a corrupted read happens once
        if (ack() == (uint16_t)r->n) return true;
        r->retries++;
    }
    return false;
}

static uint16_t ram_w(uint32_t i) { return (uint16_t)(ram[2 * i] << 8 | ram[2 * i + 1]); }

// spike.S from its entry. Returns 'P'/'F' when it reported, 'H' when it handed back without touching RAM,
// 'X' when a reset stopped it.
static char run(rig_t *r) {
    r->n = 0; r->retries = 0; r->sum = 0; r->gone = false;
    bool after_confirm = false;
    if (rom_table_get(P_IDX + SK_STATUS / 2) == SPIKE_RESTORE) {
        r->sum = get32(SK_SUM);
        r->n = ack();
        after_confirm = true;
    } else {
        for (uint32_t i = 0; i < SPIKE_LEN / 2; i++) {
            uint16_t w = ram_w(i);
            r->sum = spike_sum_step(r->sum, w);
            if (!send(r, (uint8_t)(w >> 8)) || !send(r, (uint8_t)w)) return r->gone ? 'X' : 'H';
        }
        for (int i = 3; i >= 0; i--)
            if (!send(r, (uint8_t)(r->sum >> (8 * i)))) return r->gone ? 'X' : 'H';
        if (rom_table_get(P_IDX + SK_STATUS / 2) != SPIKE_OK || get32(SK_CNT) != SPIKE_LEN || get32(SK_SUM) != r->sum)
            return 'H';
        uint32_t p = 0xf0f0f0f0u;   // the pattern
        for (uint32_t i = 0; i < SPIKE_LEN; i += 4) {
            ram[i] = (uint8_t)(p >> 24); ram[i + 1] = (uint8_t)(p >> 16); ram[i + 2] = (uint8_t)(p >> 8); ram[i + 3] = (uint8_t)p;
            p = p << 1 | p >> 31;
        }
        if (r->reset_in_show) { r->reset_in_show = 0; r->gone = true; return 'X'; }
    }
    (void)after_confirm;
    r->reset_after = -1;   // (post-confirm sends carry on whatever the channel does)
    send(r, 'R');
    for (uint32_t i = 0; i < SPIKE_LEN / 2; i++) {
        uint16_t w = rom_table_get(BUF_IDX + i);
        ram[2 * i] = (uint8_t)(w >> 8); ram[2 * i + 1] = (uint8_t)w;
    }
    uint32_t s = 0, bad = 0;
    for (uint32_t i = 0; i < SPIKE_LEN / 2; i++) {
        if (ram_w(i) != rom_table_get(BUF_IDX + i)) bad++;
        s = spike_sum_step(s, ram_w(i));
    }
    char res = s == r->sum && !bad ? 'P' : 'F';
    uint32_t rt = r->retries;
    send(r, (uint8_t)res);
    for (int i = 3; i >= 0; i--) send(r, (uint8_t)(rt >> (8 * i)));
    send(r, (uint8_t)(bad >> 8)); send(r, (uint8_t)bad);
    return res;
}

static rig_t *fresh(unsigned seed) {
    static rig_t r;
    memset(&r, 0, sizeof r);
    memset(table, 0x5a, sizeof table);
    r.corrupt_at = -1;
    r.reset_after = -1;
    srand(seed);
    for (uint32_t i = 0; i < SPIKE_LEN; i++) orig[i] = ram[i] = (uint8_t)rand();
    spike_install(&r.k, 0);
    return &r;
}

static void t_install(void) {
    rig_t *r = fresh(1);
    for (int i = 0; i < 4; i++) CHECK(table[i] == spike_head[i]);
    CHECK(table[BANNER_MAGIC / 2] == BANNER_MARKER);   // hand_over relies on the banner's MAGIC and FINAL
    for (uint32_t i = 0; i < BANNER_FINAL_SIZE / 2; i++)
        CHECK(table[BANNER_FINAL / 2 + i] == banner_block[(BANNER_FINAL - BANNER_BLOCK) / 2 + i]);
    CHECK(ack() == 0 && rom_table_get(P_IDX + SK_STATUS / 2) == 0);
    CHECK(r->k.n == 0);
    CHECK(rom_table_get(P_IDX + SK_FLAGS / 2) == 0);
    spike_install(&r->k, SPIKE_FLAG_FILL);   // the FILL test's flag reaches the 68000, and survives a reset
    CHECK(rom_table_get(P_IDX + SK_FLAGS / 2) == SPIKE_FLAG_FILL && r->k.flags == SPIKE_FLAG_FILL);
    spike_reset(&r->k);
    CHECK(rom_table_get(P_IDX + SK_FLAGS / 2) == SPIKE_FLAG_FILL && r->k.flags == SPIKE_FLAG_FILL);
}

static void t_clean(void) {
    rig_t *r = fresh(2);
    CHECK(run(r) == 'P');
    CHECK(!memcmp(ram, orig, SPIKE_LEN));
    CHECK(r->k.status == SPIKE_ST_DONE && r->k.n == SPIKE_TOTAL && ack() == (uint16_t)SPIKE_TOTAL);
    CHECK(r->k.report[0] == 'P' && r->retries == 0);
    CHECK(r->k.t_start < r->k.t_confirm && r->k.t_confirm < r->k.t_restore && r->k.t_restore < r->k.t_done);
    spike_log(&r->k);
}

static void t_lossy(void) {   // the adapter misses most reads: only retries, never a wrong byte
    rig_t *r = fresh(3);
    r->miss_pct = 70;
    CHECK(run(r) == 'P');
    CHECK(!memcmp(ram, orig, SPIKE_LEN));
    CHECK(r->retries > SPIKE_LEN && r->k.dups == 0);
    spike_log(&r->k);
}

static void t_twice(void) {   // every read seen twice: the repeat is ignored (parity), bit-exact
    rig_t *r = fresh(8);
    r->twice = true;
    CHECK(run(r) == 'P');
    CHECK(!memcmp(ram, orig, SPIKE_LEN));
    CHECK(r->k.dups == SPIKE_TOTAL);
}

static void t_wrong_byte(void) {   // a byte taken wrong: the checksums disagree, RAM never written
    rig_t *r = fresh(4);
    r->corrupt_at = 1234;
    CHECK(run(r) == 'H');
    CHECK(!memcmp(ram, orig, SPIKE_LEN));
    CHECK(r->k.status == SPIKE_ST_BAD && rom_table_get(P_IDX + SK_STATUS / 2) == SPIKE_BAD);
}

static void t_dead(void) {   // no adapter answers: the first byte times out, RAM never written
    rig_t *r = fresh(5);
    r->dead = true;
    CHECK(run(r) == 'H');
    CHECK(!memcmp(ram, orig, SPIKE_LEN));
    CHECK(r->n == 1);
}

static void t_reset_in_backup(void) {   // a reset before the confirm: backed up again from scratch
    rig_t *r = fresh(6);
    r->reset_after = 5000;
    CHECK(run(r) == 'X');
    CHECK(!memcmp(ram, orig, SPIKE_LEN));
    spike_reset(&r->k);
    CHECK(ack() == 0 && r->k.n == 0 && r->k.status == SPIKE_ST_RECEIVING);
    r->reset_after = -1;
    CHECK(run(r) == 'P');
    CHECK(!memcmp(ram, orig, SPIKE_LEN));
}

static void t_reset_in_show(void) {   // a reset while the pattern shows: started again, it only restores
    rig_t *r = fresh(7);
    r->reset_in_show = 1;
    CHECK(run(r) == 'X');
    CHECK(memcmp(ram, orig, SPIKE_LEN) != 0);   // the pattern is in RAM
    spike_reset(&r->k);
    CHECK(rom_table_get(P_IDX + SK_STATUS / 2) == SPIKE_RESTORE && ack() == SPIKE_LEN + 4);
    CHECK(run(r) == 'P');
    CHECK(!memcmp(ram, orig, SPIKE_LEN));
    CHECK(r->k.status == SPIKE_ST_DONE);
}

int main(void) {
    static const harness_test_t tests[] = {
        {"spike: program installed, hand-over words as the banner's", t_install},
        {"spike: clean round trip is bit-exact", t_clean},
        {"spike: 70% of reads missed: retries only, bit-exact", t_lossy},
        {"spike: every read sampled twice: repeats ignored, bit-exact", t_twice},
        {"spike: a wrong byte is caught by the checksum, RAM untouched", t_wrong_byte},
        {"spike: no adapter: hands back, RAM untouched", t_dead},
        {"spike: reset during the backup: backs up again", t_reset_in_backup},
        {"spike: reset while shown: restores from the adapter's copy", t_reset_in_show},
    };
    return run_tests(tests, sizeof tests / sizeof tests[0]);
}
