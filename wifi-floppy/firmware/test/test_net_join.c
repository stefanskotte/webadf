// net_join.c against a model of the radio driver's link states (review I1).
//
// The model keeps what the real driver keeps: a station netif whose link flag
// and address survive a new join (only a link-down event, or our drop, clears
// them), and a join state the join call resets. Status reads like the
// driver's: UP if link + address, NOIP if link only, else the join state.
#include "harness.h"
#include "../src/net_join.h"
#include <string.h>

typedef enum { EV_NONE, EV_ASSOC, EV_LEASE, EV_NONET, EV_BADAUTH, EV_FAIL, EV_DEAUTH, EV_KICK } ev_t;

typedef struct {
    // the driver
    bool       link_up;
    bool       has_ip;
    net_link_t join_state;
    // the network being joined: what happens on each wait, in order
    ev_t       script[64];
    int        n_script, step;
    int        waits, max_waits;   // the deadline, in waits
    // what the loop did
    int        joins, drops, settles;
    bool       use_settle;         // the ops carry settle (the fix); false models 3bf330b2
    bool       use_grace;          // the ops carry grace (issue #20): grace_waits more waits, once
    int        grace_waits, graces;
    bool       use_hint;           // the ops carry the channel hint; the first join is a hinted one
    bool       unhinted;
    int        hint_waits;         // LATE after this many waits (0: never)
    int        hinted_joins;
    bool       drop_waits;         // j_drop as it is now: waits for its DISASSOC -- unless the join state is 0 already
    bool       kicked;             // EV_KICK's DISASSOC has landed
    bool       drop_broken;        // a drop that clears nothing (belt and braces)
    // Bench 2026-11-15: a leave on a station that held nothing still produced
    // a DISASSOC event, processed after the next join had set the join state
    // -- zeroing it, so the join could never complete. Modelled: a drop of an
    // idle station leaves this event pending for the next wait.
    bool       late_disassoc;
} fake_t;

static net_link_t f_status(void *v) {
    fake_t *f = v;
    if (f->link_up && f->has_ip) return NET_LINK_UP;
    if (f->link_up) return NET_LINK_NOIP;
    return f->join_state;
}
static int  f_join(void *v)    { fake_t *f = v; f->joins++; if (f->use_hint && !f->unhinted) f->hinted_joins++; f->join_state = NET_LINK_JOIN; return 0; }
// Held = associated (the link) or an address. A join merely under way is not:
// a scan for an absent network holds nothing to leave.
static bool f_held(void *v) {
    fake_t *f = v;
    return f->link_up || f->has_ip;
}
static void f_drop(void *v)    {
    fake_t *f = v;
    f->drops++;
    if (!f_held(f)) f->late_disassoc = true;   // the failure the bench showed
    if (f->drop_waits && f->late_disassoc && f->join_state != NET_LINK_DOWN) {   // j_drop: until the join state is 0
        f->late_disassoc = false;
        f->join_state = NET_LINK_DOWN;
    }
    if (f->drop_broken) return;
    f->link_up = false;
    f->has_ip = false;
}
static bool f_time_up(void *v) { fake_t *f = v; return f->waits >= f->max_waits; }
static void f_wait(void *v) {
    fake_t *f = v;
    f->waits++;
    if (f->late_disassoc) {          // the late event: join state zeroed, the join can never finish
        f->late_disassoc = false;
        f->join_state = NET_LINK_DOWN;
        f->step = f->n_script;       // nothing the network does reaches the driver now
        return;
    }
    ev_t e = f->step < f->n_script ? f->script[f->step++] : EV_NONE;
    switch (e) {
    case EV_ASSOC:   f->link_up = true; break;
    case EV_LEASE:   f->has_ip = true; break;
    case EV_NONET:   f->join_state = NET_LINK_NONET; break;
    case EV_BADAUTH: f->join_state = NET_LINK_BADAUTH; break;
    case EV_FAIL:    f->join_state = NET_LINK_FAIL; break;
    // A wrong password: BADAUTH, and the AP's deauth leaves a DISASSOC on its way (pend_disassoc) that lands on
    // a later wait -- in the next attempt, unless something waits for it.
    case EV_DEAUTH:  f->join_state = NET_LINK_BADAUTH; f->late_disassoc = true; break;
    // The router throws the board out and the DISASSOC has landed already: the join state is 0, nothing is held.
    case EV_KICK:    f->join_state = NET_LINK_DOWN; f->kicked = true; break;
    case EV_NONE:    break;
    }
}

// Lets a pending DISASSOC land now, before the next join (net_radio_cyw43.c j_settle).
static void f_settle(void *v) {
    fake_t *f = v;
    f->settles++;
    if (f->late_disassoc) { f->late_disassoc = false; f->join_state = NET_LINK_DOWN; }
}

// net_radio_cyw43.c j_grace: the deadline moves on by grace_waits.
static bool f_grace(void *v) {
    fake_t *f = v;
    f->graces++;
    f->max_waits = f->waits + f->grace_waits;
    return true;
}

static net_hint_t f_hint(void *v) {
    fake_t *f = v;
    if (f->unhinted) return NET_HINT_NONE;
    return f->hint_waits && f->waits >= f->hint_waits ? NET_HINT_LATE : NET_HINT_ON;
}
static void f_unhint(void *v) { ((fake_t *)v)->unhinted = true; }

static net_join_t run(fake_t *f, const ev_t *script, int n) {
    memcpy(f->script, script, sizeof(ev_t) * (size_t)n);
    f->n_script = n;
    f->step = 0;
    f->waits = 0;
    if (!f->max_waits) f->max_waits = 30;
    const net_join_ops_t ops = { f, f_status, f_join, f_held, f_drop, f_time_up, f_wait,
                                 f->use_settle ? f_settle : NULL, f->use_grace ? f_grace : NULL,
                                 f->use_hint ? f_hint : NULL, f->use_hint ? f_unhint : NULL };
    return net_join_run(&ops);
}

static void test_a_clean_join(void) {
    fake_t f = {0};
    const ev_t s[] = { EV_NONE, EV_ASSOC, EV_LEASE };
    CHECK_EQ_INT(run(&f, s, 3), NET_JOIN_OK);
    CHECK(f.link_up && f.has_ip, "joined");
}

// The review's case: A associated but its lease came too late, so A's attempt
// timed out as NO_ADDRESS -- and then the lease landed. The netif now reads UP.
// B (absent) must not "join" on that.
static void test_a_stale_up_from_the_last_network_is_not_this_join(void) {
    fake_t f = {0};
    const ev_t a[] = { EV_ASSOC };   // associated, never a lease within the deadline
    f.max_waits = 5;
    CHECK_EQ_INT(run(&f, a, 1), NET_JOIN_NO_ADDRESS);
    CHECK(!f.link_up && !f.has_ip, "a failed attempt drops what it held");
    // The model of the late lease: A's association and address come back as
    // the driver would leave them if nothing dropped them.
    f.link_up = true;
    f.has_ip = true;
    CHECK_EQ_INT(f_status(&f), NET_LINK_UP);   // stale UP, before B starts
    const ev_t b[] = { EV_NONET, EV_NONET, EV_NONET };
    int drops = f.drops;
    CHECK_EQ_INT(run(&f, b, 3), NET_JOIN_NOT_FOUND);
    CHECK_EQ_INT(f.drops, drops + 1);   // B dropped A's stale link first; B itself held nothing
    CHECK(!f.link_up && !f.has_ip, "and nothing is left held");
}

// Belt and braces: even when the drop clears nothing, a stale UP is never
// taken as this attempt's success.
static void test_up_counts_only_after_this_attempt_was_seen_joining(void) {
    fake_t f = {0};
    f.drop_broken = true;
    f.link_up = true;
    f.has_ip = true;   // stale, from anywhere
    f.max_waits = 5;
    const ev_t none[] = { EV_NONE };
    // The join resets the join state, but the stale netif keeps reading UP: no
    // JOIN/NOIP is ever seen, so this is not a success.
    CHECK(run(&f, none, 1) != NET_JOIN_OK, "a stale UP is not a join");
}

// A wrong password in the portal must not "verify" on a stale UP either.
static void test_a_wrong_password_after_a_good_join_is_still_wrong(void) {
    fake_t f = {0};
    const ev_t good[] = { EV_ASSOC, EV_LEASE };
    CHECK_EQ_INT(run(&f, good, 2), NET_JOIN_OK);   // joined A (the board is on it)
    const ev_t bad[] = { EV_NONE, EV_BADAUTH };
    CHECK_EQ_INT(run(&f, bad, 2), NET_JOIN_BAD_AUTH);
    CHECK(!f.link_up, "and nothing is left joined");
}

static void test_each_outcome(void) {
    fake_t f = {0};
    const ev_t nonet[] = { EV_NONET, EV_NONET };
    f.max_waits = 4;
    CHECK_EQ_INT(run(&f, nonet, 2), NET_JOIN_NOT_FOUND);
    CHECK(f.joins >= 3, "re-issued the join on every no-network, as the SDK does");
    fake_t g = {0};
    const ev_t fail[] = { EV_FAIL };
    CHECK_EQ_INT(run(&g, fail, 1), NET_JOIN_FAILED);
    fake_t h = {0};
    h.max_waits = 3;
    const ev_t slow[] = { EV_NONE };
    CHECK_EQ_INT(run(&h, slow, 1), NET_JOIN_TIMEOUT);
    // Found after a no-network, then associated without a lease: no address wins.
    fake_t k = {0};
    k.max_waits = 6;
    const ev_t late[] = { EV_NONET, EV_NONE, EV_ASSOC };
    CHECK_EQ_INT(run(&k, late, 3), NET_JOIN_NO_ADDRESS);
}

// Bench 2026-11-15 (1.25.0 TEST): the first join after power-on failed three
// rounds running. Nothing is held at boot, so nothing may be dropped: the
// attempt must be exactly the SDK's join.
static void test_the_first_join_after_power_on_drops_nothing(void) {
    fake_t f = {0};
    const ev_t s[] = { EV_NONE, EV_ASSOC, EV_LEASE };
    CHECK_EQ_INT(run(&f, s, 3), NET_JOIN_OK);
    CHECK_EQ_INT(f.drops, 0);
}

// A failed attempt that never associated (no network, wrong password) holds
// nothing either: the next attempt is again the SDK's join, as the SDK itself
// re-issues on no-network without leaving.
static void test_after_an_unassociated_failure_the_next_join_drops_nothing(void) {
    fake_t f = {0};
    f.max_waits = 4;
    const ev_t nonet[] = { EV_NONET, EV_NONET };
    CHECK_EQ_INT(run(&f, nonet, 2), NET_JOIN_NOT_FOUND);
    CHECK_EQ_INT(f.drops, 0);
    f.max_waits = 30;
    const ev_t good[] = { EV_NONE, EV_ASSOC, EV_LEASE };
    CHECK_EQ_INT(run(&f, good, 3), NET_JOIN_OK);
    CHECK_EQ_INT(f.drops, 0);
}

// Review of 3bf330b2, I2: the online page checks a network with a wrong password, then goes back home. The wrong
// password ends as BADAUTH holding nothing, with the deauth's DISASSOC still on its way: without a settle it lands
// inside the home join and zeroes it (timeout); with one, home joins at the first try.
static void test_a_wrong_password_then_home_joins_at_once(void) {
    fake_t f = {0};
    f.use_settle = true;
    const ev_t bad[] = { EV_NONE, EV_DEAUTH };
    CHECK_EQ_INT(run(&f, bad, 2), NET_JOIN_BAD_AUTH);
    CHECK_EQ_INT(f.drops, 0);      // nothing held: no leave
    CHECK_EQ_INT(f.settles, 1);    // but the DISASSOC was let land
    CHECK(!f.late_disassoc, "nothing left on its way");
    const ev_t home[] = { EV_NONE, EV_ASSOC, EV_LEASE };
    CHECK_EQ_INT(run(&f, home, 3), NET_JOIN_OK);
    // The same without settle (3bf330b2): the home join times out.
    fake_t g = {0};
    CHECK_EQ_INT(run(&g, bad, 2), NET_JOIN_BAD_AUTH);
    g.max_waits = 10;
    CHECK(run(&g, home, 3) != NET_JOIN_OK, "the bug, modelled: the late DISASSOC kills the next join");
}

// Issue #20 (wifirom main board): a router whose DHCP answers late. The window ends with the link up and no address:
// the attempt waits the grace out without a drop (a drop restarts DHCP from scratch), and the lease landing in it is a
// join.
static void test_a_slow_lease_lands_in_the_grace(void) {
    fake_t f = {0};
    f.use_grace = true;
    f.grace_waits = 10;
    f.max_waits = 5;
    const ev_t s[] = { EV_NONE, EV_ASSOC, EV_NONE, EV_NONE, EV_NONE, EV_NONE, EV_NONE, EV_NONE, EV_LEASE };
    CHECK_EQ_INT(run(&f, s, 9), NET_JOIN_OK);
    CHECK_EQ_INT(f.graces, 1);
    CHECK_EQ_INT(f.drops, 0);   // DHCP was never restarted under the lease
    CHECK(f.link_up && f.has_ip, "joined");
}

// No lease even then: NO_ADDRESS, after exactly one grace, and what was held is dropped as before.
static void test_the_grace_is_given_once(void) {
    fake_t f = {0};
    f.use_grace = true;
    f.grace_waits = 4;
    f.max_waits = 3;
    const ev_t s[] = { EV_ASSOC };
    CHECK_EQ_INT(run(&f, s, 1), NET_JOIN_NO_ADDRESS);
    CHECK_EQ_INT(f.graces, 1);
    CHECK_EQ_INT(f.waits, 7);   // the window, then the grace: no more
    CHECK_EQ_INT(f.drops, 1);
    CHECK(!f.link_up && !f.has_ip, "dropped after the grace");
}

// Only for the link up without an address: a join still under way at the deadline (no link), or no network, gets no
// grace -- those end as they did.
static void test_no_grace_without_the_link(void) {
    fake_t f = {0};
    f.use_grace = true;
    f.grace_waits = 10;
    f.max_waits = 3;
    const ev_t slow[] = { EV_NONE };
    CHECK_EQ_INT(run(&f, slow, 1), NET_JOIN_TIMEOUT);
    CHECK_EQ_INT(f.graces, 0);
    fake_t g = {0};
    g.use_grace = true;
    g.grace_waits = 10;
    g.max_waits = 3;
    const ev_t nonet[] = { EV_NONET, EV_NONET, EV_NONET };
    CHECK_EQ_INT(run(&g, nonet, 3), NET_JOIN_NOT_FOUND);
    CHECK_EQ_INT(g.graces, 0);
}

// A stale UP (the last network's lease) at the deadline is not this attempt's link: no grace on it.
static void test_no_grace_on_a_stale_up(void) {
    fake_t f = {0};
    f.use_grace = true;
    f.grace_waits = 10;
    f.drop_broken = true;
    f.link_up = true;
    f.has_ip = true;
    f.max_waits = 3;
    const ev_t none[] = { EV_NONE };
    CHECK(run(&f, none, 1) != NET_JOIN_OK, "a stale UP is not a join");
    CHECK_EQ_INT(f.graces, 0);
}

// The grace op declining (net_radio_cyw43.c: the attempt gives way to a reboot) is NO_ADDRESS at once.
static bool f_no_grace(void *v) { ((fake_t *)v)->graces++; return false; }
static void test_a_declined_grace_is_no_address_now(void) {
    fake_t f = {0};
    f.max_waits = 3;
    const ev_t s[] = { EV_ASSOC };
    memcpy(f.script, s, sizeof s);
    f.n_script = 1;
    const net_join_ops_t ops = { &f, f_status, f_join, f_held, f_drop, f_time_up, f_wait, NULL, f_no_grace, NULL, NULL };
    CHECK_EQ_INT(net_join_run(&ops), NET_JOIN_NO_ADDRESS);
    CHECK_EQ_INT(f.graces, 1);
    CHECK_EQ_INT(f.waits, 3);
}

// Bench 2026-12-27: the first DHCP request, sent as the link comes up, is usually lost.
static void test_the_address_request_is_repeated_early(void) {
    CHECK_EQ_INT(net_join_dhcp_repeats(0), 0);      // lwIP's own request has just gone
    CHECK_EQ_INT(net_join_dhcp_repeats(99), 0);
    CHECK_EQ_INT(net_join_dhcp_repeats(100), 1);
    CHECK_EQ_INT(net_join_dhcp_repeats(299), 1);
    CHECK_EQ_INT(net_join_dhcp_repeats(300), 2);
    CHECK_EQ_INT(net_join_dhcp_repeats(700), 3);
    CHECK_EQ_INT(net_join_dhcp_repeats(60000), 3);  // then lwIP's own retries, no flood
}

// The wait must wake for exactly the next one, and stop waking when none is left.
static void test_the_next_repeat_agrees_with_the_count(void) {
    int n = 0;
    for (; net_join_dhcp_next(n) != UINT32_MAX; n++) {
        const uint32_t at = net_join_dhcp_next(n);
        CHECK_EQ_INT(net_join_dhcp_repeats(at - 1), n);
        CHECK_EQ_INT(net_join_dhcp_repeats(at), n + 1);
        CHECK(n < 10, "the schedule ends");
        if (n >= 10) break;
    }
    CHECK_EQ_INT(n, net_join_dhcp_repeats(UINT32_MAX));
    CHECK(net_join_dhcp_next(-1) == UINT32_MAX && net_join_dhcp_next(n + 5) == UINT32_MAX, "out of range: none");
}

// A caller held up (the setup page, a drop) sends one, not one per missed time.
static void test_a_late_caller_sends_one_request(void) {
    int held = 0, sent = 0;
    const uint32_t looks[] = { 50, 450, 460, 900, 910 };
    for (int i = 0; i < 5; i++) {
        const int due = net_join_dhcp_repeats(looks[i]);
        if (due > held) { sent++; held = due; }
    }
    CHECK_EQ_INT(sent, 2);   // at 450 (for 100 and 300) and at 900 (for 700)
}

static void test_the_remembered_channel_is_right(void) {
    fake_t f = { .use_hint = true, .hint_waits = 5 };
    const ev_t s[] = { EV_ASSOC, EV_NONE, EV_NONE, EV_NONE, EV_NONE, EV_LEASE };
    CHECK_EQ_INT(run(&f, s, 6), NET_JOIN_OK);   // LATE no longer counts once the link is up
    CHECK_EQ_INT(f.joins, 1);
    CHECK_EQ_INT(f.drops, 0);
}
// The router switched channel, or the channel is empty: the full search in the same attempt, at once.
static void test_the_network_left_the_channel(void) {
    fake_t f = { .use_hint = true, .hint_waits = 5 };
    const ev_t s[] = { EV_NONET, EV_ASSOC, EV_LEASE };
    CHECK_EQ_INT(run(&f, s, 3), NET_JOIN_OK);
    CHECK_EQ_INT(f.joins, 2);
    CHECK_EQ_INT(f.hinted_joins, 1);
    CHECK_EQ_INT(f.drops, 0);
}
// Every further search is a full one too, and nothing found is still "not found".
static void test_the_network_is_gone_altogether(void) {
    fake_t f = { .use_hint = true, .max_waits = 6 };
    const ev_t s[] = { EV_NONET, EV_NONET, EV_NONET };
    CHECK_EQ_INT(run(&f, s, 3), NET_JOIN_NOT_FOUND);
    CHECK_EQ_INT(f.hinted_joins, 1);
}
// "Not on that channel" alone says nothing about the network: the search's own result counts.
static void test_the_hints_miss_is_not_the_attempts_reason(void) {
    fake_t f = { .use_hint = true, .max_waits = 6 };
    const ev_t s[] = { EV_NONET };
    CHECK_EQ_INT(run(&f, s, 1), NET_JOIN_TIMEOUT);
}
// Something on the channel refuses the board: the full search decides, with the refusal's DISASSOC let land first.
static void test_a_refusal_on_the_channel_is_searched_past(void) {
    fake_t f = { .use_hint = true, .use_settle = true };
    const ev_t s[] = { EV_DEAUTH, EV_ASSOC, EV_LEASE };
    CHECK_EQ_INT(run(&f, s, 3), NET_JOIN_OK);
    CHECK_EQ_INT(f.settles, 1);
    fake_t g = { .use_hint = true };
    const ev_t fail[] = { EV_FAIL, EV_ASSOC, EV_LEASE };
    CHECK_EQ_INT(run(&g, fail, 3), NET_JOIN_OK);
    fake_t h = { .use_hint = true, .use_settle = true };
    const ev_t bad[] = { EV_DEAUTH, EV_DEAUTH };   // a wrong password is still a wrong password
    CHECK_EQ_INT(run(&h, bad, 2), NET_JOIN_BAD_AUTH);
}
// It answers nothing at all: given up when LATE, dropped once, then the full search.
static void test_a_silent_channel_is_given_up(void) {
    fake_t f = { .use_hint = true, .hint_waits = 3, .drop_waits = true };
    f.max_waits = 12;
    const ev_t s[] = { EV_NONE, EV_NONE, EV_NONE, EV_NONE, EV_ASSOC, EV_LEASE };
    const net_join_t r = run(&f, s, 6);
    CHECK_EQ_INT(f.joins, 2);
    CHECK_EQ_INT(f.drops, 1);
    CHECK_EQ_INT(f.hinted_joins, 1);
    CHECK_EQ_INT(r, NET_JOIN_OK);
}

// Thrown out on the channel, with the DISASSOC already in (review 2026-12-27): nothing is held and the join state is 0,
// so a leave now would send its own DISASSOC into the full search and end it. None is sent, and LATE is not waited for.
static void test_thrown_out_on_the_channel(void) {
    fake_t f = { .use_hint = true, .hint_waits = 20, .use_settle = true, .drop_waits = true };
    const ev_t s[] = { EV_KICK, EV_ASSOC, EV_LEASE };
    CHECK_EQ_INT(run(&f, s, 3), NET_JOIN_OK);
    CHECK(f.kicked, "it happened");
    CHECK_EQ_INT(f.drops, 0);
    CHECK_EQ_INT(f.joins, 2);
    CHECK_EQ_INT(f.waits, 3);
}
// The link came up on the channel but no address: the hint has done its part, and dropping a slow DHCP server's
// client would only restart it. The attempt ends as it would without one (the caller then forgets the channel).
static void test_no_address_on_the_channel(void) {
    fake_t f = { .use_hint = true, .hint_waits = 3, .max_waits = 8 };
    const ev_t s[] = { EV_ASSOC };
    CHECK_EQ_INT(run(&f, s, 1), NET_JOIN_NO_ADDRESS);
    CHECK_EQ_INT(f.joins, 1);
    CHECK(!f.unhinted, "still the hinted join");
}

int main(void) {
    RUN(test_thrown_out_on_the_channel);
    RUN(test_no_address_on_the_channel);
    RUN(test_the_remembered_channel_is_right);
    RUN(test_the_network_left_the_channel);
    RUN(test_the_network_is_gone_altogether);
    RUN(test_the_hints_miss_is_not_the_attempts_reason);
    RUN(test_a_refusal_on_the_channel_is_searched_past);
    RUN(test_a_silent_channel_is_given_up);
    RUN(test_the_address_request_is_repeated_early);
    RUN(test_the_next_repeat_agrees_with_the_count);
    RUN(test_a_late_caller_sends_one_request);
    RUN(test_a_slow_lease_lands_in_the_grace);
    RUN(test_the_grace_is_given_once);
    RUN(test_no_grace_without_the_link);
    RUN(test_no_grace_on_a_stale_up);
    RUN(test_a_declined_grace_is_no_address_now);
    RUN(test_a_wrong_password_then_home_joins_at_once);
    RUN(test_a_clean_join);
    RUN(test_the_first_join_after_power_on_drops_nothing);
    RUN(test_after_an_unassociated_failure_the_next_join_drops_nothing);
    RUN(test_a_stale_up_from_the_last_network_is_not_this_join);
    RUN(test_up_counts_only_after_this_attempt_was_seen_joining);
    RUN(test_a_wrong_password_after_a_good_join_is_still_wrong);
    RUN(test_each_outcome);
    return REPORT();
}
