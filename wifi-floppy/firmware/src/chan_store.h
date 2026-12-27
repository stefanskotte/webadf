#ifndef CHAN_STORE_H
#define CHAN_STORE_H
// The Wi-Fi channel each saved network was last joined on (operator 2026-12-27), so the join after a power-on looks
// there first instead of searching every channel (~0.65 s). Only ever a hint: net_join.c falls back to the full
// search when the network is not there. Its own flash sector (-11), so it can never touch the credentials; a torn or
// damaged record reads as "nothing remembered". Record shape and backings as key_store.c.
#include <stdbool.h>
#include <stdint.h>
#define CHAN_NETS 4   // CONFIG_NETS_MAX
typedef struct {
    uint32_t net[CHAN_NETS];   // the network, as the CRC-32 of its name; two names sharing one only cost a search
    uint8_t  ch[CHAN_NETS];    // 1..14; 0: a free entry. In the order they were added.
} chan_rec_t;
uint8_t chan_rec_get(const chan_rec_t *r, const char *ssid);              // 0: not remembered
// Joined `ssid` on `ch` with this signal: true if the record changed (so it needs storing).
// Only a good signal is remembered: with several access points under one name, the hint would otherwise bring the board
// back to a weak one for ever, where the full search picks the best. CHAN_RSSI_KEEP or better remembers; below
// CHAN_RSSI_DROP forgets; between, a record that agrees stays and one that does not is dropped (so a signal near
// one limit does not write flash at every power-on). A full record drops its oldest network.
#define CHAN_RSSI_KEEP (-70)
#define CHAN_RSSI_DROP (-76)
bool    chan_rec_learn(chan_rec_t *r, const char *ssid, uint8_t ch, int32_t rssi);
bool    chan_store_load(chan_rec_t *out);         // false: nothing valid stored, *out empty
bool    chan_store_save(const chan_rec_t *r);     // false on a flash error; WHEN is the caller's (drive_store_should_write)
#ifdef WFMF_HOST_TEST
void     chan_store_erase_for_test(void);
uint8_t *chan_store_page_for_test(int *len);
#endif
#endif
