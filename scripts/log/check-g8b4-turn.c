// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8b-4 (PLAN-gpu-G8.md §13.15): host test of NativeAdrenoTurn.h (NativeAdreno): the owner's quantum, the display first, the fair bound, only
// the chosen waiter drains, lapse, starvation, the switch cost histogram; plus a simulation of three processes that all want the GPU (no
// process starves, the display's waits stay short). Built by build-gpu-g8b4.py with -I <tree> (and against each mutant).
#include "NativeAdrenoTurn.h"
#include <stdio.h>
#include <stdlib.h>

static int failures;
#define CHECK(c) do {if (!(c)) {printf("FAIL line %d: %s\n", __LINE__, #c); ++failures;}} while (0)
static char A, B, D, S, P;   // address spaces (only compared)

static void switched(struct NativeAdrenoTurn *t, const void *vm, uint64_t now) {(void)nat_switched(t, vm, nat_tag("x"), 0, now);}

static void quantum(void) {
    struct NativeAdrenoTurn t = {0};
    switched(&t, &A, 1000000);
    CHECK(nat_admit(&t, &B, &A, 1, 0, 0, 1001000) == NAT_WAIT);      // the owner's quantum runs, the GPU is busy
    CHECK(nat_admit(&t, &A, &A, 2, 0, 0, 1002000) == NAT_GO);        // the owner keeps submitting in its quantum
    CHECK(nat_admit(&t, &A, &A, 2, 0, 0, 1007999) == NAT_GO);
    CHECK(nat_admit(&t, &A, &A, 2, 0, 0, 1008000) == NAT_YIELD);     // quantum over, B waits: the owner yields
    CHECK(nat_admit(&t, &B, &A, 1, 0, 0, 1008000) == NAT_SWITCH);    // B is next and drains
    CHECK(nat_switched(&t, &B, 1, 500, 1009000) == 500);
    CHECK(t.owner == &B && nat_find(&t, &B) < 0);
    CHECK(nat_admit(&t, &A, &B, 2, 0, 0, 1009500) == NAT_WAIT);      // B's quantum now
    // alone: the owner never yields
    struct NativeAdrenoTurn u = {0};
    switched(&u, &A, 0);
    CHECK(nat_admit(&u, &A, &A, 2, 0, 0, 50000000) == NAT_GO);
}
static void idle(void) {
    struct NativeAdrenoTurn t = {0};
    switched(&t, &A, 1000000);
    CHECK(nat_admit(&t, &B, &A, 1, 0, 1, 1001000) == NAT_SWITCH);    // nothing queued: no reason to wait out the quantum
}
static void display_first(void) {
    struct NativeAdrenoTurn t = {0};
    switched(&t, &A, 0);
    CHECK(nat_admit(&t, &S, &A, 3, 0, 0, 100000) == NAT_SWITCH);     // S alone and the quantum over: S drains
    CHECK(nat_tried(&t, &S, 1000, 101000) == 0);                     // the drain did not finish in time
    CHECK(nat_admit(&t, &D, &A, 4, 1, 0, 110000) == NAT_SWITCH);     // the display, newer, goes first
    CHECK(nat_jumped(&t, &D) == 1 && nat_jumped(&t, &S) == 0);
    CHECK(nat_admit(&t, &S, &A, 3, 0, 0, 111000) == NAT_WAIT);       // only the chosen waiter drains
    CHECK(nat_admit(&t, &A, &A, 2, 0, 0, 111000) == NAT_YIELD);
    // fair: S has waited NAT_FAIR_US: it goes before the display
    CHECK(nat_admit(&t, &S, &A, 3, 0, 0, 100000 + NAT_FAIR_US - 1) == NAT_WAIT);
    CHECK(nat_admit(&t, &S, &A, 3, 0, 0, 100000 + NAT_FAIR_US) == NAT_SWITCH);
    CHECK(nat_admit(&t, &D, &A, 4, 1, 0, 100000 + NAT_FAIR_US) == NAT_WAIT);
    CHECK(nat_tried(&t, &S, 1000, 100000 + NAT_FAIR_US + 5) == 0);   // a second try that did not finish
    CHECK(nat_switched(&t, &S, 3, 2000, 100000 + NAT_FAIR_US + 10) == 4000);   // all its tries: 1000 + 1000 + 2000
}
static void lapse_starve_gone(void) {
    struct NativeAdrenoTurn t = {0};
    switched(&t, &A, 0);
    CHECK(nat_admit(&t, &B, &A, 1, 0, 0, 1000000) == NAT_SWITCH);
    CHECK(nat_admit(&t, &A, &A, 2, 0, 0, 1000000 + 250000 - 1) == NAT_YIELD);
    CHECK(nat_admit(&t, &A, &A, 2, 0, 0, 1000000 + 250000) == NAT_GO);   // B stopped trying: gone
    CHECK(nat_find(&t, &B) < 0);
    // starvation: 5 s in total
    for (uint64_t now = 2000000; now < 2000000 + NAT_STARVE_US; now += 100000) {
        CHECK(nat_admit(&t, &B, &A, 1, 0, 0, now) == NAT_SWITCH);
        CHECK(nat_tried(&t, &B, 1000, now) == 0);
    }
    CHECK(nat_admit(&t, &B, &A, 1, 0, 0, 2000000 + NAT_STARVE_US) == NAT_SWITCH);
    CHECK(nat_tried(&t, &B, 1000, 2000000 + NAT_STARVE_US) == 1);
    CHECK(nat_find(&t, &B) < 0);                                     // it stops waiting
    CHECK(nat_tried(&t, &B, 1000, 2000000 + NAT_STARVE_US) == 0);    // not waiting: no second error
    // gone
    CHECK(nat_admit(&t, &B, &A, 1, 0, 0, 9000000) == NAT_SWITCH);
    nat_gone(&t, &B);
    CHECK(nat_find(&t, &B) < 0);
    nat_gone(&t, &A);
    CHECK(t.owner == 0 && t.owner_since_us == 0);
    // a switch outside the turns (the kernel table back): the new table's owner has no quantum
    struct NativeAdrenoTurn k = {0};
    switched(&k, &A, 1000000);
    CHECK(nat_admit(&k, &B, &A, 1, 0, 0, 1001000) == NAT_WAIT);
    CHECK(nat_admit(&k, &B, &P, 1, 0, 0, 1002000) == NAT_SWITCH);    // the table holds P now, not A
    CHECK(k.owner == &P);
}
static void full(void) {
    struct NativeAdrenoTurn t = {0};
    char vms[NAT_WAITERS + 1];
    switched(&t, &A, 0);
    for (unsigned i = 0; i < NAT_WAITERS; ++i) CHECK(nat_admit(&t, &vms[i], &A, i + 10, 0, 0, 1000) != NAT_FULL);
    CHECK(nat_admit(&t, &vms[NAT_WAITERS], &A, 99, 0, 0, 1000) == NAT_FULL);
}
static void cost(void) {
    CHECK(nat_bucket(0) == 0 && nat_bucket(99) == 0 && nat_bucket(100) == 1 && nat_bucket(199) == 1 && nat_bucket(200) == 2);
    CHECK(nat_bucket(100ull << 20) == NAT_BUCKETS - 1);
    uint32_t h[NAT_BUCKETS] = {0};
    CHECK(nat_percentile(h, 50) == 0);
    h[0] = 50; h[3] = 45; h[6] = 5;          // 100 waits
    CHECK(nat_percentile(h, 50) == 100);      // the 50th is still in bucket 0
    CHECK(nat_percentile(h, 51) == 800);
    CHECK(nat_percentile(h, 95) == 800);
    CHECK(nat_percentile(h, 96) == 6400);
    uint32_t h3[NAT_BUCKETS] = {0};
    h3[0] = 1; h3[2] = 1; h3[5] = 1;         // 3 waits: ranks round up
    CHECK(nat_percentile(h3, 50) == 400 && nat_percentile(h3, 95) == 3200);
    struct NativeAdrenoTurnCost c[NAT_COSTS] = {{0}};
    nat_cost_switch(c, 7, 150); nat_cost_switch(c, 7, 30000); nat_cost_submit(c, 7, 42); nat_cost_submit(c, 8, 43);
    CHECK(c[0].tag == 7 && c[0].switches == 2 && c[0].max_us == 30000 && c[0].hist[1] == 1 && c[0].hist[9] == 1 && c[0].submits == 1 && c[0].last_submit_ms == 42);
    CHECK(c[1].tag == 8 && c[1].submits == 1);
    for (uint64_t g = 100; g < 106; ++g) nat_cost_submit(c, g, 1);
    CHECK(nat_cost_slot(c, 200) == -1);
    CHECK(nat_tag("backboardd") == nat_tag("backboarXX") - (nat_tag("backboarXX") - nat_tag("backboar")));
    CHECK(nat_tag("") == 0 && nat_tag("ab") != 0);
}
// Three processes that always want the GPU: D (display) every 16 ms one 3 ms job, S and P a 6 ms job as soon as their last one finished.
// The GPU runs jobs in order; a switch succeeds only once it is idle (a busy GPU: the try times out after 1 ms). 20 s at 0.25 ms steps.
static void simulate(void) {
    struct NativeAdrenoTurn t = {0};
    const void *who[3] = {&D, &S, &P};
    uint64_t want[3] = {0, 0, 0}, last_go[3] = {0, 0, 0}, worst[3] = {0, 0, 0}, jobs[3] = {0, 0, 0};
    uint64_t gpu_busy_until = 0, job_done[3] = {0, 0, 0};
    const void *table = &D;
    switched(&t, &D, 0);
    for (uint64_t now = 0; now < 20000000; now += 250) {
        for (unsigned k = 0; k < 3; ++k) {
            const unsigned i = (unsigned)((now / 250 + k) % 3);   // a different order each step
            if (now < want[i] || now < job_done[i]) continue;
            const int idle = now >= gpu_busy_until;
            const int r = nat_admit(&t, who[i], table, i + 1, i == 0, idle, now);
            CHECK(r != NAT_FULL);
            if (r == NAT_SWITCH) {
                if (!idle) {CHECK(nat_tried(&t, who[i], 1000, now) == 0); continue;}
                (void)nat_switched(&t, who[i], i + 1, 0, now);
                table = who[i];
            } else if (r != NAT_GO) continue;
            const uint64_t len = i == 0 ? 3000 : 6000;
            gpu_busy_until = (gpu_busy_until > now ? gpu_busy_until : now) + len;
            job_done[i] = gpu_busy_until;
            const uint64_t waited = now - (want[i] > last_go[i] ? want[i] : last_go[i]);
            if (jobs[i] && waited > worst[i]) worst[i] = waited;
            last_go[i] = now; ++jobs[i];
            want[i] = i == 0 ? now + 16000 : now;
        }
    }
    printf("simulation: jobs D %llu S %llu P %llu; worst wait D %llu S %llu P %llu us\n", (unsigned long long)jobs[0], (unsigned long long)jobs[1],
           (unsigned long long)jobs[2], (unsigned long long)worst[0], (unsigned long long)worst[1], (unsigned long long)worst[2]);
    CHECK(jobs[0] > 900 && jobs[1] > 300 && jobs[2] > 300);   // everyone runs: D near its 1250 frames, S and P a fair share
    CHECK(worst[0] <= 40000);                                   // the display waits at most about 2 frames
    CHECK(worst[1] <= NAT_FAIR_US + 40000 && worst[2] <= NAT_FAIR_US + 40000);   // nobody starves: the fair bound plus a turn
}
int main(void) {
    quantum(); idle(); display_first(); lapse_starve_gone(); full(); cost(); simulate();
    if (failures) {printf("%d failures\n", failures); return 1;}
    printf("PASS check-g8b4-turn\n");
    return 0;
}
