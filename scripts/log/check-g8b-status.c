// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8b-1 (PLAN-gpu-G8.md §13.7, KB-1 probe): NativeAdreno's per-connection status log (drivers/Adreno740/NativeAdrenoStatusLog.h).
// Built by build-gpu-g8b1.py against the header (or a mutant copy of it, -I first): a row only from a real error, the first error kept,
// the last error updated, timeouts and successes only counted on rows that exist, 16 rows then overflow, names cut to 19 characters.
#include <stdio.h>
#include <string.h>
#include "NativeAdrenoStatusLog.h"
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)
int main(void) {
    static struct NativeAdrenoStatusLog l;
    memset(&l, 0, sizeof l);
    // successes and timeouts make no row
    nasl_note(&l, 0x1000, "SpringBoard", 5, 0, 10);
    nasl_note(&l, 0x1000, "SpringBoard", 6, NASL_TIMEOUT, 11);
    CHECK(l.used == 0 && l.seq == 0);
    // the first error makes the row
    nasl_note(&l, 0x1000, "SpringBoard", 3, 0xe00002bc, 100);
    CHECK(l.used == 1 && l.rows[0].key == 0x1000 && !strcmp(l.rows[0].name, "SpringBoard"));
    CHECK(l.rows[0].first_selector == 3 && l.rows[0].first_status == 0xe00002bc && l.rows[0].first_ms == 100);
    CHECK(l.rows[0].last_selector == 3 && l.rows[0].last_status == 0xe00002bc && l.rows[0].last_ms == 100);
    CHECK(l.rows[0].errors == 1 && l.rows[0].calls == 1 && l.rows[0].timeouts == 0);
    unsigned seq = l.seq;
    CHECK(seq > 0);
    // successes and timeouts now count on the row; a timeout is never the first or last error
    nasl_note(&l, 0x1000, "SpringBoard", 5, 0, 120);
    nasl_note(&l, 0x1000, "SpringBoard", 6, NASL_TIMEOUT, 130);
    CHECK(l.rows[0].calls == 3 && l.rows[0].timeouts == 1 && l.rows[0].last_timeout_ms == 130);
    CHECK(l.rows[0].first_status == 0xe00002bc && l.rows[0].last_status == 0xe00002bc && l.rows[0].errors == 1);
    CHECK(l.seq > seq);   // the timeout changed what the row shows
    seq = l.seq;
    nasl_note(&l, 0x1000, "SpringBoard", 5, 0, 140);
    CHECK(l.seq == seq);  // a success does not
    // a second error: first kept, last moves
    nasl_note(&l, 0x1000, "SpringBoard", 12, 0xe00002c2, 200);
    CHECK(l.rows[0].first_selector == 3 && l.rows[0].first_ms == 100);
    CHECK(l.rows[0].last_selector == 12 && l.rows[0].last_status == 0xe00002c2 && l.rows[0].last_ms == 200 && l.rows[0].errors == 2);
    // another connection: its own row; key 0 never makes one
    nasl_note(&l, 0x2000, "backboardd", 4, 0xe00002bd, 300);
    CHECK(l.used == 2 && l.rows[1].key == 0x2000 && l.rows[1].first_selector == 4 && l.rows[0].errors == 2);
    nasl_note(&l, 0, "x", 4, 0xe00002bd, 300);
    CHECK(l.used == 2);
    // a long name is cut, terminated
    nasl_note(&l, 0x3000, "com.apple.WidgetRenderer.extension", 1, 1, 400);
    CHECK(l.used == 3 && strlen(l.rows[2].name) == 19 && !strncmp(l.rows[2].name, "com.apple.WidgetRen", 19));
    // fill to 16, then overflow (counted, nothing written)
    for (unsigned k = 4; k <= 16; ++k) nasl_note(&l, 0x1000 * k, "p", 1, 1, 500);
    CHECK(l.used == NASL_ROWS && l.overflow == 0);
    struct NativeAdrenoStatusRow keep[NASL_ROWS];
    memcpy(keep, l.rows, sizeof keep);
    seq = l.seq;
    nasl_note(&l, 0x99000, "q", 1, 1, 600);
    CHECK(l.used == NASL_ROWS && l.overflow == 1 && !memcmp(keep, l.rows, sizeof keep) && l.seq > seq);
    // an existing row still updates when the table is full
    nasl_note(&l, 0x2000, "backboardd", 9, 0xe00002be, 700);
    CHECK(l.rows[1].errors == 2 && l.rows[1].last_selector == 9 && l.overflow == 1);
    if (fails) {printf("check-g8b-status: %d FAIL\n", fails); return 1;}
    printf("PASS check-g8b-status: rows from real errors only, first kept, last updated, timeouts/successes on existing rows, 16 rows + overflow\n");
    return 0;
}
