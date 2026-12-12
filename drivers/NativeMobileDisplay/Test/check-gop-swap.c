// G8a host test for NativeGOPSwap.h (PLAN-gpu-G8.md 4): offer, deliver, complete, abort (client death), expiry, the 3-failure switch-off,
// double offer refused, stale/duplicate completions, a late completion after expiry, refusals while off.
// Build: cc -Wall -Wextra -Werror -fsanitize=address,undefined -I.. check-gop-swap.c && ./a.out
#include <stdio.h>
#include <string.h>
#include "NativeGOPSwap.h"
#include "NativeGOPGate.h"
#include "NativeGOPRow.h"
static int fails;
#define CHECK(c) do { if (!(c)) {printf("FAIL line %d: %s\n", __LINE__, #c); ++fails;} } while (0)
static int disp, mem1, mem2, map1;
static NgsState fresh(void) {NgsState s; memset(&s, 0, sizeof s); s.gpu_mode = 1; s.online = 1; return s;}
int main(void) {
    NgsAction a; uint64_t seq = 0;
    // offer needs a waiting client
    NgsState s = fresh();
    CHECK(!ngs_offer(&s, &disp, &mem1, 4096, 1220, 2712, 0)); CHECK(s.refused == 1);
    CHECK(ngs_deliver(&s, &seq) == NGS_NONE); CHECK(s.gpu_client == 1);   // WAIT_SWAP marks the client waiting
    // happy path
    CHECK(ngs_offer(&s, &disp, &mem1, 4096, 1220, 2712, 10)); CHECK(s.offers == 1);
    CHECK(!ngs_offer(&s, &disp, &mem2, 4096, 1220, 2712, 11)); CHECK(s.refused == 2);              // double offer refused
    CHECK(ngs_deliver(&s, &seq) == NGS_OK); CHECK(seq == 1);
    CHECK(ngs_deliver(&s, &seq) == NGS_NONE);                                                      // delivered once
    CHECK(ngs_attach_map(&s, 1, &map1) == NGS_OK);
    CHECK(ngs_complete(&s, 2, 0, &a) == NGS_BAD); CHECK(s.stale == 1);                             // wrong sequence
    CHECK(ngs_complete(&s, 1, 0, &a) == NGS_OK); CHECK(a.release && a.memory == &mem1 && a.map == &map1);
    CHECK(a.notify && a.display == &disp && a.status == 0); CHECK(s.completions == 1 && s.failures == 0);
    CHECK(ngs_complete(&s, 1, 0, &a) == NGS_BAD); CHECK(!a.release && !a.notify);                  // duplicate completion
    // complete before delivery is refused
    CHECK(ngs_offer(&s, &disp, &mem1, 4096, 1220, 2712, 20)); CHECK(ngs_complete(&s, 2, 0, &a) == NGS_BAD);
    // failure 1: the GPU copy failed
    CHECK(ngs_deliver(&s, &seq) == NGS_OK && seq == 2);
    CHECK(ngs_complete(&s, 2, 5, &a) == NGS_OK); CHECK(a.notify && a.status == 5); CHECK(s.failures == 1 && !s.disabled && !a.switched_off);
    // failure 2: expiry, then the late completion only releases
    CHECK(ngs_offer(&s, &disp, &mem1, 4096, 1220, 2712, 100)); CHECK(ngs_deliver(&s, &seq) == NGS_OK && seq == 3);
    CHECK(ngs_expire(&s, 3, 150, &a) == NGS_NONE);                                                 // not yet due
    CHECK(ngs_expire(&s, 2, 300, &a) == NGS_NONE);                                                 // stale timer
    CHECK(ngs_expire(&s, 3, 200, &a) == NGS_OK); CHECK(a.notify && a.status == NGS_STATUS_TIMEOUT && !a.release);
    CHECK(s.failures == 2 && s.expired == 1);
    CHECK(ngs_expire(&s, 3, 400, &a) == NGS_NONE);                                                 // expires once
    CHECK(!ngs_offer(&s, &disp, &mem2, 4096, 1220, 2712, 210));                                    // held until released
    CHECK(ngs_attach_map(&s, 3, &map1) == NGS_BAD);                                                // a map after expiry is dropped
    CHECK(ngs_complete(&s, 3, 0, &a) == NGS_OK); CHECK(a.release && !a.notify); CHECK(s.completions == 1);
    // failure 3: client death with a live swap: Aborted, presenter switched off
    CHECK(ngs_deliver(&s, &seq) == NGS_NONE);   // client waiting again
    CHECK(ngs_offer(&s, &disp, &mem1, 4096, 1220, 2712, 300));
    CHECK(ngs_abandon(&s, &a) == NGS_OK); CHECK(a.notify && a.status == NGS_STATUS_ABORTED && a.release);
    CHECK(s.failures == 3 && s.disabled && a.switched_off && s.abandoned == 1 && !s.gpu_client);
    // off for the boot: every offer refused (counted apart), a waiting client changes nothing
    CHECK(ngs_deliver(&s, &seq) == NGS_NONE);
    for (int i = 0; i < 5; ++i) CHECK(!ngs_offer(&s, &disp, &mem1, 4096, 1220, 2712, 400 + i));
    CHECK(s.refused_off == 5); CHECK(s.offers == 4);
    // abandon with an expired swap: release only, no second notification, no extra failure
    s = fresh(); ngs_ready(&s);
    CHECK(ngs_offer(&s, &disp, &mem1, 4096, 1220, 2712, 0)); CHECK(ngs_expire(&s, 1, 100, &a) == NGS_OK);
    CHECK(ngs_abandon(&s, &a) == NGS_OK); CHECK(a.release && !a.notify && s.failures == 1 && s.abandoned == 0);
    CHECK(ngs_abandon(&s, &a) == NGS_NONE);
    // not in GPU mode / offline: refused
    s = fresh(); s.gpu_mode = 0; ngs_ready(&s); CHECK(!ngs_offer(&s, &disp, &mem1, 1, 1, 1, 0));
    s = fresh(); s.online = 0; ngs_ready(&s); CHECK(!ngs_offer(&s, &disp, &mem1, 1, 1, 1, 0));
    CHECK(!ngs_offer(&s, 0, &mem1, 1, 1, 1, 0));
    // the switch-off happens exactly once
    s = fresh();
    int offs = 0;
    for (int i = 0; i < 6; ++i) {ngs_ready(&s); if (ngs_offer(&s, &disp, &mem1, 1, 1, 1, 0)) {ngs_deliver(&s, &seq); ngs_complete(&s, seq, 1, &a); offs += a.switched_off;}}
    CHECK(offs == 1 && s.failed == 3 && s.disabled);
    // hand-off gate: backboardd only, exact name
    CHECK(ngg_open_allowed("backboardd", 0x4148)); CHECK(ngg_call_allowed("backboardd"));
    CHECK(!ngg_open_allowed("SpringBoard", 0x4148)); CHECK(!ngg_call_allowed("SpringBoard"));
    CHECK(!ngg_open_allowed("backboardd2", 0x4148)); CHECK(!ngg_open_allowed("backboard", 0x4148)); CHECK(!ngg_open_allowed("", 0x4148));
    CHECK(!ngg_open_allowed(0, 0x4148)); CHECK(!ngg_call_allowed(0));
    CHECK(ngg_open_allowed("SpringBoard", 0x4147)); CHECK(ngg_open_allowed("Preferences", 0));   // other types unchanged
    // the [g8] row: latency buckets, percentiles, cpu count, the formatter, the success-only offer time
    {
        NgrCounters c; memset(&c, 0, sizeof c); char line[320];
        CHECK(ngr_pct(&c, 50) == 0 && ngr_pct(&c, 95) == 0);
        ngr_lat_add(&c, 3); CHECK(c.lat[0] == 1 && ngr_pct(&c, 50) == 4 && ngr_pct(&c, 95) == 4 && c.lat_max == 3);
        ngr_lat_add(&c, 4); CHECK(c.lat[0] == 2);                       // bounds are inclusive
        ngr_lat_add(&c, 5); CHECK(c.lat[1] == 1);
        for (unsigned i = 0; i < 16; ++i) ngr_lat_add(&c, 16);           // 19 samples: 2 <=4, 1 <=8, 16 <=17
        CHECK(c.lat_count == 19 && ngr_pct(&c, 50) == 17 && ngr_pct(&c, 10) == 4 && ngr_pct(&c, 11) == 8);
        ngr_lat_add(&c, 400); CHECK(c.lat[7] == 1 && c.lat_max == 400 && ngr_pct(&c, 100) == 400 && ngr_pct(&c, 95) == 17);
        ngr_lat_add(&c, 0x1ffffffffull); CHECK(c.lat_max == 0xffffffffu);
        c.offers = 30; c.completions = 21; c.failures = 1; c.abandoned = 1; c.expired = 2; c.refused = 5; c.refused_off = 0; c.stale = 1;
        c.waits = 40; c.wait_timeouts = 9; c.handoff_refused = 2; c.accel_refused = 3;
        CHECK(ngr_cpu(&c) == 9);
        CHECK(ngr_row(line, sizeof line, 120, &c) > 0);
        CHECK(!strcmp(line, "[g8] t=120 s presenter=on offers=30 done=21 failed=1 abandoned=1 expired=2 warm=0 refused=5 off-refused=0 stale=1 cpu=9 "
                            "waits=40 timeouts=9 lat p50<=17 p95<=4294967295 max=4294967295 ms (n=21) refused-callers=2/3"));
        c.off = 1; CHECK(ngr_row(line, sizeof line, 60, &c) > 0 && strstr(line, "presenter=off") != NULL);
        CHECK(ngr_row(line, 40, 60, &c) == -1);
        NgsState s = fresh(); NgsAction b; uint64_t q = 0;
        s.gpu_client = 1; CHECK(ngs_offer(&s, &disp, &mem1, 4096, 1080, 2400, 1000)); CHECK(ngs_deliver(&s, &q) == NGS_OK);
        CHECK(ngs_complete(&s, q, 0, &b) == NGS_OK && s.done_offered_ms == 1000);
        s.gpu_client = 1; CHECK(ngs_offer(&s, &disp, &mem1, 4096, 1080, 2400, 2000)); CHECK(ngs_deliver(&s, &q) == NGS_OK);
        CHECK(ngs_complete(&s, q, -1, &b) == NGS_OK && s.done_offered_ms == 1000);   // a failure does not move it
    }
    {   // G8a boot 2: warm-up. Boot 1's pattern (4 offers: 1 done at 94 ms, 3 expired) no longer switches off; swap 5's expiry counts.
        NgsState w = fresh(); NgsAction b; uint64_t q = 0; w.warmup_swaps = NGS_WARMUP_SWAPS;
        for (uint64_t i = 1; i <= 4; ++i) {
            w.gpu_client = 1; CHECK(ngs_offer(&w, &disp, &mem1, 4096, 1220, 2712, 1000 * i)); CHECK(ngs_deliver(&w, &q) == NGS_OK && q == i);
            if (i == 2) {CHECK(ngs_complete(&w, q, 0, &b) == NGS_OK && b.notify && !b.status); continue;}
            CHECK(ngs_expire(&w, q, 1000 * i + 100, &b) == NGS_OK && b.notify && b.status == NGS_STATUS_TIMEOUT && !b.switched_off);
            CHECK(ngs_complete(&w, q, 0, &b) == NGS_OK && b.release && !b.notify);   // the late completion releases, tells nobody
        }
        CHECK(w.warm == 3 && w.expired == 3 && w.failures == 0 && !w.disabled && w.completions == 1);
        {   // [g8w] warm-up timing: offer 1000, delivered 1001, late completion 1097 -> offer-deliver 1, deliver-complete 96, expired
            NgsState t = fresh(); NgsWarmFrame f; char row[128]; t.warmup_swaps = NGS_WARMUP_SWAPS;
            t.gpu_client = 1; CHECK(ngs_offer(&t, &disp, &mem1, 4096, 1220, 2712, 1000)); CHECK(ngs_deliver(&t, &q) == NGS_OK && q == 1);
            ngs_warm_delivered(&t, q, 1001);
            CHECK(ngs_expire(&t, q, 1100, &b) == NGS_OK && !b.switched_off);
            CHECK(ngs_complete(&t, q, 0, &b) == NGS_OK && ngs_warm_completed(&t, q, 0, 1097, &f));
            CHECK(!ngs_warm_completed(&t, q, 0, 1098, &f));                       // once per swap
            CHECK(ngr_warm_row(row, sizeof row, 1, &f) > 0 && !strcmp(row, "[g8w] swap=1 offer-deliver=1 deliver-complete=96 ms expired=1 status=0"));
            CHECK(ngr_warm_row(row, 20, 1, &f) == -1);
            NgsWarmFrame never = {5, 0, 0, 0, 0, 1, 0};                            // offered, never delivered
            CHECK(ngr_warm_row(row, sizeof row, 4, &never) > 0 && strstr(row, "offer-deliver=-1 deliver-complete=-1") != NULL);
            CHECK(ngs_warm_frame(&t, 0) == 0 && ngs_warm_frame(&t, 5) == 0 && ngs_warm_frame(&t, 4) != 0);   // only swaps 1..4
            ngs_warm_delivered(&t, 5, 1); CHECK(!ngs_warm_completed(&t, 5, 0, 2, &f));                        // swap 5: no row
            NgsState z = fresh(); CHECK(ngs_warm_frame(&z, 1) == 0);               // warm-up not set by the presenter: none
        }
        w.gpu_client = 1; CHECK(ngs_offer(&w, &disp, &mem1, 4096, 1220, 2712, 9000)); CHECK(ngs_deliver(&w, &q) == NGS_OK && q == 5);
        CHECK(ngs_expire(&w, 5, 9100, &b) == NGS_OK && w.failures == 1 && w.warm == 3);   // after the warm-up an expiry is a failure
        CHECK(ngs_complete(&w, 5, 0, &b) == NGS_OK);
        NgsState e = fresh(); e.warmup_swaps = NGS_WARMUP_SWAPS;   // a GPU error and a client death count during the warm-up
        e.gpu_client = 1; CHECK(ngs_offer(&e, &disp, &mem1, 4096, 1220, 2712, 0)); CHECK(ngs_deliver(&e, &q) == NGS_OK);
        CHECK(ngs_complete(&e, q, 5, &b) == NGS_OK && e.failures == 1 && e.failed == 1);
        e.gpu_client = 1; CHECK(ngs_offer(&e, &disp, &mem1, 4096, 1220, 2712, 10)); CHECK(ngs_abandon(&e, &b) == NGS_OK && e.failures == 2 && e.warm == 0);
        CHECK(NGS_WARMUP_SWAPS == 4u && NGS_DEADLINE_MS == 100u && NGS_FAILURE_LIMIT == 3u);
    }
    {   // G8a boot 1 judge (NativeGOPRow.h ngj_step)
        NgjGpu ok = {0, 0, 0};
        #define FAST(c, n) do { for (unsigned k = 0; k < (n); ++k) ngr_lat_add(&(c), 12); (c).completions += (n); (c).offers += (n); } while (0)
        {NgrJudge j = {0}; NgrCounters c = {0};   // a clean run: 600 rows of 200 fast swaps per minute -> verdict stays 0 (= 1)
         for (unsigned t = 60; t <= 600; t += 60) {FAST(c, 200); CHECK(ngj_step(&j, t, &c, &ok) == 0);}
         CHECK(j.verdict == 0 && j.window_p95 == 17);}
        {NgrJudge j = {0}; NgrCounters c = {0};   // -801: nothing completed by 180 s (not before)
         CHECK(ngj_step(&j, 120, &c, &ok) == 0); CHECK(ngj_step(&j, 180, &c, &ok) == -801); CHECK(j.at == 180);
         CHECK(ngj_step(&j, 240, &c, &ok) == 0 && j.verdict == -801);}   // logged once, the first stays
        {NgrJudge j = {0}; NgrCounters c = {0}; FAST(c, 50); c.off = 1; CHECK(ngj_step(&j, 60, &c, &ok) == -802);}
        {NgrJudge j = {0}; NgrCounters c = {0}; FAST(c, 50); NgjGpu g = {0, 0, 1000}; CHECK(ngj_step(&j, 60, &c, &g) == 0);
         g.pending_ms = 1001; CHECK(ngj_step(&j, 120, &c, &g) == -803);}
        {NgrJudge j = {0}; NgrCounters c = {0}; FAST(c, 50); NgjGpu g = {1, 0, 0}; CHECK(ngj_step(&j, 60, &c, &g) == -804);}
        {NgrJudge j = {0}; NgrCounters c = {0}; FAST(c, 50); NgjGpu g = {0, 1, 0}; CHECK(ngj_step(&j, 60, &c, &g) == -805);}
        {NgrJudge j = {0}; NgrCounters c = {0};   // -806 uses the window, not the totals
         FAST(c, 1000); CHECK(ngj_step(&j, 60, &c, &ok) == 0);
         for (unsigned k = 0; k < 9; ++k) ngr_lat_add(&c, 300);              // 9 slow swaps: below the 10-swap window minimum
         CHECK(ngj_step(&j, 120, &c, &ok) == 0 && j.window_p95 == 0);
         for (unsigned k = 0; k < 9; ++k) ngr_lat_add(&c, 12);
         ngr_lat_add(&c, 120);                                               // 10 swaps, p95 rank 10 = the 120 ms one -> bucket 250
         CHECK(ngj_step(&j, 180, &c, &ok) == -806 && j.window_p95 == 250);}
        {NgrJudge j = {0}; NgrCounters c = {0};   // 95 ms p95 is not slow (bucket 100 = at most 100 ms)
         for (unsigned k = 0; k < 20; ++k) {ngr_lat_add(&c, 95);}
         c.completions = c.offers = 20;
         CHECK(ngj_step(&j, 60, &c, &ok) == 0 && j.window_p95 == 100);}
        {NgrJudge j = {0}; NgrCounters c = {0}; FAST(c, 299);   // -807 only at 600 s: below the sample floor
         CHECK(ngj_step(&j, 540, &c, &ok) == 0); CHECK(ngj_step(&j, 600, &c, &ok) == -807);}
        {NgrJudge j = {0}; NgrCounters c = {0}; FAST(c, 300); CHECK(ngj_step(&j, 600, &c, &ok) == 0 && !j.verdict);}   // 300 offers, 0 CPU: pass
        {   // G8a boot 2's counters (idle UI): offers 870, refused 8, expired 6 of them 4 warm -> cpu after warm-up 10 of 878 frames = 1.1%: pass
            NgrJudge j = {0}; NgrCounters c = {0}; FAST(c, 864); c.offers = 870; c.refused = 8; c.expired = 6; c.warm = 4;
            CHECK(ngj_frames(&c) == 878 && ngj_cpu_after_warmup(&c) == 10 && ngj_coverage_ok(&c));
            CHECK(ngj_step(&j, 600, &c, &ok) == 0 && !j.verdict);
        }
        {   // coverage edge: 2% exactly passes, one more CPU copy fails; warm expiries are excused, other expiries are not
            NgrCounters c = {0}; c.offers = 1000; c.completions = 1000; c.refused = 0; c.expired = 20; c.warm = 0;
            CHECK(ngj_coverage_ok(&c)); c.expired = 21; CHECK(!ngj_coverage_ok(&c)); c.warm = 4; CHECK(ngj_coverage_ok(&c));
            NgrJudge j = {0}; NgrCounters d = {0}; FAST(d, 400); d.refused = 9; d.refused_off = 0;   // 9 of 409 = 2.2%
            CHECK(ngj_step(&j, 540, &d, &ok) == 0); CHECK(ngj_step(&j, 600, &d, &ok) == -807);
        }
        {NgrJudge j = {0}; NgrCounters c = {0}; NgjGpu g = {1, 1, 2000}; c.off = 1;   // order: the first rule wins
         CHECK(ngj_step(&j, 180, &c, &g) == -801);}
        CHECK(!strcmp(ngj_reason(-801), "no completed GPU swap by 180 s") && !strcmp(ngj_reason(-807), "fewer than 300 offers or more than 2% CPU copies by 600 s") && !*ngj_reason(1));
        #undef FAST
    }
    if (fails) {printf("check-gop-swap: %d failures\n", fails); return 1;}
    printf("PASS check-gop-swap: offer/deliver/complete, double offer, stale+duplicate completion, GPU failure, expiry + late completion, "
           "client death, 3-failure switch-off (once), refusals while off; hand-off gate (backboardd only); G8a judge -801..-807; warm-up (first 4 swaps)\n");
    return 0;
}
