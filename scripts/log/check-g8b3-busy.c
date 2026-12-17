// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8b-3 (PLAN-gpu-G8.md §13.11): host test of NativeAdrenoBusy.h (busy instead of a timeout, its 2 s no-progress bound, the switch reservation
// and its 5 s starvation bound) and of NativeAdrenoStatusLog.h's busy count. Built by build-gpu-g8b3.py against the pinned NativeAdreno tree.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "NativeAdrenoBusy.h"
#include "NativeAdrenoStatusLog.h"
static int fails;
#define CHECK(c) do {if (!(c)) {printf("FAIL line %d: %s\n", __LINE__, #c); ++fails;}} while (0)
int main(void) {
    // busy streak: progress keeps it busy, 2 s without progress is a hang, the next busy starts again
    {
        struct NativeAdrenoBusy b; memset(&b, 0, sizeof b);
        CHECK(native_adreno_busy_step(&b, 10, 1000) == NATIVE_ADRENO_BUSY);
        CHECK(native_adreno_busy_step(&b, 10, 1000 + 1999999) == NATIVE_ADRENO_BUSY);
        CHECK(native_adreno_busy_step(&b, 11, 1000 + 1999999) == NATIVE_ADRENO_BUSY);        // progress at 2.000999 s
        CHECK(native_adreno_busy_step(&b, 11, 1000 + 1999999 + 1999999) == NATIVE_ADRENO_BUSY);
        CHECK(native_adreno_busy_step(&b, 11, 1000 + 1999999 + 2000000) == NATIVE_ADRENO_BUSY_HANG);
        CHECK(!b.active);
        CHECK(native_adreno_busy_step(&b, 11, 9000000) == NATIVE_ADRENO_BUSY);               // a new streak
        CHECK(b.since_us == 9000000 && b.progress_us == 9000000);
        CHECK(native_adreno_busy_end(&b, 9500000) == 500000);
        CHECK(native_adreno_busy_end(&b, 9600000) == 0);
        // progress all the time: never a hang, however long
        memset(&b, 0, sizeof b);
        for (uint32_t i = 0; i < 100; ++i) CHECK(native_adreno_busy_step(&b, i, (uint64_t)i * 1500000u) == NATIVE_ADRENO_BUSY);
    }
    // the switch reservation
    {
        struct NativeAdrenoBusy b; memset(&b, 0, sizeof b);
        int bb = 1, sb = 2;   // two address spaces
        const void *BB = &bb, *SB = &sb;
        CHECK(native_adreno_admit(&b, BB, BB, 0, 0) == NATIVE_ADRENO_ADMIT_GO);
        CHECK(native_adreno_admit(&b, SB, BB, 0, 0) == NATIVE_ADRENO_ADMIT_SWITCH);
        CHECK(native_adreno_switch_refused(&b, SB, 1000000) == 0);                           // SB waits from 1 s
        CHECK(native_adreno_admit(&b, BB, BB, 1000000 + 249999, 0) == NATIVE_ADRENO_ADMIT_YIELD);
        CHECK(native_adreno_admit(&b, BB, BB, 1000000 + 250000, 0) == NATIVE_ADRENO_ADMIT_GO);   // lapsed: SB stopped trying
        // G8b-3b: the render server never yields: let through while the reservation holds, an ordinary GO once it lapsed, a switch is still a switch
        CHECK(native_adreno_admit(&b, BB, BB, 1000000 + 249999, 1) == NATIVE_ADRENO_ADMIT_GO_EXEMPT);
        CHECK(native_adreno_admit(&b, BB, BB, 1000000 + 250000, 1) == NATIVE_ADRENO_ADMIT_GO);
        CHECK(native_adreno_admit(&b, BB, SB, 1000000 + 100, 1) == NATIVE_ADRENO_ADMIT_SWITCH);
        CHECK(native_adreno_admit(&b, SB, SB, 1000000 + 100, 1) == NATIVE_ADRENO_ADMIT_GO);
        CHECK(native_adreno_admit(&b, SB, BB, 1000000 + 100, 0) == NATIVE_ADRENO_ADMIT_SWITCH);  // the waiter itself still switches
        CHECK(native_adreno_admit(&b, SB, SB, 1000000 + 100, 0) == NATIVE_ADRENO_ADMIT_GO);      // and never yields to its own reservation
        // SB keeps trying every 50 ms: the reservation holds; at 5 s in total it is starved (a real error) and dropped
        uint64_t t = 1000000;
        int starved = 0;
        for (int i = 0; i < 200 && !starved; ++i) {t += 50000; starved = native_adreno_switch_refused(&b, SB, t);}
        CHECK(starved && t - 1000000 == 5000000);
        CHECK(b.switch_for == 0);
        CHECK(native_adreno_admit(&b, BB, BB, t, 0) == NATIVE_ADRENO_ADMIT_GO);
        // a lapsed reservation starts over (its total restarts)
        CHECK(native_adreno_switch_refused(&b, SB, 20000000) == 0);
        CHECK(native_adreno_switch_refused(&b, SB, 20000000 + 300000) == 0);
        CHECK(b.switch_since_us == 20300000);
        // another process takes over a reservation only once it lapsed
        CHECK(native_adreno_switch_refused(&b, BB, 20300000 + 100) == 0);
        CHECK(b.switch_for == BB);
        // done ends only its own
        native_adreno_switch_done(&b, SB); CHECK(b.switch_for == BB);
        native_adreno_switch_done(&b, BB); CHECK(b.switch_for == 0);
        CHECK(native_adreno_admit(&b, BB, BB, 20300000 + 200, 0) == NATIVE_ADRENO_ADMIT_GO);
    }
    // the status log counts busy apart (not an error, not a timeout)
    {
        static struct NativeAdrenoStatusLog l;
        nasl_note(&l, 7, "SpringBoard", 5, NASL_BUSY, 100);
        nasl_note(&l, 7, "SpringBoard", 5, NASL_BUSY, 150);
        nasl_note(&l, 7, "SpringBoard", 6, NASL_TIMEOUT, 160);
        nasl_note(&l, 7, "SpringBoard", 5, 0, 170);
        const struct NativeAdrenoStatusRow *r = &l.rows[0];
        CHECK(l.used == 1 && r->busy == 2 && r->last_busy_ms == 150 && r->timeouts == 1 && r->errors == 0 && r->first_status == 0 && r->calls == 4);
        CHECK(l.seq == 3);
        nasl_note(&l, 7, "SpringBoard", 17, 0xe00002c7u, 200);
        CHECK(r->errors == 1 && r->busy == 2 && r->first_selector == 17);
    }
#ifdef NASL_BUSY_METHODS
    // G8b-5: busy by method (the 4 with the most; a new one replaces the fewest), the latest call's method
    {
        static struct NativeAdrenoStatusLog l;
        for (unsigned i = 0; i < 5; ++i) nasl_note(&l, 9, "SpringBoard", 30, NASL_BUSY, 10 + i);
        for (unsigned i = 0; i < 3; ++i) nasl_note(&l, 9, "SpringBoard", 31, NASL_BUSY, 20 + i);
        nasl_note(&l, 9, "SpringBoard", 32, NASL_BUSY, 30);
        nasl_note(&l, 9, "SpringBoard", 32, NASL_BUSY, 31);
        nasl_note(&l, 9, "SpringBoard", 33, NASL_BUSY, 40);
        const struct NativeAdrenoStatusRow *r = &l.rows[0];
        CHECK(r->busy == 11 && r->last_call_selector == 33);
        CHECK(r->busy_selector[0] == 30 && r->busy_count[0] == 5 && r->busy_ms[0] == 14);
        CHECK(r->busy_selector[1] == 31 && r->busy_count[1] == 3 && r->busy_ms[1] == 22);
        CHECK(r->busy_selector[2] == 32 && r->busy_count[2] == 2 && r->busy_ms[2] == 31);
        CHECK(r->busy_selector[3] == 33 && r->busy_count[3] == 1);
        nasl_note(&l, 9, "SpringBoard", 34, NASL_BUSY, 50);   // full: replaces the fewest (33, 1)
        CHECK(r->busy_selector[3] == 34 && r->busy_count[3] == 1 && r->busy_ms[3] == 50);
        nasl_note(&l, 9, "SpringBoard", 32, NASL_BUSY, 60);   // an existing method counts on
        CHECK(r->busy_selector[2] == 32 && r->busy_count[2] == 3 && r->busy_selector[3] == 34);
        nasl_note(&l, 9, "SpringBoard", 35, 0, 70);            // a plain call: only the latest method
        CHECK(r->last_call_selector == 35 && r->busy == 13);
    }
#endif
    if (fails) return 1;
    printf("PASS check-g8b3-busy\n");
    return 0;
}
