// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8b-3 (PLAN-gpu-G8.md §13.11): host test of NativeGOPPresent.h (skip instead of wait, mailbox/fifo, pacing, the expiry drop, the [g8p] row)
// and of NativeGOPRow.h's G8b-3 additions (-810, the -812 smoothness line, the interval totals). Built by build-gpu-g8b3.py.
#include <stdio.h>
#include <string.h>
#include "NativeGOPPresent.h"
#include "NativeGOPRow.h"
static int fails;
#define CHECK(c) do {if (!(c)) {printf("FAIL line %d: %s\n", __LINE__, #c); ++fails;}} while (0)
int main(void) {
    int a, b, c;   // three swaps
    const void *A = &a, *B = &b, *C = &c;
    uint64_t hold = 0;
    // the mode argument
    {
        int valid = 0;
        CHECK(ngq_mode("mailbox", &valid) == NGQ_MAILBOX && valid);
        CHECK(ngq_mode("fifo", &valid) == NGQ_FIFO && valid);
        CHECK(ngq_mode("", &valid) == NGQ_FIFO && valid);
        CHECK(ngq_mode("mail", &valid) == NGQ_FIFO && !valid);
        CHECK(ngq_mode("mailboxx", &valid) == NGQ_FIFO && !valid);
        CHECK(ngq_mode("immediate", &valid) == NGQ_FIFO && !valid);
    }
    // fifo, 60 Hz pacing (88% of 16666 us)
    {
        NgqState q; ngq_init(&q, NGQ_FIFO, 60);
        CHECK(q.min_interval_us == 14666);
        CHECK(ngq_decide(&q, A, NGQ_RUNNING, 0, 1000, &hold) == NGQ_WAIT);
        CHECK(ngq_decide(&q, A, NGQ_READY, 0, 2000, &hold) == NGQ_PRESENT);
        CHECK(q.presented == 1 && q.last_present_us == 2000);
        // running + newer queued: skipped at once (both modes)
        CHECK(ngq_decide(&q, B, NGQ_RUNNING, 1, 3000, &hold) == NGQ_SKIP && q.skipped_running == 1);
        // ready + newer queued: fifo presents it (after pacing)
        CHECK(ngq_decide(&q, C, NGQ_READY, 1, 10000, &hold) == NGQ_HOLD && hold == 6666 && q.held_count == 1);
        CHECK(ngq_decide(&q, C, NGQ_RUNNING, 1, 12000, &hold) == NGQ_HOLD && hold == 4666);   // known ready: not asked again
        CHECK(q.held_count == 1);
        CHECK(ngq_decide(&q, C, NGQ_RUNNING, 1, 16666, &hold) == NGQ_PRESENT && q.presented == 2 && q.ready == 0);
        // the bound passed: nothing newer = G7f-2c's late frame; newer = skipped
        CHECK(ngq_decide(&q, A, NGQ_GAVE_UP, 0, 50000, &hold) == NGQ_LATE && q.late == 1);
        CHECK(ngq_decide(&q, B, NGQ_GAVE_UP, 1, 60000, &hold) == NGQ_SKIP && q.skipped_running == 2);
        CHECK(q.skipped_mailbox == 0);
        // a swap held and then replaced at the head forgets the old readiness
        CHECK(ngq_decide(&q, A, NGQ_READY, 0, 60001, &hold) == NGQ_PRESENT);
        CHECK(ngq_decide(&q, B, NGQ_READY, 0, 60002, &hold) == NGQ_HOLD);
        CHECK(ngq_decide(&q, C, NGQ_RUNNING, 0, 60003, &hold) == NGQ_WAIT);
    }
    // mailbox: the newest wins
    {
        NgqState q; ngq_init(&q, NGQ_MAILBOX, 60);
        CHECK(ngq_decide(&q, A, NGQ_READY, 1, 1000, &hold) == NGQ_SKIP && q.skipped_mailbox == 1);
        CHECK(ngq_decide(&q, B, NGQ_READY, 0, 1100, &hold) == NGQ_PRESENT);
        CHECK(ngq_decide(&q, C, NGQ_READY, 0, 1200, &hold) == NGQ_HOLD);
        CHECK(ngq_decide(&q, C, NGQ_READY, 1, 5000, &hold) == NGQ_SKIP && q.skipped_mailbox == 2 && q.ready == 0);   // a newer one came while held
    }
    // no refresh rate: no pacing
    {
        NgqState q; ngq_init(&q, NGQ_FIFO, 0);
        CHECK(q.min_interval_us == 0);
        CHECK(ngq_decide(&q, A, NGQ_READY, 0, 1000, &hold) == NGQ_PRESENT);
        CHECK(ngq_decide(&q, B, NGQ_READY, 0, 1001, &hold) == NGQ_PRESENT);
    }
    // the expiry drop: only a deadline miss with a newer swap waiting
    {
        NgqState q; ngq_init(&q, NGQ_FIFO, 60);
        CHECK(ngq_expired(&q, NGQ_STATUS_TIMEOUT, 1) == 1 && q.dropped_expired == 1);
        CHECK(ngq_expired(&q, NGQ_STATUS_TIMEOUT, 0) == 0);
        CHECK(ngq_expired(&q, (int)0xe00002eb, 1) == 0);   // aborted (client died): the CPU copy
        CHECK(ngq_expired(&q, 0, 1) == 0);
        CHECK(q.dropped_expired == 1);
        char row[220];
        CHECK(ngq_row(row, sizeof row, 60, &q) > 0 && strstr(row, "[g8p] t=60 s mode=fifo pace=14666 us") && strstr(row, "dropped-expired=1"));
        CHECK(ngq_row(row, 40, 60, &q) == -1);
    }
    // -810 and its precedence (the first failure wins)
    {
        NgrJudge j; memset(&j, 0, sizeof j);
        CHECK(ngj_devlost(&j, 60, 0) == 0 && j.verdict == 0);
        CHECK(ngj_devlost(&j, 120, 117) == -810 && j.verdict == -810 && j.at == 120);
        CHECK(ngj_devlost(&j, 180, 117) == 0);
        CHECK(ngj_frozen(&j, 180, 170) == 0 && j.verdict == -810);
        CHECK(!strcmp(ngj_reason_all(-810), NGJ_LOST_TEXT) && !strcmp(ngj_reason_all(-816), NGJ_FROZEN_TEXT));
        memset(&j, 0, sizeof j); j.verdict = -804;
        CHECK(ngj_devlost(&j, 120, 117) == 0 && j.verdict == -804);
    }
    // interval totals survive the row; the smoothness line once at 600 s
    {
        NgrInterval v; memset(&v, 0, sizeof v);
        uint64_t t = 1000000;
        ngi_offer(&v, t);
        for (int i = 0; i < 380; ++i) {t += 16667; ngi_offer(&v, t);}      // 380 intervals, no skip
        for (int i = 0; i < 10; ++i) {t += 33334; ngi_offer(&v, t);}       // 10 intervals, 1 skipped each
        char row[200];
        CHECK(ngi_row(row, sizeof row, 60, &v, 0) > 0);
        CHECK(v.n == 0 && v.skipped == 0 && v.total_n == 390 && v.total_skipped == 10);
        t += 200000; ngi_offer(&v, t);                                     // idle gap: not counted
        CHECK(v.total_n == 390);
        int done = 0; uint64_t periods = 0;
        CHECK(ngj_smooth(&done, 540, &v, &periods) == 0 && !done && periods == 400);
        CHECK(ngj_smooth(&done, 600, &v, &periods) == 1 && done);          // 10 of 400 = 2.5%
        CHECK(ngj_smooth(&done, 660, &v, &periods) == 0);
        for (int i = 0; i < 20; ++i) {t += 50001; ngi_offer(&v, t);}       // 20 more, 2 skipped each: 50 of 460 = 10.9%
        done = 0;
        CHECK(ngj_smooth(&done, 600, &v, &periods) == -812 && periods == 460);
        // exactly 5% fails
        memset(&v, 0, sizeof v); v.total_n = 380; v.total_skipped = 20; done = 0;
        CHECK(ngj_smooth(&done, 600, &v, &periods) == -812);
        v.total_skipped = 19; done = 0;
        CHECK(ngj_smooth(&done, 600, &v, &periods) == 1);
        // too few periods: not judged
        memset(&v, 0, sizeof v); v.total_n = 290; v.total_skipped = 9; done = 0;
        CHECK(ngj_smooth(&done, 600, &v, &periods) == 0 && done && periods == 299);
    }
    if (fails) return 1;
    printf("PASS check-g8b3-present\n");
    return 0;
}
