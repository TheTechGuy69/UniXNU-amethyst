// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8b-2: host test of the completion's timing word (NativeGOPWire.h ngp_time_code/ngp_time_us/ngp_timing, the same block in UniXNU's
// GopFramebuffer copy the plugin compiles) and the presenter's [g8t] window (NativeGOPTiming.h). Built by build-gpu-g8b2.py and its mutants.
#include <stdio.h>
#include <string.h>
#include "NativeGOPTiming.h"
#include "NativeGOPRow.h"   // the -816 verdict (ngj_frozen)
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)
int main(void) {
    // codes: 0 never for a measured phase; 100 us steps to 12.8 ms, then 1 ms, saturating at 255
    CHECK(ngp_time_code(0) == 1 && ngp_time_us(1) == 0);
    CHECK(ngp_time_code(99) == 1 && ngp_time_code(100) == 2 && ngp_time_us(2) == 100);
    CHECK(ngp_time_code(12799) == 128 && ngp_time_us(128) == 12700);
    CHECK(ngp_time_code(12800) == 129 && ngp_time_us(129) == 12800);
    CHECK(ngp_time_code(13799) == 129 && ngp_time_code(13800) == 130);
    CHECK(ngp_time_code(138799) == 254 && ngp_time_code(138800) == 255 && ngp_time_code(~0ull) == 255);
    CHECK(ngp_time_us(0) == 0 && ngp_time_us(255) == 138800);
    // every code decodes to a value that encodes back to it (lower bounds), and decoding is monotonic
    for (uint32_t c = 1; c < 256; ++c) {CHECK(ngp_time_code(ngp_time_us(c)) == c); if (c > 1) CHECK(ngp_time_us(c) > ngp_time_us(c - 1));}
    // the word: phases in byte order in-flight, import, encode, gpu; never 0
    const uint32_t w = ngp_timing(5000, 150, 900, 40000);
    CHECK((w & 255) == ngp_time_code(5000) && (w >> 8 & 255) == ngp_time_code(150) && (w >> 16 & 255) == ngp_time_code(900) && (w >> 24) == ngp_time_code(40000));
    CHECK(ngp_timing(0, 0, 0, 0) != 0);
    // the window
    static NgtTiming t;
    memset(&t, 0, sizeof t);
    char row[300];
    CHECK(ngt_row(row, sizeof row, 60, &t) == 0);   // nothing came: no row
    for (unsigned i = 0; i < 100; ++i) ngt_add(&t, ngp_timing(i < 50 ? 1000 : i < 95 ? 2000 : 30000, 100, 500, i == 99 ? 90000 : 3000));
    ngt_add(&t, 0);
    CHECK(t.timed == 100 && t.untimed == 1);
    CHECK(ngt_pct_us(&t, 0, 50) == 1000 && ngt_pct_us(&t, 0, 95) == 2000 && ngt_pct_us(&t, 0, 100) == 29800);
    CHECK(ngt_pct_us(&t, 3, 50) == 3000 && ngt_pct_us(&t, 3, 100) == 89800 && ngt_pct_us(&t, 1, 95) == 100);
    const int n = ngt_row(row, sizeof row, 120, &t);
    CHECK(n > 0 && !strcmp(row, "[g8t] t=120 s timed=100 untimed=1 in-flight 1.0 2.0 29.8 | import 0.1 0.1 0.1 | encode 0.5 0.5 0.5 | gpu 3.0 3.0 89.8 ms"));
    if (n > 0) printf("  %s\n", row);
    CHECK(t.timed == 0 && t.untimed == 0 && ngt_row(row, sizeof row, 180, &t) == 0);   // the window restarted
    ngt_add(&t, ngp_timing(1, 1, 1, 1));
    CHECK(ngt_row(row, 20, 240, &t) == -1);   // too small: -1
    // -816: a verdict once, only when no earlier failure; its reason; the other reasons unchanged
    {NgrJudge j; memset(&j, 0, sizeof j);
     CHECK(ngj_frozen(&j, 240, 0) == 0 && j.verdict == 0);
     CHECK(ngj_frozen(&j, 300, 271) == -816 && j.verdict == -816 && j.at == 300);
     CHECK(ngj_frozen(&j, 360, 271) == 0 && j.verdict == -816 && j.at == 300);
     CHECK(!strcmp(ngj_reason_all(-816), NGJ_FROZEN_TEXT) && !strcmp(ngj_reason_all(-804), ngj_reason(-804)) && !*ngj_reason(-816));}
    {NgrJudge j; memset(&j, 0, sizeof j); j.verdict = -804; j.at = 60;
     CHECK(ngj_frozen(&j, 300, 271) == 0 && j.verdict == -804 && j.at == 60);}
    if (fails) {printf("check-g8b2-timing: %d FAIL\n", fails); return 1;}
    printf("PASS check-g8b2-timing: codes (100 us to 12.8 ms, 1 ms to 138.8 ms, round trip, monotonic), word order, [g8t] window p50/p95/max, "
           "untimed counted, window restarts; -816 verdict once, after no earlier failure\n");
    return 0;
}
