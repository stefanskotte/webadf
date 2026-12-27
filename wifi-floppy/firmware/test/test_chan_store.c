#include "harness.h"
#include "../src/chan_store.h"
#include "../src/config_store.h"
#include <string.h>

static void test_a_channel_is_remembered_per_network(void) {
    chan_rec_t r = {0};
    CHECK_EQ_INT(chan_rec_get(&r, "home"), 0);
    CHECK(chan_rec_learn(&r, "home", 11, -50), "new");
    CHECK(chan_rec_learn(&r, "phone", 6, -50), "new");
    CHECK_EQ_INT(chan_rec_get(&r, "home"), 11);
    CHECK_EQ_INT(chan_rec_get(&r, "phone"), 6);
    CHECK_EQ_INT(chan_rec_get(&r, "Home"), 0);
}
// Flash is written only when something changed: an ordinary power-on writes nothing.
static void test_only_a_change_needs_storing(void) {
    chan_rec_t r = {0};
    CHECK(chan_rec_learn(&r, "home", 11, -50), "first");
    CHECK(!chan_rec_learn(&r, "home", 11, -50), "the same");
    CHECK(chan_rec_learn(&r, "home", 1, -50), "the router moved");
    CHECK_EQ_INT(chan_rec_get(&r, "home"), 1);
    CHECK(!chan_rec_learn(&r, "home", 0, -50) && !chan_rec_learn(&r, "home", 15, -50), "not a 2.4 GHz channel");
    CHECK_EQ_INT(chan_rec_get(&r, "home"), 1);
}
// Two access points under one name: a weak one is never held on to.
static void test_a_weak_signal_is_not_remembered(void) {
    chan_rec_t r = {0};
    CHECK(!chan_rec_learn(&r, "home", 11, CHAN_RSSI_KEEP - 1), "weak and unknown: nothing");
    CHECK(chan_rec_learn(&r, "home", 11, CHAN_RSSI_KEEP), "good enough");
    CHECK(!chan_rec_learn(&r, "home", 11, CHAN_RSSI_DROP), "a little weaker: kept, no write");
    CHECK(chan_rec_learn(&r, "home", 11, CHAN_RSSI_DROP - 1), "weak: forgotten");
    CHECK_EQ_INT(chan_rec_get(&r, "home"), 0);
    CHECK(!chan_rec_learn(&r, "home", 11, -90), "forgotten once");
    chan_rec_learn(&r, "home", 11, -50);
    CHECK(chan_rec_learn(&r, "home", 6, CHAN_RSSI_KEEP - 1), "elsewhere now, not good: the old one is wrong");
    CHECK_EQ_INT(chan_rec_get(&r, "home"), 0);
}
static void test_forgetting_one_keeps_the_others_in_order(void) {
    chan_rec_t r = {0};
    const char *n[] = { "a", "b", "c", "d" };
    for (int i = 0; i < 4; i++) chan_rec_learn(&r, n[i], (uint8_t)(i + 1), -50);
    chan_rec_learn(&r, "b", 2, -90);
    chan_rec_learn(&r, "e", 5, -50);
    CHECK_EQ_INT(chan_rec_get(&r, "a"), 1);
    chan_rec_learn(&r, "f", 6, -50);   // full again: the oldest, a, goes
    CHECK_EQ_INT(chan_rec_get(&r, "a"), 0);
    CHECK(chan_rec_get(&r, "c") == 3 && chan_rec_get(&r, "d") == 4 && chan_rec_get(&r, "e") == 5 && chan_rec_get(&r, "f") == 6, "the rest");
}
static void test_a_full_record_drops_the_oldest(void) {
    CHECK_EQ_INT(CHAN_NETS, CONFIG_NETS_MAX);
    chan_rec_t r = {0};
    const char *n[] = { "a", "b", "c", "d", "e" };
    for (int i = 0; i < 5; i++) chan_rec_learn(&r, n[i], (uint8_t)(i + 1), -50);
    CHECK_EQ_INT(chan_rec_get(&r, "a"), 0);
    for (int i = 1; i < 5; i++) CHECK_EQ_INT(chan_rec_get(&r, n[i]), i + 1);
}
static void test_stored_and_read_back(void) {
    chan_rec_t r = {0}, q;
    chan_store_erase_for_test();
    memset(&q, 0xAA, sizeof q);
    CHECK(!chan_store_load(&q), "erased");
    CHECK_EQ_INT(chan_rec_get(&q, "home"), 0);
    chan_rec_learn(&r, "home", 11, -50);
    chan_rec_learn(&r, "phone", 6, -50);
    CHECK(chan_store_save(&r), "saved");
    CHECK(chan_store_load(&q) && chan_rec_get(&q, "home") == 11 && chan_rec_get(&q, "phone") == 6, "read back");
}
// Power lost at any byte of the write (the rest still erased), or any one byte damaged later: nothing remembered,
// never a wrong record.
static void test_a_torn_or_damaged_record_is_nothing(void) {
    chan_rec_t r = {0}, q;
    chan_rec_learn(&r, "home", 11, -50);
    chan_store_save(&r);
    int len = 0;
    uint8_t *page = chan_store_page_for_test(&len), whole[256];
    CHECK(len > 0 && len <= 256, "the record");
    memcpy(whole, page, (size_t)len);
    for (int cut = 0; cut < len; cut++) {
        memcpy(page, whole, (size_t)len);
        memset(page + cut, 0xFF, (size_t)(len - cut));
        if (memcmp(page, whole, (size_t)len) == 0) continue;   // what was left was 0xFF anyway
        CHECK(!chan_store_load(&q) && chan_rec_get(&q, "home") == 0, "torn");
        memcpy(page, whole, (size_t)len);
        page[cut] ^= 0x10;
        CHECK(!chan_store_load(&q) && chan_rec_get(&q, "home") == 0, "damaged");
    }
}
int main(void) {
    RUN(test_a_channel_is_remembered_per_network);
    RUN(test_only_a_change_needs_storing);
    RUN(test_a_weak_signal_is_not_remembered);
    RUN(test_forgetting_one_keeps_the_others_in_order);
    RUN(test_a_full_record_drops_the_oldest);
    RUN(test_stored_and_read_back);
    RUN(test_a_torn_or_damaged_record_is_nothing);
    return REPORT();
}
