#include "harness.h"
#include "../src/join_log.h"
#include <string.h>

static void nothing_to_say(void) {
    join_log_t l; join_log_clear(&l);
    char b[256];
    join_log_joined(&l, 5000);
    join_log_page(&l);
    CHECK_EQ_INT(join_log_json(&l, b, sizeof b), 0);
    join_log_failed(&l, "wayfart", NET_JOIN_OK, NET_STAGE_ADDRESS, 1);
    join_log_joined(&l, 2);
    CHECK_EQ_INT(join_log_json(&l, b, sizeof b), 0);
}

// The start-up this exists for: refused at the key exchange, the hotspot absent, the page, then online.
static void a_refused_start(void) {
    join_log_t l; join_log_clear(&l);
    char b[256];
    join_log_failed(&l, "wayfart", NET_JOIN_TIMEOUT, NET_STAGE_AIR, 16000);
    join_log_failed(&l, "Skottens", NET_JOIN_NOT_FOUND, NET_STAGE_AIR, 31000);
    join_log_failed(&l, "wayfart", NET_JOIN_TIMEOUT, NET_STAGE_KEYS, 46000);
    join_log_page(&l);
    CHECK_EQ_INT(join_log_json(&l, b, sizeof b), 0);   // not online yet: nothing to send
    join_log_joined(&l, 147000);
    join_log_joined(&l, 999000);                       // the first join counts
    CHECK(join_log_json(&l, b, sizeof b) == (int)strlen(b), "its length");
    CHECK(strcmp(b, "{\"n\":3,\"s\":131,\"page\":true,\"nets\":["
        "{\"ssid\":\"77617966617274\",\"n\":2,\"why\":\"timeout\",\"at\":\"keys\"},"
        "{\"ssid\":\"536b6f7474656e73\",\"n\":1,\"why\":\"not-found\",\"at\":\"air\"}]}") == 0, b);
    CHECK_EQ_INT(join_log_json(&l, b, 60), 0);         // no room: nothing, never half an object
    CHECK_EQ_INT(b[0], 0);
    join_log_clear(&l);
    CHECK_EQ_INT(join_log_json(&l, b, sizeof b), 0);
}

static void more_networks_than_the_table(void) {
    join_log_t l; join_log_clear(&l);
    char b[512];
    const char *names[] = { "a", "b", "c", "d", "e" };
    for (int i = 0; i < 5; i++) join_log_failed(&l, names[i], NET_JOIN_FAILED, NET_STAGE_AUTH, 1);
    join_log_joined(&l, 1);
    CHECK_EQ_INT(l.n_nets, CONFIG_NETS_MAX);
    CHECK(join_log_json(&l, b, sizeof b) > 0 && strstr(b, "{\"n\":5,") == b, "the count still has all five");
}

// Reported late: online for three hours in between, which the time to get online leaves out.
static void time_online_does_not_count(void) {
    join_log_t l; join_log_clear(&l);
    char b[512];
    join_log_failed(&l, "a", NET_JOIN_TIMEOUT, NET_STAGE_AIR, 10000);
    join_log_joined(&l, 30000);
    join_log_failed(&l, "a", NET_JOIN_TIMEOUT, NET_STAGE_AIR, 10800000);
    join_log_joined(&l, 10815000);
    CHECK(join_log_json(&l, b, sizeof b) > 0 && strstr(b, "{\"n\":2,\"s\":35,") == b, b);
}

int main(void) {
    RUN(time_online_does_not_count);
    RUN(nothing_to_say);
    RUN(a_refused_start);
    RUN(more_networks_than_the_table);
    return REPORT();
}
