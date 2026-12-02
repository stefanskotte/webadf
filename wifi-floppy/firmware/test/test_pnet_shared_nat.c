/* Shared-IP mode on the combined board (WF_ROMNET_NAT, review 2026-12-02 MEDIUM 3). run.sh builds this file, and every
 * source with it, with -DWF_ROMNET_NAT=1, as the WF_ROM_HOST firmware is built: every test of test_pnet_shared.c runs
 * again (the plain floppy's behaviour holds), then the NAT's own.
 *
 * romnet's NAT sends its Amiga's datagrams from the board's Wi-Fi address -- the address PaulaNET's Amiga shares -- and
 * takes their answers in lwIP's IPv4 input hook, which runs after PaulaNET's sort and has no pcb the sort could see.
 * The glue's owns callback (pnet_bridge.c pnet_owns) asks romnet's NAT too (romnet_router_owns -> nat_owns), for TCP
 * and UDP by port, and here also for an ICMP echo reply, by its id (the NAT's outside "port"). */
#define main test_pnet_shared_main
#include "test_pnet_shared.c"
#undef main

/* romnet's NAT as the glue asks it: one live UDP mapping (outside port 0x6001 to 9.9.9.9:53), one TCP (0x6002 to the
 * server:80), one echo (id 0x6003 to 8.8.8.8). nat_owns (wifi-rom net_nat.c) is tested against the real table in the
 * main board's test_nat.c; here only the sort's use of the answer. */
static bool nat_and_lwip_owns(void *ctx, uint8_t proto, uint16_t lport, uint32_t rip, uint16_t rport) {
    if (proto == 17u && lport == 0x6001u && rip == IP(9, 9, 9, 9) && rport == 53u) return true;
    if (proto == 6u && lport == 0x6002u && rip == SERVER && rport == 80u) return true;
    if (proto == 1u && lport == 0x6003u && rip == IP(8, 8, 8, 8)) return true;
    return fake_owns(ctx, proto, lport, rip, rport);
}

static void romnets_answers_stay_on_the_board(void) {
    pnet_sort_t s = shared_and_acked();
    s.owns = nat_and_lwip_owns;
    size_t n = udp(MAC, HMAC, IP(9, 9, 9, 9), BOARD, 53, 0x6001, 40);   /* the romnet Amiga's DNS answer */
    CHECK_EQ_INT(pnet_sort_rx(&s, F, n, BOARD), PNET_SORT_BOARD);
    n = tcp(MAC, HMAC, SERVER, BOARD, 80, 0x6002, 0x18, 100);           /* its web page */
    CHECK_EQ_INT(pnet_sort_rx(&s, F, n, BOARD), PNET_SORT_BOARD);
    /* the same ports with no mapping behind them (another remote): PaulaNET's Amiga's, as before */
    n = udp(MAC, HMAC, IP(1, 1, 1, 1), BOARD, 53, 0x6001, 40);
    CHECK_EQ_INT(pnet_sort_rx(&s, F, n, BOARD), PNET_SORT_AMIGA);
    n = tcp(MAC, HMAC, SERVER, BOARD, 443, 0x6002, 0x18, 100);
    CHECK_EQ_INT(pnet_sort_rx(&s, F, n, BOARD), PNET_SORT_AMIGA);
}

static void romnets_echo_replies_stay_on_the_board(void) {
    pnet_sort_t s = shared_and_acked();
    s.owns = nat_and_lwip_owns;
    size_t n = icmp(MAC, HMAC, IP(8, 8, 8, 8), BOARD, 0, 0, (const uint8_t *)"ping", 4);
    put16(F + 34 + 4, 0x6003);                                           /* the NAT's id */
    put16(F + 34 + 2, 0);
    put16(F + 34 + 2, finish(add_bytes(0, F + 34, 12)));
    CHECK_EQ_INT(pnet_sort_rx(&s, F, n, BOARD), PNET_SORT_BOARD);
    /* PaulaNET's Amiga's ping (its own id 0x0077), or the NAT's id from elsewhere: that Amiga's */
    n = icmp(MAC, HMAC, IP(8, 8, 8, 8), BOARD, 0, 0, (const uint8_t *)"ping", 4);
    CHECK_EQ_INT(pnet_sort_rx(&s, F, n, BOARD), PNET_SORT_AMIGA);
    n = icmp(MAC, HMAC, IP(8, 8, 4, 4), BOARD, 0, 0, (const uint8_t *)"ping", 4);
    put16(F + 34 + 4, 0x6003);
    CHECK_EQ_INT(pnet_sort_rx(&s, F, n, BOARD), PNET_SORT_AMIGA);
    /* romnet off (the glue's callback says no): PaulaNET's Amiga's */
    s.owns = fake_owns;
    n = icmp(MAC, HMAC, IP(8, 8, 8, 8), BOARD, 0, 0, (const uint8_t *)"ping", 4);
    put16(F + 34 + 4, 0x6003);
    CHECK_EQ_INT(pnet_sort_rx(&s, F, n, BOARD), PNET_SORT_AMIGA);
}

int main(void) {
    const int plain = test_pnet_shared_main();
    RUN(romnets_answers_stay_on_the_board);
    RUN(romnets_echo_replies_stay_on_the_board);
    return REPORT() | plain;
}
