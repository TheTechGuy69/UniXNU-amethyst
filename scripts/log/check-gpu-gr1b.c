// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test for GR-1b's decisions (AmethystGpuGR.h agy_*, agz_halt_*, agz_watch, agz_lost_expected) on a small model of the phone, polled every
// 100 ms as the hold does. The owner's cases (2026-12-24, D7): still screen, moving screen, really dead GPU, second reset in the same boot, hang
// during a reset, reset failing at each step, two suspects at once; plus no WebKit, a natural hang, a busy GPU, the restart's 20 s limit.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ShengGmu.h"
#include "AmethystGpuG4e.h"
#include "AmethystGpuG4f.h"
#include "AmethystGpuG5.h"
#include "AmethystGpuCx.h"
#include "AmethystGpuGR.h"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
#define NEVER 0xffffffffffffull
struct phone {
    // what the scenario does
    uint64_t taps[8], webkit_at, natural[8], finish_ms;   // finish_ms: how long a sent frame takes
    unsigned moving, dead_after_reset, inject, busy_tries, second_suspect, wrong_owner, no_detect, abort_first, slow_reset, watch;
    int fail_reset, fail_recovery;
    uint64_t trouble_at; unsigned trouble;                 // at trouble_at: 1 failure, 2 devlost, 3 exit, 4 error, 5 closed, 6 presenter off
    // state
    struct agy_in in; uint64_t offered_at, hung_at; unsigned hung, armed, resets, recoveries, arms, disarms, releases, stops, verdicts, dead;
    uint64_t reset_ms[4], recover_ms[8], arm_ms, inject_ms, stop_ms, verdict_ms, frame2_ms;
    struct agy m;
};
static void run(struct phone *p, uint64_t until) {
    p->in = (struct agy_in){0};
    if (!p->finish_ms) p->finish_ms = 40;
    agy_init(&p->m, (int)p->inject, &p->in);
    p->m.watch = p->watch;
    for (uint64_t t = 0; t <= until; t += 100) {
        struct agy_in *in = &p->in;
        in->ms = t;
        // iOS: a frame when the owner taps, or every poll on a moving screen; none while the GPU hangs
        unsigned wants = p->moving;
        for (unsigned i = 0; i < 8; ++i) wants |= p->taps[i] && p->taps[i] == t;
        if (in->offers > in->done && !p->hung && !p->dead && t - p->offered_at >= p->finish_ms) in->done = in->offers;
        if (wants && in->offers == in->done && !p->hung) {++in->offers; p->offered_at = t;}
        // WebKit's next submission
        if (p->armed && p->webkit_at && t >= p->webkit_at) {p->armed = 0; in->injected = 1; p->hung = 1; p->hung_at = t; p->inject_ms = t;}
        for (unsigned i = 0; i < 8; ++i) if (p->natural[i] && p->natural[i] == t) {p->hung = 1; p->hung_at = t;}
        if (p->hung && !p->no_detect && t - p->hung_at == 2500) ++in->hangs;
        if (p->trouble_at && t == p->trouble_at) switch (p->trouble) {
            case 1: ++in->failures; break; case 2: in->devlost = 1; break; case 3: ++in->exits; break; case 4: ++in->errors; break;
            case 5: in->closed = 1; break; case 6: in->presenter_off = 1; break; default: break;}
        const int act = agy_step(&p->m, in);
        switch (act) {
        case AGY_DO_RESET:
            if (p->resets < 4) p->reset_ms[p->resets] = t;
            ++p->resets;
            if (p->hung || p->busy_tries) {if (p->busy_tries) --p->busy_tries; (void)agy_reset_result(&p->m, in, -850, 500000); break;}   // a stuck or long job: the driver finds the GPU busy
            if (p->dead_after_reset == 1) p->dead = 1;
            if (agy_reset_result(&p->m, in, p->fail_reset, p->slow_reset ? 2100000u : 215000u) == AGY_DO_STOP) {++p->stops; p->stop_ms = t;}
            break;
        case AGY_DO_ARM: ++p->arms; p->armed = 1; p->arm_ms = t; agy_armed(&p->m, in, 1); break;
        case AGY_DO_DISARM: ++p->disarms; p->armed = 0; agy_disarmed(&p->m, in, in->injected != 0); break;
        case AGY_DO_RELEASE: ++p->releases; p->hung = 0; in->injected = 0; break;
        case AGY_DO_RECOVER: {
            if (p->recoveries < 8) p->recover_ms[p->recoveries] = t;
            if (p->abort_first) {p->abort_first = 0; p->hung = 0; (void)agy_recovered(&p->m, in, 0, 1, 1, 0); break;}
            ++p->recoveries;
            const unsigned was = in->injected;
            p->hung = 0; in->injected = 0;
            if (p->dead_after_reset == 2) p->dead = 1;
            if (agy_recovered(&p->m, in, p->fail_recovery, 0, was ? !p->wrong_owner : 1, 230000) == AGY_DO_STOP) {++p->stops; p->stop_ms = t; break;}
            if (p->second_suspect) {--p->second_suspect; p->hung = 1; p->hung_at = t;}   // the next job hangs too
            break;}
        case AGY_DO_STOP: ++p->stops; p->stop_ms = t; p->dead = 1; break;
        case AGY_DO_VERDICT: ++p->verdicts; p->verdict_ms = t; break;
        default: break;
        }
    }
}
#define P(...) struct phone p = {__VA_ARGS__}
int main(void) {
    unsigned cases = 0;
    // still screen, nobody taps: not judged, no injection, no stop, no full pass
    {P(.inject = 1, .webkit_at = 1); run(&p, 900000);
     CHECK(p.resets == 1 && p.reset_ms[0] == 240000 && !p.arms && !p.stops && p.verdicts == 1 && p.m.skip == AGY_SKIP_FRAME && agy_verdict(&p.m) == -848);
     CHECK(p.verdict_ms == 240000 + 60000 + 120000); ++cases;}
    // the owner's boot: taps after both prompts, WebKit working: everything in order, once
    {P(.inject = 1, .taps = {250000, 330000}, .webkit_at = 320000); run(&p, 900000);
     CHECK(p.resets == 1 && p.arms == 1 && p.arm_ms >= 250000 + 60000 && p.arm_ms <= 250000 + 60300 && p.inject_ms == 320000 && p.recoveries == 1 && p.recover_ms[0] == 322500);
     CHECK(!p.stops && !p.releases && !p.disarms && p.m.frames_ok == 2 && p.m.injected_done && p.verdicts == 1 && agy_verdict(&p.m) == 1); ++cases;}
    // moving screen
    {P(.inject = 1, .moving = 1, .webkit_at = 1); run(&p, 900000);
     CHECK(p.arms == 1 && p.recoveries == 1 && !p.stops && agy_verdict(&p.m) == 1 && p.verdict_ms < 240000 + 60000 + 3000 + 120000 + 1000); ++cases;}
    // no frame after the hang's recovery: not judged
    {P(.inject = 1, .taps = {250000}, .webkit_at = 320000); run(&p, 900000);
     CHECK(p.recoveries == 1 && !p.stops && p.m.frames_ok == 1 && p.m.frames_none == 1 && agy_verdict(&p.m) == -848); ++cases;}
    // a tap in the last moment still gets its 2 s; one frame of 1.9 s passes, of 2.1 s is a real -861
    {P(.inject = 1, .taps = {299900, 400000}, .webkit_at = 380000, .finish_ms = 1900); run(&p, 900000); CHECK(!p.stops && agy_verdict(&p.m) == 1); ++cases;}
    {P(.inject = 1, .taps = {250000}, .webkit_at = 1, .finish_ms = 2100); run(&p, 900000); CHECK(p.stops == 1 && p.m.stop == -861 && p.stop_ms == 252000 && !p.arms); ++cases;}
    // really dead GPU: found by our own job (the driver's -867), or by the sent frame when that lied
    {P(.inject = 1, .taps = {250000}, .fail_reset = -867); run(&p, 900000); CHECK(p.stops == 1 && p.m.stop == -867 && p.stop_ms == 240000 && !p.arms && !p.verdicts && agy_verdict(&p.m) == -867); ++cases;}
    {P(.inject = 1, .taps = {250000}, .webkit_at = 1, .dead_after_reset = 1); run(&p, 900000); CHECK(p.stops == 1 && p.m.stop == -861 && !p.arms); ++cases;}
    {P(.inject = 1, .taps = {250000, 330000}, .webkit_at = 320000, .dead_after_reset = 2); run(&p, 900000); CHECK(p.stops == 1 && p.m.stop == -861 && p.recoveries == 1); ++cases;}
    // a frame sent BEFORE the reset proves nothing: only a later one counts
    {P(.inject = 1, .taps = {239900}, .finish_ms = 500, .webkit_at = 1); run(&p, 900000); CHECK(p.m.frames_ok == 0 && p.m.frames_none == 1 && !p.arms); ++cases;}
    // a hang during the planned reset: the driver finds the GPU busy, touches nothing; the hang is recovered, the reset runs after it, no injection
    {P(.inject = 1, .moving = 1, .webkit_at = 1, .natural = {239500}); run(&p, 900000);
     CHECK(p.resets == 2 && p.reset_ms[1] >= 245000 && p.recoveries == 1 && p.recover_ms[0] == 242000 && !p.arms && !p.stops && p.m.resets == 1 && p.m.skip == AGY_SKIP_HANG && agy_verdict(&p.m) == -843); ++cases;}
    // busy twice, then idle; busy three times: given up, not a stop
    {P(.inject = 1, .moving = 1, .webkit_at = 1, .busy_tries = 2); run(&p, 900000); CHECK(p.resets == 3 && p.reset_ms[2] == 250000 && agy_verdict(&p.m) == 1); ++cases;}
    {P(.inject = 1, .moving = 1, .webkit_at = 1, .busy_tries = 9); run(&p, 900000); CHECK(p.resets == 3 && !p.arms && !p.stops && p.verdicts == 1 && p.m.skip == AGY_SKIP_BUSY && agy_verdict(&p.m) == -850); ++cases;}
    // a hang while a hang is recovered / two suspects: the second one is recovered as its own hang; the fourth stops
    {P(.inject = 1, .moving = 1, .webkit_at = 1, .second_suspect = 1); run(&p, 900000); CHECK(p.recoveries == 2 && !p.stops && p.m.injected_done && agy_verdict(&p.m) == 1); ++cases;}
    {P(.inject = 1, .moving = 1, .webkit_at = 1, .second_suspect = 9); run(&p, 900000); CHECK(p.recoveries == 3 && p.stops == 1 && p.m.stop == -849); ++cases;}
    // a real hang at any time: before the reset, in the frame wait, in the gap, while armed, after the verdict
    {static const uint64_t at[] = {100000, 241000, 280000};
     for (unsigned i = 0; i < 3; ++i, ++cases) {P(.inject = 1, .moving = i != 1, .webkit_at = 1, .natural = {at[i]}); run(&p, 900000);
         CHECK(p.recoveries == 1 && !p.arms && !p.stops && p.resets == 1 && p.m.skip == AGY_SKIP_HANG && agy_verdict(&p.m) == (i == 1 ? -848 : -843));}}
    {P(.inject = 1, .moving = 1, .natural = {330000}); run(&p, 900000); CHECK(p.arms == 1 && p.recoveries == 1 && !p.m.injected_done && p.m.skip == AGY_SKIP_HANG && agy_verdict(&p.m) == -843); ++cases;}
    {P(.inject = 1, .moving = 1, .webkit_at = 1, .natural = {600000}); run(&p, 900000); CHECK(p.recoveries == 2 && p.verdicts == 1 && p.m.state == AGY_DONE && !p.stops); ++cases;}
    // the job finished by itself between the hangcheck and the reset: nothing reset, everything goes on
    {P(.inject = 1, .moving = 1, .webkit_at = 1, .natural = {100000}, .abort_first = 1); run(&p, 900000); CHECK(p.recoveries == 1 && p.arms == 1 && agy_verdict(&p.m) == 1); ++cases;}
    // WebKit without GPU work: -846, nothing injected, no stop
    {P(.inject = 1, .moving = 1); run(&p, 900000); CHECK(p.arms == 1 && p.disarms == 1 && !p.recoveries && !p.stops && p.m.skip == AGY_SKIP_WEBKIT && agy_verdict(&p.m) == -846); ++cases;}
    // WebKit submits between the last poll and the disarm: still its hang
    {struct agy m; struct agy_in in = {0}; agy_init(&m, 1, &in); m.state = AGY_ARMED; in.ms = AGY_ARM_MS; CHECK(agy_step(&m, &in) == AGY_DO_DISARM); agy_disarmed(&m, &in, 1); CHECK(m.state == AGY_HUNG && !m.soft); ++cases;}
    // the driver refuses to arm
    {struct agy m; struct agy_in in = {0}; agy_init(&m, 1, &in); m.resets = 1; m.state = AGY_GAP; in.ms = AGY_GAP_MS; CHECK(agy_step(&m, &in) == AGY_DO_ARM); agy_armed(&m, &in, 0); CHECK(m.state == AGY_AFTER && m.skip == AGY_SKIP_ARM && agy_verdict(&m) == -841); ++cases;}
    // the hang is never detected: the CPU ends it after 10 s: -841, no stop
    {P(.inject = 1, .moving = 1, .webkit_at = 1, .no_detect = 1); run(&p, 900000); CHECK(p.releases == 1 && !p.recoveries && !p.stops && agy_verdict(&p.m) == -841); ++cases;}
    {P(.inject = 1, .moving = 1, .webkit_at = 1, .wrong_owner = 1); run(&p, 900000); CHECK(!p.stops && agy_verdict(&p.m) == -847); ++cases;}
    {P(.inject = 1, .moving = 1, .webkit_at = 1, .slow_reset = 1); run(&p, 900000); CHECK(!p.stops && agy_verdict(&p.m) == -862); ++cases;}
    // the injection's bit off: the planned reset alone can pass
    {P(.moving = 1, .webkit_at = 1); run(&p, 900000); CHECK(!p.arms && p.resets == 1 && p.m.skip == AGY_SKIP_OFF && agy_verdict(&p.m) == 1); ++cases;}
    {P(.webkit_at = 1); run(&p, 900000); CHECK(!p.arms && agy_verdict(&p.m) == -848); ++cases;}
    // recovery alone (hb1, w6-fast): which bits do what; a whole boot with no hang does nothing at all, however long and whatever happens
    CHECK(agz_bits(0u) == 0u && agz_bits(784375u) == 0u && agz_bits(AGZ_BIT_PLANNED | AGZ_BIT_INJECT) == 0u && agz_bits(1832951u) == AGZ_BIT_RECOVERY &&
          agz_bits(AGZ_BIT_RECOVERY | AGZ_BIT_INJECT) == AGZ_BIT_RECOVERY && agz_bits(3929527u) == (AGZ_BIT_RECOVERY | AGZ_BIT_PLANNED) &&
          agz_bits(8124407u) == (AGZ_BIT_RECOVERY | AGZ_BIT_PLANNED | AGZ_BIT_INJECT) && agz_be6_skip(1832951u)); ++cases;
    {P(.watch = 1, .moving = 1, .webkit_at = 1); run(&p, 3600000); CHECK(!p.resets && !p.arms && !p.recoveries && !p.stops && !p.verdicts && p.m.state == AGY_WAIT); ++cases;}
    // a real hang at any time is recovered, then it waits for the next one; the fourth stops, a dead GPU stops
    {static const uint64_t at[] = {1000, 100000, 240000, 2000000};
     for (unsigned i = 0; i < 4; ++i, ++cases) {P(.watch = 1, .moving = i != 3, .natural = {at[i]}); run(&p, 3600000);
         CHECK(p.recoveries == 1 && p.recover_ms[0] == at[i] + 2500 && !p.resets && !p.arms && !p.stops && !p.verdicts && p.m.state == AGY_WAIT);}}
    {P(.watch = 1, .moving = 1, .natural = {100000, 900000, 1500000}); run(&p, 3600000); CHECK(p.recoveries == 3 && !p.stops && !p.resets && p.m.state == AGY_WAIT); ++cases;}
    {P(.watch = 1, .moving = 1, .natural = {100000, 900000, 1500000, 2000000}); run(&p, 3600000); CHECK(p.recoveries == 3 && p.stops == 1 && p.m.stop == -849); ++cases;}
    {P(.watch = 1, .taps = {110000}, .natural = {100000}, .dead_after_reset = 2); run(&p, 3600000); CHECK(p.recoveries == 1 && p.stops == 1 && p.m.stop == -861); ++cases;}
    {P(.watch = 1, .moving = 1, .natural = {100000}, .fail_recovery = -855); run(&p, 3600000); CHECK(p.stops == 1 && p.m.stop == -855); ++cases;}
    // a failure at each step, of the planned reset and of the hung one: a stop with its code; the same boot's planned reset had passed
    {static const int codes[] = {-842, -851, -852, -853, -854, -855, -856, -857, -858, -859, -860, -864, -865, -866, -867};
     for (unsigned i = 0; i < sizeof codes / sizeof *codes; ++i) {
         {P(.inject = 1, .moving = 1, .webkit_at = 1, .fail_reset = codes[i]); run(&p, 900000); CHECK(p.stops == 1 && p.m.stop == codes[i] && !p.arms && !p.verdicts && agy_verdict(&p.m) == codes[i]);}
         {P(.inject = 1, .moving = 1, .webkit_at = 1, .fail_recovery = codes[i]); run(&p, 900000); CHECK(p.stops == 1 && p.m.stop == codes[i] && p.m.resets == 1 && p.arms == 1 && !p.verdicts);}
         const struct agz_stop_plan s = agz_after_stop(codes[i], 300); CHECK(s.code == codes[i] && s.sink && s.freeze && s.closed_reset && s.restart_at == 360);
         cases += 2;
     }}
    // trouble after the hang: only the verdict, never a stop
    {static const int want[] = {0, -863, -844, -844, -840, -863, -845};
     for (unsigned k = 1; k <= 6; ++k, ++cases) {P(.inject = 1, .moving = 1, .webkit_at = 1, .trouble = k, .trouble_at = 350000); run(&p, 900000); CHECK(!p.stops && p.verdicts == 1 && agy_verdict(&p.m) == want[k]);}}
    // the service closes (heat, a fault) while the plan runs: the verdict at once, nothing more is tried, never a stop
    {static const uint64_t at[] = {245000, 280000, 311000};
     for (unsigned i = 0; i < 3; ++i, ++cases) {P(.inject = 1, .taps = {i ? 250000 : 0}, .webkit_at = 700000, .natural = {at[i] + 5000}, .trouble = 5, .trouble_at = at[i]); run(&p, 900000);
         CHECK(!p.stops && !p.recoveries && p.verdicts == 1 && p.verdict_ms == at[i] && agy_verdict(&p.m) == -863);}}
    // ---- the hung GPU's bus halt guard ----
    {struct agz_halt g = {0};
     CHECK(AGZ_RBBM_HALT == 0x0au * 4u && AGZ_RBBM_HALT_ACK == 0x0bu * 4u && AG5F_SQE_CNTL == 0x0815u * 4u);
     CHECK(!agz_halt_allow(&g, AG4D_WIN_GPU, AGZ_RBBM_HALT, 1u) && g.refused == 1 && !agz_halt_allow(&g, AG4D_WIN_GPU, AG5F_SQE_CNTL, 3u));
     g = (struct agz_halt){0}; CHECK(!agz_halt_allow(&g, AG4D_WIN_GPU, AG5F_SQE_CNTL, 1u));
     g = (struct agz_halt){0}; CHECK(!agz_halt_allow(&g, AG4D_WIN_GMU, AG5F_SQE_CNTL, 3u));
     g = (struct agz_halt){0}; CHECK(agz_halt_allow(&g, AG4D_WIN_GPU, AG5F_SQE_CNTL, 3u) && !agz_halt_allow(&g, AG4D_WIN_GPU, 0x16u * 4u, 1u));   // the A6xx register
     g = (struct agz_halt){0}; CHECK(agz_halt_allow(&g, AG4D_WIN_GPU, AG5F_SQE_CNTL, 3u) && agz_halt_allow(&g, AG4D_WIN_GPU, AGZ_RBBM_HALT, 1u) && !agz_halt_allow(&g, AG4D_WIN_GPU, AGZ_RBBM_HALT, 1u));}
    // ---- the restart's limit: flush at 20 s, the direct reset as soon as that is done, at 22 s in any case ----
    CHECK(agz_watch(0, 0) == AGZ_WATCH_WAIT && agz_watch(19999, 1) == AGZ_WATCH_WAIT && agz_watch(20000, 0) == AGZ_WATCH_FLUSH && agz_watch(21999, 0) == AGZ_WATCH_FLUSH);
    CHECK(agz_watch(20001, 1) == AGZ_WATCH_RESET && agz_watch(22000, 0) == AGZ_WATCH_RESET);
    CHECK(agz_countdown(300, 360) == 60 && agz_countdown(359, 360) == 1 && agz_countdown(360, 360) == 0 && agz_countdown(400, 360) == 0);
    // ---- whose lost device is expected ----
    CHECK(agz_lost_expected("com.apple.WebKit", "com.apple.WebKit") && agz_lost_expected("com.apple.WebKit", "com.apple.WebKi") && !agz_lost_expected("com.apple.WebKit", "backboardd"));
    CHECK(!agz_lost_expected("", "backboardd") && !agz_lost_expected("", "") && !agz_lost_expected(0, "x") && !agz_lost_expected("Notes", "NotesX") && agz_lost_expected("Notes", "Notes") && !agz_lost_expected("com.apple.WebKit", "com.apple.mobile"));
    printf("PASS check-gpu-gr1b: %u cases: still/moving screen, dead GPU, second reset, hang during a reset, each step failing twice, two suspects, no WebKit, busy, natural hangs; halt guard, 20 s limit\n", cases);
    return 0;
}
