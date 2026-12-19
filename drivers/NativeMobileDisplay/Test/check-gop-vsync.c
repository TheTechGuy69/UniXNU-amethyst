// G8c host test for NativeGOPVsync.h (PLAN-gpu-G8.md §13.19): the vsync judge (-821 rate, -822 send with no client, -823 never registered)
// and the slow-swipe window (-824 frames, -825 no window / too few frames), the [g8v] / [g8m] rows and the combined verdict.
// Build: cc -Wall -Wextra -Werror -fsanitize=address,undefined -I.. check-gop-vsync.c && ./a.out
#include <stdio.h>
#include <string.h>
#include "NativeGOPVsync.h"
#include "NativeGOPPresent.h"
static int fails;
#define CHECK(c) do { if (!(c)) {printf("FAIL line %d: %s\n", __LINE__, #c); ++fails;} } while (0)
#define P60 16666667ull
// n sends at period_ns from t0 (ns), all with a client; returns the time after the last send
static uint64_t run(NgvState *v, uint64_t t0, uint64_t n, uint64_t period_ns, unsigned seconds) {
    for (uint64_t i = 0; i < n; ++i) ngv_send(v, t0 + i * period_ns, P60, i + 1, t0 + i * period_ns, 1000, 1, seconds);
    return t0 + n * period_ns;
}
static NgwWindow window_with(uint64_t interval_us, unsigned count) {
    NgwWindow w; memset(&w, 0, sizeof w);
    uint64_t t = 1000000;
    ngw_offer(&w, t, 0); CHECK(w.state == 0);                       // before the press: nothing
    ngw_offer(&w, t, 1); CHECK(w.state == 1);    // the press starts it at the next offer
    for (unsigned i = 0; i < count; ++i) {t += interval_us; ngw_offer(&w, t, 1);}
    CHECK(!ngw_close(&w, 1000000 + NGW_SPAN_US - 1));                   // not before 60 s
    CHECK(ngw_close(&w, 1000000 + NGW_SPAN_US)); CHECK(w.state == 2);
    CHECK(!ngw_close(&w, 1000000 + 2 * NGW_SPAN_US));                   // once
    return w;
}
int main(void) {
    char row[400];
    // steady 60 Hz with a client: rate 60, judged, no failure
    NgvState v; memset(&v, 0, sizeof v);
    run(&v, 1000000000ull, 3600, P60, 120);
    CHECK(v.ever && v.registered_at_s == 120 && v.registrations == 1 && v.first_n == 3);
    CHECK(v.first_args[0][0] == 1 && v.first_args[1][0] == 2 && v.first_args[0][2] == 1000);
    ngv_close(&v, 180); CHECK(v.w_judged && v.verdict == 0);
    CHECK(v.w_rate_min_x10 >= 599 && v.w_rate_max_x10 <= 601);
    CHECK(ngv_row(row, sizeof row, 180, &v, 60) > 0); CHECK(strstr(row, "[g8v] t=180 s hz=60 client=1") && strstr(row, "rate=60.0/s (judged)"));
    CHECK(strstr(row, "first-registered=uptime 120 s verdict=0")); CHECK(v.w_sends == 0 && v.w_client_ns == 0);
    // 55 /s: -821
    NgvState slow; memset(&slow, 0, sizeof slow);
    run(&slow, 0, 3300, 18181818ull, 60); ngv_close(&slow, 120); CHECK(slow.verdict == -821);
    // 62 /s: -821
    NgvState fast; memset(&fast, 0, sizeof fast);
    run(&fast, 0, 3720, 16129032ull, 60); ngv_close(&fast, 120); CHECK(fast.verdict == -821);
    // too little client time: not judged, no failure
    NgvState little; memset(&little, 0, sizeof little);
    run(&little, 0, 600, 18181818ull, 60); ngv_close(&little, 120); CHECK(!little.w_judged && little.verdict == 0);
    // gaps longer than two intervals are not client time
    NgvState gap; memset(&gap, 0, sizeof gap);
    run(&gap, 0, 10, 100000000ull, 60); CHECK(gap.w_client_ns == 0);
    // idle ends the episode; a new client counts a new registration
    ngv_idle(&v); CHECK(v.client == 0 && v.removals == 1 && v.w_last_send_ns == 0);
    run(&v, 9000000000000ull, 10, P60, 300); CHECK(v.registrations == 2 && v.registered_at_s == 120);
    // a send with no client: -822 (latched, first failure kept)
    NgvState nc; memset(&nc, 0, sizeof nc);
    ngv_send(&nc, 1, P60, 1, 1, 1, 0, 60); CHECK(nc.no_client == 1 && nc.verdict == -822);
    run(&nc, 0, 3300, 18181818ull, 60); ngv_close(&nc, 120); CHECK(nc.verdict == -822);
    // never registered: -823 only from 300 s
    NgvState never; memset(&never, 0, sizeof never);
    ngv_close(&never, 299); CHECK(never.verdict == 0);
    ngv_close(&never, 300); CHECK(never.verdict == -823);
    CHECK(ngv_row(row, sizeof row, 300, &never, 60) > 0 && strstr(row, "first-registered=never/uptime 0 s verdict=-823"));
    ngv_late(&v); CHECK(v.late == 1);
    // the window: 60 Hz pass
    NgwWindow w = window_with(16667, 3000);
    CHECK(w.verdict == 1 && w.iv.n >= 3000 && w.iv.skipped == 0);
    CHECK(ngw_row(row, sizeof row, &w) > 0 && strstr(row, "[g8m] swipe window 60 s:") && strstr(row, "skipped=0 (0.0%) idle-gaps=0 verdict=1"));
    // 30 fps: p50 33 ms -> -824
    NgwWindow h = window_with(33333, 1700); CHECK(h.verdict == -824);
    // p50 at 18 ms -> -824 (above 17.75)
    NgwWindow s18 = window_with(18000, 3000); CHECK(s18.verdict == -824);
    // p50 ok but 1 in 12 frames skipped (8%) -> -824
    {
        NgwWindow k; memset(&k, 0, sizeof k);
        uint64_t t = 0; ngw_offer(&k, t, 1);
        for (unsigned i = 0; i < 3000; ++i) {t += (i % 12 == 11) ? 33333 : 16667; ngw_offer(&k, t, 1);}
        CHECK(ngw_close(&k, NGW_SPAN_US + 1)); CHECK(k.verdict == -824);
    }
    // p50 ok, 4% skipped -> pass
    {
        NgwWindow k; memset(&k, 0, sizeof k);
        uint64_t t = 0; ngw_offer(&k, t, 1);
        for (unsigned i = 0; i < 3000; ++i) {t += (i % 26 == 25) ? 33333 : 16667; ngw_offer(&k, t, 1);}
        CHECK(ngw_close(&k, NGW_SPAN_US + 1)); CHECK(k.verdict == 1);
    }
    // frames after 60 s are not counted
    {
        NgwWindow k; memset(&k, 0, sizeof k);
        ngw_offer(&k, 1000, 1); ngw_offer(&k, 17667, 1); CHECK(k.iv.n == 1);
        ngw_offer(&k, 1000 + NGW_SPAN_US + 10000, 1); ngw_offer(&k, 1000 + NGW_SPAN_US + 26667, 1); CHECK(k.iv.n == 1);   // two frames past 60 s: not counted
    }
    // too few frames -> -825
    NgwWindow few = window_with(16667, 20); CHECK(few.verdict == -825);
    // combined verdict
    NgwWindow none; memset(&none, 0, sizeof none);
    NgvState ok; memset(&ok, 0, sizeof ok); ok.ever = 1;
    CHECK(ngc_verdict(&ok, &w) == 1);
    CHECK(ngc_verdict(&ok, &h) == -824);
    CHECK(ngc_verdict(&ok, &none) == -825);                    // no press
    CHECK(ngc_verdict(&never, &w) == -823);
    NgvState unreg; memset(&unreg, 0, sizeof unreg);
    CHECK(ngc_verdict(&unreg, &w) == -823);                    // never registered even before 300 s is not a pass
    CHECK(ngc_verdict(&slow, &w) == -821 && ngc_verdict(&nc, &w) == -822);
    // present mode: mbox = mailbox (G8c), the same length as fifo; anything else falls back to fifo, flagged
    {
        int valid = 0;
        CHECK(ngq_mode("mbox", &valid) == NGQ_MAILBOX && valid);
        CHECK(ngq_mode("mailbox", &valid) == NGQ_MAILBOX && valid);
        CHECK(ngq_mode("fifo", &valid) == NGQ_FIFO && valid);
        CHECK(ngq_mode("mboxx", &valid) == NGQ_FIFO && !valid);
        CHECK(ngq_mode("mbo", &valid) == NGQ_FIFO && !valid);
        CHECK(ngq_mode("", &valid) == NGQ_FIFO && valid);
    }
    if (fails) {printf("FAIL check-gop-vsync: %d\n", fails); return 1;}
    printf("PASS check-gop-vsync: rate 60 judged, 55/62 -> -821, little client time not judged, gaps, idle/re-register, no-client -> -822, "
           "never -> -823 at 300 s, window pass/30 fps/18 ms/8%% skipped/4%% skipped/after 60 s/too few -> -825, combined verdict, present mode mbox/mailbox/fifo\n");
    return 0;
}
