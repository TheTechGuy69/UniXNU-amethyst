// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8b-2 (PLAN-gpu-G8.md §13.8-13.9): NativeAdreno's per-connection status log as of the G8b-2 pin (drivers/Adreno740/NativeAdrenoStatusLog.h):
// a row from a connection's first call (32 rows), the latest call's time, timeouts with their time and selector, the first error kept and
// the last error updated, seq moving only with errors and timeouts, overflow per call once the rows are full, names cut to 19 characters.
// Built by build-gpu-g8b2.py against the pinned header (or a mutant copy of it, -I first).
#include <stdio.h>
#include <string.h>
#include "NativeAdrenoStatusLog.h"
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)
int main(void) {
    static struct NativeAdrenoStatusLog l;
    memset(&l, 0, sizeof l);
    CHECK(NASL_ROWS == 32);
    // a success makes the row, with the call's time; seq does not move
    nasl_note(&l, 0x1000, "backboardd", 5, 0, 10);
    CHECK(l.used == 1 && l.rows[0].key == 0x1000 && !strcmp(l.rows[0].name, "backboardd") && l.rows[0].calls == 1 && l.rows[0].last_call_ms == 10);
    CHECK(l.rows[0].errors == 0 && l.rows[0].first_status == 0 && l.seq == 0);
    // a timeout: counted with its time and selector, never an error; seq moves
    nasl_note(&l, 0x1000, "backboardd", 6, NASL_TIMEOUT, 20);
    CHECK(l.rows[0].timeouts == 1 && l.rows[0].last_timeout_ms == 20 && l.rows[0].last_timeout_selector == 6 && l.rows[0].last_call_ms == 20);
    CHECK(l.rows[0].errors == 0 && l.rows[0].first_status == 0 && l.seq == 1);
    // the first error kept, the last one updated
    nasl_note(&l, 0x1000, "backboardd", 3, 0xe00002bc, 30);
    nasl_note(&l, 0x1000, "backboardd", 12, 0xe00002c2, 40);
    CHECK(l.rows[0].first_selector == 3 && l.rows[0].first_status == 0xe00002bc && l.rows[0].first_ms == 30);
    CHECK(l.rows[0].last_selector == 12 && l.rows[0].last_status == 0xe00002c2 && l.rows[0].last_ms == 40 && l.rows[0].errors == 2);
    CHECK(l.rows[0].last_timeout_selector == 6 && l.rows[0].calls == 4 && l.rows[0].last_call_ms == 40 && l.seq == 3);
    // later successes move the call time only
    nasl_note(&l, 0x1000, "backboardd", 9, 0, 90);
    CHECK(l.rows[0].last_call_ms == 90 && l.rows[0].calls == 5 && l.seq == 3 && l.rows[0].last_ms == 40);
    // another connection, its own row; key 0 none; a long name cut
    nasl_note(&l, 0x2000, "SpringBoard", 1, 0, 100);
    nasl_note(&l, 0, "x", 1, 0, 100);
    nasl_note(&l, 0x3000, "com.apple.WidgetRenderer.extension", 1, 0, 110);
    CHECK(l.used == 3 && l.rows[1].key == 0x2000 && l.rows[0].calls == 5 && strlen(l.rows[2].name) == 19);
    // fill to 32, then overflow per call (nothing written)
    for (unsigned k = 4; k <= 32; ++k) nasl_note(&l, 0x1000 * k, "p", 1, 0, 200);
    CHECK(l.used == NASL_ROWS && l.overflow == 0);
    struct NativeAdrenoStatusRow keep[NASL_ROWS];
    memcpy(keep, l.rows, sizeof keep);
    const unsigned seq = l.seq;
    nasl_note(&l, 0x99000, "q", 1, 1, 300);
    nasl_note(&l, 0x99000, "q", 1, 0, 301);
    CHECK(l.used == NASL_ROWS && l.overflow == 2 && !memcmp(keep, l.rows, sizeof keep) && l.seq == seq);
    // an existing row still updates when the table is full
    nasl_note(&l, 0x2000, "SpringBoard", 4, NASL_TIMEOUT, 400);
    CHECK(l.rows[1].timeouts == 1 && l.rows[1].last_timeout_selector == 4 && l.rows[1].last_call_ms == 400 && l.overflow == 2);
    if (fails) {printf("check-g8b2-status: %d FAIL\n", fails); return 1;}
    printf("PASS check-g8b2-status: a row from the first call (32), last call time, timeouts with time + selector, first error kept, last updated, "
           "seq on errors/timeouts only, overflow per call\n");
    return 0;
}
