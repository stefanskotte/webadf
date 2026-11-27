#include "spike.h"

#include <stdio.h>
#include <string.h>
#include "banner_layout.h"
#include "rom_bus.h"
#include "spike_layout.h"
#include "spike_rom.h"

#define P_IDX    (BANNER_PARAMS / 2)
#define BUF_IDX  (SPIKE_BUF / 2)
#define CHAN_IDX (SPIKE_CHAN / 2)

static void put32(uint32_t idx, uint32_t v) { rom_table_put(idx, (uint16_t)(v >> 16)); rom_table_put(idx + 1, (uint16_t)v); }

uint32_t spike_sum_step(uint32_t s, uint16_t w) { return ((s << 1) | (s >> 31)) + w; }

static void clear(spike_t *k) {
    memset(k, 0, sizeof *k);
    for (uint32_t i = 0; i < 6; i++) rom_table_put(P_IDX + i, 0);   // ACK, STATUS, CNT, SUM
}

void spike_install(spike_t *k) {
    for (uint32_t i = 0; i < 4; i++) rom_table_put(i, spike_head[i]);
    for (uint32_t i = 0; i < BANNER_BLOCK_SIZE / 2; i++) rom_table_put(BANNER_BLOCK / 2 + i, spike_block[i]);
    clear(k);
}

void spike_reset(spike_t *k) {
    if (k->status == SPIKE_ST_CONFIRMED) {
        // RAM may hold the pattern: the program, started again, restores from the copy it still finds here.
        k->n = SPIKE_LEN + 4;
        memset(k->report, 0, sizeof k->report);
        rom_table_put(P_IDX + SK_STATUS / 2, SPIKE_RESTORE);
        rom_table_put(P_IDX + SK_ACK / 2, (uint16_t)k->n);
    } else {
        uint8_t runs = k->runs;
        clear(k);   // not confirmed: RAM untouched, back it up again
        k->runs = runs;
    }
}

static void confirm(spike_t *k, uint32_t us) {
    bool ok = k->sum == k->cpu_sum;
    put32(P_IDX + SK_CNT / 2, SPIKE_LEN);
    put32(P_IDX + SK_SUM / 2, k->sum);
    rom_table_put(P_IDX + SK_STATUS / 2, ok ? SPIKE_OK : SPIKE_BAD);   // before the ACK: the 68000 reads it next
    k->status = ok ? SPIKE_ST_CONFIRMED : SPIKE_ST_BAD;
    k->t_confirm = us;
}

void spike_read(spike_t *k, uint32_t idx, uint32_t us) {
    if (idx < CHAN_IDX || idx >= CHAN_IDX + SPIKE_CHAN_WORDS) return;
    uint32_t off = idx - CHAN_IDX, b = off & 0xff;
    if ((off >> 8) != (k->n & 1) || k->n >= SPIKE_TOTAL || k->status == SPIKE_ST_BAD) { k->dups++; return; }
    uint32_t n = k->n;
    if (n < SPIKE_LEN) {
        if (n == 0) k->t_start = us;
        if (!(n & 1)) {
            k->hold = (uint16_t)(b << 8);
        } else {
            uint16_t w = (uint16_t)(k->hold | b);
            rom_table_put(BUF_IDX + n / 2, w);
            k->sum = spike_sum_step(k->sum, w);
        }
    } else if (n < SPIKE_LEN + 4) {
        k->cpu_sum = k->cpu_sum << 8 | b;
        if (n == SPIKE_LEN + 3) confirm(k, us);
    } else if (n == SPIKE_LEN + 4) {
        k->t_restore = us;   // 'R'
    } else {
        k->report[n - SPIKE_LEN - 5] = (uint8_t)b;
        if (n == SPIKE_TOTAL - 1) { k->t_done = us; k->status = SPIKE_ST_DONE; }
    }
    k->n = n + 1;
    rom_table_put(P_IDX + SK_ACK / 2, (uint16_t)k->n);
}

void spike_log(const spike_t *k) {
    const uint8_t *r = k->report;
    uint32_t retries = (uint32_t)r[1] << 24 | r[2] << 16 | r[3] << 8 | r[4], bad = (uint32_t)(r[5] << 8 | r[6]);
    uint32_t got = k->n < SPIKE_LEN ? k->n : SPIKE_LEN;
    printf("switch    spike: %lu of %u bytes, sum %08lx (68000 %08lx), %s\n", (unsigned long)got, SPIKE_LEN,
           (unsigned long)k->sum, (unsigned long)k->cpu_sum,
           k->status == SPIKE_ST_BAD ? "MISMATCH: not confirmed, RAM untouched"
           : k->status == SPIKE_ST_RECEIVING ? "NOT CONFIRMED (channel gave up), RAM untouched" : "confirmed");
    if (k->t_confirm)
        printf("switch    spike: backup %lu ms (%lu us/byte), shown+restore %lu ms, restore+verify %lu ms\n",
               (unsigned long)((k->t_confirm - k->t_start) / 1000),
               (unsigned long)((k->t_confirm - k->t_start) / (SPIKE_LEN + 4)),
               (unsigned long)((k->t_done - k->t_confirm) / 1000), (unsigned long)((k->t_done - k->t_restore) / 1000));
    if (k->status == SPIKE_ST_DONE)
        printf("switch    spike: %s, %lu mismatched words, 68000 retries %lu, adapter saw %lu repeat reads, %u run%s\n",
               r[0] == 'P' ? "PASS" : "FAIL", (unsigned long)bad, (unsigned long)retries, (unsigned long)k->dups, k->runs,
               k->runs == 1 ? "" : "s (a reset during it)");
}
