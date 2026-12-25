// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test of AmethystGpuSplit.h (gr2b): the four parts of WebKit's time, and who had the GPU before a late frame.
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "AmethystGpuSplit.h"
#define CHECK(x) do {if (!(x)) {printf("FAIL line %d: %s\n", __LINE__, #x); return 1;}} while (0)
static uint64_t tag(const char *n) {uint64_t t = 0; memcpy(&t, n, strlen(n) < 8 ? strlen(n) : 8); return t;}
static struct agw_look look(uint32_t submitted, uint32_t retired) {struct agw_look k; memset(&k, 0, sizeof k); k.known = 1; k.submitted = submitted; k.retired = retired; return k;}
static void job(struct agw_look *k, uint32_t fence, uint64_t t) {k->job[k->n].fence = fence; k->job[k->n++].tag = t;}
int main(void) {
    const uint64_t web = tag("com.apple.WebKit"), bb = tag("backboardd");
    static struct agw_split s;
    // the parts, one look each
    struct agw_look k = look(10, 9); job(&k, 9, bb); job(&k, 10, web);
    CHECK(agw_running(&k) == web && agw_part(&k, web) == AGW_GPU);
    k = look(10, 8); job(&k, 9, bb); job(&k, 10, web); CHECK(agw_running(&k) == bb && agw_part(&k, web) == AGW_WAIT);      // its job stands behind another's
    k = look(10, 9); job(&k, 9, web); job(&k, 10, bb); CHECK(agw_part(&k, web) == AGW_CPU);                                // its own is finished
    k.waiter[k.waiters++] = web; CHECK(agw_part(&k, web) == AGW_WAIT);                                                     // it wants its turn
    k = look(10, 10); job(&k, 10, web); CHECK(agw_running(&k) == AGW_IDLE && agw_part(&k, web) == AGW_CPU);
    k = look(40, 9); job(&k, 40, bb); CHECK(agw_running(&k) == AGW_OTHER && agw_part(&k, web) == AGW_CPU);
    k = look(0, 0); k.known = 0; job(&k, 10, web); CHECK(agw_running(&k) == AGW_LOCKED && agw_part(&k, web) == AGW_UNKNOWN);
    k = look(2, 0xffffffffu); job(&k, 0, bb); job(&k, 1, web); CHECK(agw_running(&k) == bb && agw_part(&k, web) == AGW_WAIT);   // the numbers wrap
    // one second: WebKit 400 ms on the GPU, 300 waiting, 200 nothing, 100 lock held
    uint64_t now = 5000;
    for (unsigned i = 0; i < 100; ++i, now += 10) {
        if (i < 40) {k = look(10, 9); job(&k, 10, web);}
        else if (i < 70) {k = look(12, 10); job(&k, 11, bb); job(&k, 12, web);}
        else if (i < 90) k = look(12, 12);
        else {k = look(0, 0); k.known = 0;}
        agw_add(&s, &k, web, now);
    }
    CHECK(s.samples == 100 && s.part[AGW_GPU] == 40 && s.part[AGW_WAIT] == 30 && s.part[AGW_CPU] == 20 && s.part[AGW_UNKNOWN] == 10 && s.idle == 20 && s.others == 30);
    CHECK(agw_pct(40, 100) == 40 && agw_pct(1, 3) == 33 && agw_pct(2, 3) == 67 && !agw_pct(5, 0));
    char row[360]; unsigned cut = 9;
    CHECK(agw_history(&s, now, row, sizeof row, &cut) == 4 && !cut);
    CHECK(!strcmp(row, " com.appl 400(1) backboar 300(2) nobody 200(0) (locked) 100(0)"));
    {char few[24]; cut = 0; CHECK(agw_history(&s, now, few, sizeof few, &cut) == 1 && cut && !strcmp(few, " com.appl 400(1)"));}        // a full row says so
    agw_window(&s); CHECK(!s.samples && !s.part[AGW_GPU] && s.runs == 4);                                                 // a new window keeps the history
    CHECK(agw_history(&s, now + 1950, row, sizeof row, &cut) == 1 && !strcmp(row, " (locked) 2000(0)"));                 // only the last 2 s, cut at the front
    // many short runs: the list is a ring; too far back and too long a row are said
    for (unsigned i = 0; i < 300; ++i, now += 10) {k = look(20 + i, 19 + i); job(&k, 20 + i, i & 1 ? web : bb); agw_add(&s, &k, web, now);}
    CHECK(s.runs == 304 && agw_history(&s, now, row, sizeof row, &cut) && cut && strlen(row) < sizeof row);
    static char big[4000]; CHECK(agw_history(&s, now, big, sizeof big, &cut) == AGW_RUNS && cut);
    char tiny[4]; CHECK(!agw_history(&s, now, tiny, sizeof tiny, &cut) && cut && !tiny[0]);
    char name[12]; agw_name(0x0102030405060708ull, name); CHECK(!strcmp(name, "????????"));
    printf("PASS check-gpu-split: four parts, turns, wrapping numbers, a held lock; history as runs, 2 s back, cut rows said\n");
    return 0;
}
