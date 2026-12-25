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
    // G8a boot 4: an expiry, then the late completion (status 0): late, no failure; it only releases
    CHECK(ngs_offer(&s, &disp, &mem1, 4096, 1220, 2712, 100)); CHECK(ngs_deliver_at(&s, &seq, 103) == NGS_OK && seq == 3);
    s.swap.depth = 3;
    CHECK(ngs_expire(&s, 3, 150, &a) == NGS_NONE);                                                 // not yet due
    CHECK(ngs_expire(&s, 2, 300, &a) == NGS_NONE);                                                 // stale timer
    CHECK(ngs_expire(&s, 3, 200, &a) == NGS_OK); CHECK(a.notify && a.status == NGS_STATUS_TIMEOUT && !a.release);
    CHECK(s.failures == 1 && s.expired == 1 && !a.switched_off && !a.x_row);                       // the expiry itself is not a failure
    CHECK(ngs_expire(&s, 3, 400, &a) == NGS_NONE);                                                 // expires once
    CHECK(ngs_overdue(&s, 3, 999, &a) == NGS_NONE);                                                // not yet overdue
    CHECK(!ngs_offer(&s, &disp, &mem2, 4096, 1220, 2712, 210));                                    // held until released
    CHECK(ngs_attach_map(&s, 3, &map1) == NGS_BAD);                                                // a map after expiry is dropped
    CHECK(ngs_complete_at(&s, 3, 0, 234, &a) == NGS_OK); CHECK(a.release && !a.notify); CHECK(s.completions == 1);
    CHECK(s.late == 1 && s.failures == 1 && a.x_row && a.x.outcome == NGS_X_LATE && a.x.depth == 3);
    {char row[200]; CHECK(ngr_x_row(row, sizeof row, &a.x) > 0 &&
        !strcmp(row, "[g8x] swap=3 t=100 ms offer-deliver=3 deliver-done=131 ms offer-done=134 ms depth=3 late status=0")); CHECK(ngr_x_row(row, 30, &a.x) == -1);}
    CHECK(ngs_overdue(&s, 3, 1100, &a) == NGS_NONE);                                               // released: the second timer finds nothing
    // failure 2: an expired swap completed with an error (a GPU error): late-bad
    CHECK(ngs_deliver(&s, &seq) == NGS_NONE);
    CHECK(ngs_offer(&s, &disp, &mem1, 4096, 1220, 2712, 250)); CHECK(ngs_deliver(&s, &seq) == NGS_OK && seq == 4);
    CHECK(ngs_expire(&s, 4, 350, &a) == NGS_OK && s.failures == 1);
    CHECK(ngs_complete_at(&s, 4, 7, 400, &a) == NGS_OK && !a.notify && a.release && s.late_bad == 1 && s.late == 1 && s.failures == 2);
    CHECK(a.x_row && a.x.outcome == NGS_X_BAD && a.x.status == 7 && !s.disabled);
    // failure 3: client death with a live swap: Aborted, presenter switched off
    CHECK(ngs_deliver(&s, &seq) == NGS_NONE);   // client waiting again
    CHECK(ngs_offer(&s, &disp, &mem1, 4096, 1220, 2712, 300));
    CHECK(ngs_abandon(&s, &a) == NGS_OK); CHECK(a.notify && a.status == NGS_STATUS_ABORTED && a.release);
    CHECK(s.failures == 3 && s.disabled && a.switched_off && s.abandoned == 1 && !s.gpu_client);
    // off for the boot: every offer refused (counted apart), a waiting client changes nothing
    CHECK(ngs_deliver(&s, &seq) == NGS_NONE);
    for (int i = 0; i < 5; ++i) CHECK(!ngs_offer(&s, &disp, &mem1, 4096, 1220, 2712, 400 + i));
    CHECK(s.refused_off == 5); CHECK(s.offers == 5);
    // G8a boot 4: the client dies holding an expired swap: dead, one failure, no second notification
    s = fresh(); ngs_ready(&s);
    CHECK(ngs_offer(&s, &disp, &mem1, 4096, 1220, 2712, 0)); CHECK(ngs_expire(&s, 1, 100, &a) == NGS_OK);
    CHECK(ngs_abandon_at(&s, 500, &a) == NGS_OK); CHECK(a.release && !a.notify && s.failures == 1 && s.abandoned == 0 && s.dead == 1);
    CHECK(a.x_row && a.x.outcome == NGS_X_DEAD && !a.x.delivered);
    {char row[200]; CHECK(ngr_x_row(row, sizeof row, &a.x) > 0 && strstr(row, "offer-deliver=-1 deliver-done=-1 ms offer-done=500 ms depth=-1 dead ") != NULL);}
    CHECK(ngs_abandon(&s, &a) == NGS_NONE);
    // G8a boot 4: overdue: no completion by offer + 1000 ms is one failure (once), the swap still blocks offers; its late completion adds nothing
    s = fresh(); ngs_ready(&s);
    CHECK(ngs_offer(&s, &disp, &mem1, 4096, 1220, 2712, 5000)); CHECK(ngs_deliver_at(&s, &seq, 5001) == NGS_OK);
    CHECK(ngs_overdue(&s, 1, 6100, &a) == NGS_NONE);                                               // not expired yet: the deadline comes first
    CHECK(ngs_expire(&s, 1, 5100, &a) == NGS_OK && s.failures == 0);
    CHECK(ngs_overdue(&s, 1, 5999, &a) == NGS_NONE && ngs_overdue(&s, 2, 6000, &a) == NGS_NONE);
    CHECK(ngs_overdue(&s, 1, 6000, &a) == NGS_OK && s.overdue == 1 && s.failures == 1 && a.x_row && a.x.outcome == NGS_X_OVERDUE);
    {char row[200]; CHECK(ngr_x_row(row, sizeof row, &a.x) > 0 && strstr(row, "offer-deliver=1 deliver-done=-1 ms offer-done=1000 ms depth=-1 overdue ") != NULL);}
    CHECK(ngs_overdue(&s, 1, 7000, &a) == NGS_NONE && s.failures == 1);                           // once
    CHECK(!ngs_offer(&s, &disp, &mem2, 4096, 1220, 2712, 6100));                                   // still held
    CHECK(ngs_complete_at(&s, 1, 0, 7500, &a) == NGS_OK && a.release && !a.x_row && s.late == 0 && s.failures == 1);
    s = fresh(); ngs_ready(&s);                                                                    // overdue then dead / then an error: one failure
    CHECK(ngs_offer(&s, &disp, &mem1, 1, 1, 1, 0) && ngs_expire(&s, 1, 100, &a) == NGS_OK && ngs_overdue(&s, 1, 1000, &a) == NGS_OK);
    CHECK(ngs_abandon(&s, &a) == NGS_OK && s.failures == 1 && s.dead == 1 && !a.x_row);
    ngs_ready(&s); CHECK(ngs_offer(&s, &disp, &mem1, 1, 1, 1, 2000) && ngs_deliver(&s, &seq) == NGS_OK && ngs_expire(&s, 2, 2100, &a) == NGS_OK);
    CHECK(ngs_overdue(&s, 2, 3000, &a) == NGS_OK && ngs_complete(&s, 2, 9, &a) == NGS_OK && s.failures == 2 && s.late_bad == 1);
    // [g8x] rows: at most NGS_X_ROWS per boot (the counters keep counting)
    s = fresh();
    for (unsigned i = 1; i <= NGS_X_ROWS + 5; ++i) {
        ngs_ready(&s); CHECK(ngs_offer(&s, &disp, &mem1, 1, 1, 1, 1000 * i) && ngs_deliver(&s, &seq) == NGS_OK && ngs_expire(&s, seq, 1000 * i + 100, &a) == NGS_OK);
        CHECK(ngs_complete_at(&s, seq, 0, 1000 * i + 150, &a) == NGS_OK && a.x_row == (i <= NGS_X_ROWS));
    }
    CHECK(s.late == NGS_X_ROWS + 5 && s.failures == 0 && !s.disabled && s.x_rows == NGS_X_ROWS);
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
        NgrCounters c; memset(&c, 0, sizeof c); char line[448];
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
        c.late = 1; c.late_bad = 0; c.overdue = 0; c.dead = 0; c.presenter_failures = 2;
        CHECK(!strcmp(line, "[g8] t=120 s presenter=on offers=30 done=21 failed=1 abandoned=1 expired=2 warm=0 late=0 late-bad=0 overdue=0 dead=0 "
                            "failures=0 refused=5 off-refused=0 stale=1 cpu=9 "
                            "waits=40 timeouts=9 lat p50<=17 p95<=4294967295 max=4294967295 ms (n=21) refused-callers=2/3"));
        CHECK(ngr_row(line, sizeof line, 120, &c) > 0 && strstr(line, " expired=2 warm=0 late=1 late-bad=0 overdue=0 dead=0 failures=2 refused=5 ") != NULL);
        {   // a row with every counter at 10 digits (beyond any boot) fits the presenter's 448-byte buffer
            NgrCounters m = c; m.offers = m.completions = m.failures = m.abandoned = m.expired = m.warm = m.late = m.late_bad = m.overdue = m.dead = UINT32_MAX;
            m.presenter_failures = m.refused = m.refused_off = m.stale = m.waits = m.wait_timeouts = m.handoff_refused = UINT32_MAX; m.accel_refused = UINT32_MAX;
            CHECK(ngr_row(line, sizeof line, 4000000000u, &m) > 0);
        }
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
        CHECK(ngs_expire(&w, 5, 9100, &b) == NGS_OK && w.failures == 0 && w.warm == 3);   // boot 4: after the warm-up an expiry waits for its outcome
        CHECK(ngs_complete(&w, 5, 0, &b) == NGS_OK && w.late == 1 && b.x_row);            // late, no failure, a [g8x] row
        {   // warm-up swaps: no late count, no [g8x] row, and no overdue failure (boot 3: swap 1 took 809 ms)
            NgsState o = fresh(); o.warmup_swaps = NGS_WARMUP_SWAPS;
            o.gpu_client = 1; CHECK(ngs_offer(&o, &disp, &mem1, 1, 1, 1, 0) && ngs_deliver(&o, &q) == NGS_OK && ngs_expire(&o, 1, 100, &b) == NGS_OK);
            CHECK(ngs_overdue(&o, 1, 1000, &b) == NGS_OK && o.failures == 0 && o.overdue == 0 && !b.x_row);
            CHECK(ngs_complete(&o, 1, 0, &b) == NGS_OK && o.late == 0 && !b.x_row && o.warm == 1);
            o.gpu_client = 1; CHECK(ngs_offer(&o, &disp, &mem1, 1, 1, 1, 2000) && ngs_expire(&o, 2, 2100, &b) == NGS_OK);
            CHECK(ngs_abandon(&o, &b) == NGS_OK && o.failures == 1 && o.dead == 1 && !b.x_row);   // a client death still counts
        }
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
        {   // GR-1a2: a failed planned reset's own code, never -804; it replaces an earlier code; fakes alone -809; nothing: no verdict
            NgrJudge j = {0};
            CHECK(ngj_gr(&j, 60, 0, 0) == 0 && j.verdict == 0);
            CHECK(ngj_gr(&j, 240, -855, 500) == -855 && j.verdict == -855 && j.at == 240 && ngj_gr(&j, 300, -855, 900) == 0 && j.verdict == -855);
            CHECK(ngj_gr(&j, 300, 0, 900) == 0 && j.verdict == -855);                                 // a stop code stays
            NgrJudge k = {0}; NgrCounters c = {0}; FAST(c, 50); NgjGpu g = {0, 0, 0}; c.off = 1;
            CHECK(ngj_step(&k, 60, &c, &g) == -802 && ngj_gr(&k, 60, -865, 0) == -865 && k.verdict == -865);   // the stop is the cause
            NgrJudge f = {0}; CHECK(ngj_gr(&f, 60, 0, 1) == -809 && f.verdict == -809 && ngj_gr(&f, 120, -852, 1) == -852 && f.verdict == -852);
            CHECK(!strcmp(ngj_reason_all(-809), NGJ_FAKE_TEXT) && !strcmp(ngj_reason_all(-855), NGJ_GR_TEXT) && !strcmp(ngj_reason_all(-866), NGJ_GR_TEXT) &&
                  !strcmp(ngj_reason_all(-867), NGJ_GR_TEXT) && !strcmp(ngj_reason_all(-849), NGJ_GR_TEXT) && !strcmp(ngj_reason_all(-842), NGJ_GR_TEXT) &&
                  strcmp(ngj_reason_all(-868), NGJ_GR_TEXT) && !strcmp(ngj_reason_all(-846), NGJ_GR_SOFT_TEXT) && !strcmp(ngj_reason_all(-850), NGJ_GR_SOFT_TEXT) &&
                  !strcmp(ngj_reason_all(-863), NGJ_GR_SOFT_TEXT) && !strcmp(ngj_reason_all(-803), ngj_text[2]));
            // GR-1b: a soft code is the verdict only when nothing else failed; a later stop replaces it; a stop never changes
            NgrJudge w = {0}; CHECK(ngj_gr_soft(&w, 60, 0) == 0 && ngj_gr_soft(&w, 60, -846) == -846 && ngj_gr_soft(&w, 120, -841) == 0 && w.verdict == -846);
            CHECK(ngj_gr(&w, 180, -861, 0) == -861 && w.verdict == -861 && ngj_gr(&w, 240, -849, 0) == 0 && w.verdict == -861);
            NgrJudge x = {0}; x.verdict = -802; CHECK(ngj_gr_soft(&x, 60, -846) == 0 && x.verdict == -802);
        }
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
        {   // G8a boot 4: boot 3's counters under the new rules (3 post-warm-up expiries completed late, 0 failures): presenter stays on, pass
            NgrJudge j = {0}; NgrCounters c = {0}; FAST(c, 3201); c.offers = 3207; c.refused = 7; c.expired = 6; c.warm = 3; c.late = 3;
            CHECK(ngj_cpu_after_warmup(&c) == 10 && ngj_coverage_ok(&c) && ngj_step(&j, 600, &c, &ok) == 0 && !j.verdict);
        }
        {NgrJudge j = {0}; NgrCounters c = {0}; FAST(c, 500); c.overdue = 1; CHECK(ngj_step(&j, 60, &c, &ok) == -803);}   // overdue = -803 at once
        {NgrJudge j = {0}; NgrCounters c = {0}; FAST(c, 500); NgjGpu g = {0, 0, 1001}; c.expired = 1; CHECK(ngj_step(&j, 60, &c, &g) == -803);}
        {NgrJudge j = {0}; NgrCounters c = {0}; FAST(c, 500); c.presenter_failures = 1;   // -808: one failure, only judged at 600 s
         CHECK(ngj_step(&j, 540, &c, &ok) == 0); CHECK(ngj_step(&j, 600, &c, &ok) == -808);
         CHECK(!strcmp(ngj_reason(-808), "a presenter failure (GPU error, client death or no completion in 1000 ms) by 600 s") && !*ngj_reason(-809));}
        {NgrJudge j = {0}; NgrCounters c = {0}; FAST(c, 299); c.presenter_failures = 1; CHECK(ngj_step(&j, 600, &c, &ok) == -807);}   // -807 first
        {NgrJudge j = {0}; NgrCounters c = {0}; NgjGpu g = {1, 1, 2000}; c.off = 1;   // order: the first rule wins
         CHECK(ngj_step(&j, 180, &c, &g) == -801);}
        CHECK(!strcmp(ngj_reason(-801), "no completed GPU swap by 180 s") && !strcmp(ngj_reason(-807), "fewer than 300 offers or more than 2% CPU copies by 600 s") && !*ngj_reason(1));
        #undef FAST
    }
    {   // G8b-1: the [g8i] interval window
        static NgrInterval v; memset(&v, 0, sizeof v);
        char row[200];
        ngi_offer(&v, 1000000);                                   // the first offer: no interval yet
        CHECK(v.n == 0 && v.idle == 0);
        uint64_t t = 1000000;
        for (int i = 0; i < 90; ++i) {t += 16667; ngi_offer(&v, t);}   // 90 x 16.667 ms
        for (int i = 0; i < 10; ++i) {t += 33333; ngi_offer(&v, t);}   // 10 x 2 periods: 1 skipped each
        t += 50000; ngi_offer(&v, t);                                // 3 periods: 2 skipped
        t += 2000000; ngi_offer(&v, t);                              // a 2 s idle gap: out of the percentiles and skips
        CHECK(v.n == 101 && v.idle == 1 && v.skipped == 12 && v.max_us == 50000);
        CHECK(ngi_pct(&v, 50) == 16750 && ngi_pct(&v, 95) == 33500);
        CHECK(ngi_row(row, sizeof row, 60, &v, 7) > 0);
        CHECK(!strcmp(row, "[g8i] t=60 s intervals=101 p50<=16.75 p95<=33.50 max=50.00 ms skipped=12 (10.6%) idle-gaps=1 dropped=7"));
        // the window resets; the next interval spans the row; dropped = CPU copies since the last row
        CHECK(v.n == 0 && v.idle == 0 && v.skipped == 0 && v.max_us == 0 && v.last_us == t && v.cpu_base == 7);
        t += 16000; ngi_offer(&v, t);
        CHECK(v.n == 1 && v.hist[16000 / NGI_BIN_US] == 1);
        CHECK(ngi_row(row, sizeof row, 120, &v, 9) > 0 && strstr(row, " intervals=1 p50<=16.25 ") && strstr(row, " skipped=0 (0.0%) idle-gaps=0 dropped=2"));
        // empty window; a clock that does not advance makes no interval; 99.999 ms is the last bin, 100 ms idle
        CHECK(ngi_row(row, sizeof row, 180, &v, 9) > 0 && strstr(row, " intervals=0 p50<=0.00 p95<=0.00 max=0.00 ms skipped=0 (0.0%) idle-gaps=0 dropped=0"));
        ngi_offer(&v, t);
        CHECK(v.n == 0);
        t += NGI_IDLE_US - 1; ngi_offer(&v, t); CHECK(v.n == 1 && v.hist[NGI_BINS - 1] == 1 && v.skipped == 5);
        t += NGI_IDLE_US; ngi_offer(&v, t); CHECK(v.n == 1 && v.idle == 1);
        CHECK(ngi_row(row, 20, 240, &v, 9) == -1);                   // does not fit: -1
    }
    {   // GR-1b: the hang window. Three swaps go overdue / fail while the GPU is recovered: forgiven when it worked, counted when it did not
        for (int failed = 0; failed < 2; ++failed) {
            NgsState w = fresh(); w.gpu_client = 1;
            CHECK(ngs_offer(&w, &disp, &mem1, 4096, 1220, 2712, 1000) && ngs_deliver(&w, &seq) == NGS_OK && ngs_complete_at(&w, 1, 0, 1010, &a) == NGS_OK && w.last_done == 1);
            ngs_window(&w, 1, 0, &a); CHECK(!a.release && !a.notify && !a.switched_off);
            CHECK(ngs_offer(&w, &disp, &mem1, 4096, 1220, 2712, 2000) && ngs_deliver(&w, &seq) == NGS_OK);
            CHECK(ngs_expire(&w, 2, 2100, &a) == NGS_OK && a.notify && ngs_overdue(&w, 2, 3000, &a) == NGS_OK && w.overdue == 1 && !w.window_overdue && !w.failures);
            CHECK(ngs_complete_at(&w, 2, 5, 3300, &a) == NGS_OK && w.last_done == 1);                        // an error is not "finished"
            for (uint64_t q = 3; q < 5; ++q) {
                CHECK(ngs_ready(&w) == 0 && ngs_offer(&w, &disp, &mem1, 4096, 1220, 2712, 1000 * q + 1000) && ngs_deliver(&w, &seq) == NGS_OK);
                CHECK(ngs_complete_at(&w, q, 5, 1000 * q + 1010, &a) == NGS_OK && !a.switched_off && !w.disabled);
            }
            CHECK(w.window_failures == 3 && !w.failures);
            ngs_window(&w, 0, failed, &a);
            CHECK(!w.window && !w.window_failures && w.disabled == failed && a.switched_off == failed && w.failures == (failed ? 3u : 0u) && w.overdue == (failed ? 1u : 0u) && w.forgiven == (failed ? 0u : 3u));
            ngs_window(&w, 0, 1, &a); CHECK(w.failures == (failed ? 3u : 0u));                               // no window: nothing
            if (!failed) {   // a late completion counts as finished; after the window failures count again
                CHECK(ngs_ready(&w) == 0 && ngs_offer(&w, &disp, &mem1, 4096, 1220, 2712, 9000) && ngs_deliver(&w, &seq) == NGS_OK && w.offers == 5);
                CHECK(ngs_expire(&w, 5, 9100, &a) == NGS_OK && ngs_complete_at(&w, 5, 0, 9400, &a) == NGS_OK && w.last_done == w.offers && w.completions == 1 && w.late == 1);
                CHECK(ngs_ready(&w) == 0 && ngs_offer(&w, &disp, &mem1, 4096, 1220, 2712, 9500) && ngs_deliver(&w, &seq) == NGS_OK && ngs_complete_at(&w, 6, 5, 9510, &a) == NGS_OK && w.failures == 1);
            }
        }
    }
    {   // gr2b: gr2's own case. Two failures, then frame 3 waits behind WebKit's hung job: overdue at 1 s (the third failure), the hang called at 2.5 s
        #define GO(w, at) (ngs_ready(&(w)) == 0 && ngs_offer(&(w), &disp, &mem1, 4096, 1220, 2712, (at)))
        #define LATE(w, q, at) (GO(w, at) && ngs_deliver(&(w), &seq) == NGS_OK && seq == (q) && ngs_expire(&(w), (q), (at) + 100, &a) == NGS_OK && ngs_overdue(&(w), (q), (at) + 1000, &a) == NGS_OK)
        #define BAD(w, q, at) (GO(w, at) && ngs_deliver(&(w), &seq) == NGS_OK && ngs_complete_at(&(w), (q), 5, (at) + 10, &a) == NGS_OK)
        for (int rule = 0; rule < 2; ++rule) for (int how = 0; how < 3; ++how) {   // how: 0 another app's, recovered; 1 the recovery failed; 2 recovered, the display's own job
            NgsState w = fresh(); w.rule = rule;
            CHECK(BAD(w, 1, 1000) && BAD(w, 2, 2000) && w.failures == 2 && LATE(w, 3, 5000) && a.switched_off && w.disabled && w.overdue == 1);
            CHECK(ngs_undecided(&w, 6500) == rule && !ngs_undecided(&w, 5000 + NGS_UNDECIDED_MS));
            ngs_window(&w, 1, 0, &a);
            CHECK(w.disabled == !rule && w.failures == (rule ? 2u : 3u) && w.window_overdue == (rule ? 0u : 1u) && !ngs_undecided(&w, 6500) && w.held == rule);
            ngs_window(&w, 1, 0, &a); CHECK(w.failures == (rule ? 2u : 3u) && w.window_overdue == (rule ? 0u : 1u));   // opened twice: taken back once
            CHECK(ngs_complete_at(&w, 3, 0, 7700, &a) == NGS_OK && a.release);
            ngs_window(&w, 0, how == 0 ? NGS_WINDOW_OTHER : how == 1 ? 1 : 0, &a);
            const int kept = rule && how == 0;
            CHECK(w.disabled == !kept && w.failures == (kept ? 2u : 3u) && w.overdue == (kept ? 0u : 1u) && w.forgiven == (kept ? 1u : 0u) && a.switched_off == (rule && how != 0) && !w.held);
            CHECK(w.no_retry == (rule && how == 1) && GO(w, 8000) == kept);
        }
        {   // a late frame without a hang still counts; in the warm-up, or already finished when the hang is called: nothing to take back
            NgsState w = fresh(); w.rule = 1; CHECK(LATE(w, 1, 1000) && w.failures == 1 && ngs_complete_at(&w, 1, 0, 2500, &a) == NGS_OK);
            ngs_window(&w, 1, 0, &a); CHECK(w.failures == 1 && !w.held); ngs_window(&w, 0, NGS_WINDOW_OTHER, &a); CHECK(w.failures == 1 && w.overdue == 1 && !w.forgiven);
            NgsState u = fresh(); u.rule = 1; u.warmup_swaps = 4; CHECK(BAD(u, 1, 10) && LATE(u, 2, 1000) && u.failures == 1); u.overdue = 1; ngs_window(&u, 1, 0, &a); CHECK(u.failures == 1 && !u.held);
        }
        {   // the calm time: 60, 120, 240 s from the first refused frame, three tries, one failure after a try switches off again
            NgsState w = fresh(); w.rule = 1; uint64_t q = 0, t = 1000;
            for (; q < 3; t += 100) {++q; CHECK(BAD(w, q, t));}
            CHECK(w.disabled && w.offs == 1);
            for (unsigned k = 0; k < NGS_RETRIES; ++k) {
                const uint64_t calm = 60000ull << k;
                CHECK(!GO(w, t) && !GO(w, t + calm - 1) && w.disabled);
                if (!k) {   // a hang in between, or no waiting client: the time starts again
                    ngs_window(&w, 1, 0, &a); ngs_window(&w, 0, 0, &a); t += calm; CHECK(!GO(w, t) && !GO(w, t + calm - 1));
                    w.gpu_client = 0; t += calm; CHECK(!ngs_offer(&w, &disp, &mem1, 1, 1, 1, t)); CHECK(!GO(w, t) && !GO(w, t + calm - 1));
                }
                t += calm; ++q; CHECK(GO(w, t) && !w.disabled && w.retries == k + 1 && w.failures == NGS_FAILURE_LIMIT - 1 && w.ons == k + 1);
                CHECK(ngs_deliver(&w, &seq) == NGS_OK && seq == q && ngs_complete_at(&w, q, 0, t + 9, &a) == NGS_OK && a.status == 0);   // it works again
                ++q; CHECK(BAD(w, q, t + 20) && a.switched_off && w.disabled && w.offs == k + 2); t += 100;
            }
            CHECK(!GO(w, t) && !GO(w, t + 100000000) && w.disabled);   // no fourth
        }
        {   // the rule off: until reboot; after a failed recovery too
            NgsState w = fresh(); CHECK(BAD(w, 1, 1) && BAD(w, 2, 20) && BAD(w, 3, 40) && !GO(w, 100) && !GO(w, 100000000));
            NgsState v = fresh(); v.rule = 1; ngs_window(&v, 1, 0, &a); ngs_window(&v, 0, 1, &a);
            CHECK(BAD(v, 1, 1) && BAD(v, 2, 20) && BAD(v, 3, 40) && !GO(v, 100) && !GO(v, 100000000) && v.no_retry);
        }
        #undef GO
        #undef LATE
        #undef BAD
    }
    if (fails) {printf("check-gop-swap: %d failures\n", fails); return 1;}
    printf("PASS check-gop-swap: offer/deliver/complete, double offer, stale+duplicate completion, GPU failure, expiry + late completion, "
           "client death, 3-failure switch-off (once), refusals while off; hand-off gate (backboardd only); G8a judge -801..-808; warm-up (first 4 swaps); "
           "boot 4: late/late-bad/overdue/dead, [g8x] rows (first 32); G8b-1 [g8i] interval window\n");
    return 0;
}
