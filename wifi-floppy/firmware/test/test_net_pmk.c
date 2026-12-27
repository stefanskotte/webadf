// net_pmk.c against IEEE 802.11-2020 J.4.2's PSK test vectors.
#include "harness.h"
#include "../src/net_pmk.h"
#include <string.h>

static void is(const char *ssid, const char *pass, const char *hex) {
    const char *k = net_pmk_hex(ssid, pass);
    CHECK(k != NULL && strcmp(k, hex) == 0, ssid);
}
static void test_the_standards_vectors(void) {
    is("IEEE", "password", "f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e");
    is("ThisIsASSID", "ThisIsAPassword", "0dc0d6eb90555ed6419756b9a15ec3e3209b63df707dd508d14581f8982721af");
    is("ZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZ", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
       "becb93866bb8c3832cb777c2f559807c8c59afcb6eae734885001300a981cc62");
}
// The kept key must never answer for another network or another password.
static void test_the_kept_key_is_only_for_its_own_network(void) {
    char a[65], b[65], c[65];
    strcpy(a, net_pmk_hex("IEEE", "password"));
    CHECK(strcmp(a, net_pmk_hex("IEEE", "password")) == 0, "the same again");
    strcpy(b, net_pmk_hex("IEEE", "passwore"));
    strcpy(c, net_pmk_hex("IEEF", "password"));
    CHECK(strcmp(a, b) != 0 && strcmp(a, c) != 0 && strcmp(b, c) != 0, "each its own");
    CHECK(strcmp(a, net_pmk_hex("IEEE", "password")) == 0, "and back");
}
// More networks than are kept: every answer is still its own.
static void test_more_networks_than_are_kept(void) {
    char first[NET_PMK_KEEP + 2][65], name[8] = "net0";
    for (int round = 0; round < 2; round++)
        for (int i = 0; i < NET_PMK_KEEP + 2; i++) {
            name[3] = (char)('0' + i);
            const char *k = net_pmk_hex(name, "password");
            if (round == 0) strcpy(first[i], k);
            else CHECK(strcmp(first[i], k) == 0, name);
        }
    CHECK(strcmp(first[0], first[1]) != 0, "different");
}
static void test_what_has_no_key_is_refused(void) {
    CHECK(net_pmk_hex("IEEE", "short77") == NULL, "7 characters");
    CHECK(net_pmk_hex("IEEE", "") == NULL, "none");
    char p[65]; memset(p, 'a', 64); p[64] = 0;
    CHECK(net_pmk_hex("IEEE", p) == NULL, "64: already a key");
    p[63] = 0;
    CHECK(net_pmk_hex("IEEE", p) != NULL, "63: the longest passphrase");
    CHECK(net_pmk_hex("ZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZ", "password") == NULL, "33 octets");
    CHECK(net_pmk_hex("", "password") == NULL, "no name");
}
int main(void) {
    RUN(test_the_standards_vectors);
    RUN(test_the_kept_key_is_only_for_its_own_network);
    RUN(test_more_networks_than_are_kept);
    RUN(test_what_has_no_key_is_refused);
    return REPORT();
}
