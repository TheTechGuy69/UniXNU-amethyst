// G7f-2k (PLAN-gpu-G7f.md section 57): host test of the closed-client row tracker (AmethystGpuG7d.h ag7f2k_*).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "AmethystGpuG7d.h"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
int main(void) {
    struct ag7f2k_rec r; uint32_t row = 99;
    ag7f2k_init(&r);
    CHECK(!ag7f2k_close(&r, 0xff, 0, 1, &row) && r.row == AG7F2K_UNSEEN);        // named, not live yet
    CHECK(!ag7f2k_close(&r, 2, 0, 2, &row) && r.row == 2);                       // live in row 2
    CHECK(!ag7f2k_due(&r, 3, &row));
    CHECK(ag7f2k_close(&r, 0xff, 1, 10, &row) && row == 2 && r.row == AG7F2K_UNSEEN && r.due == 15);   // closed: the remembered row
    CHECK(!ag7f2k_close(&r, 0xff, 1, 11, &row));                                  // once
    CHECK(!ag7f2k_due(&r, 14, &row) && ag7f2k_due(&r, 15, &row) && row == 2 && !ag7f2k_due(&r, 16, &row));
    // closed and reopened within one second: the close reports the old row, the record keeps the new one
    CHECK(!ag7f2k_close(&r, 1, 1, 20, &row) && r.row == 1);
    CHECK(ag7f2k_close(&r, 3, 2, 21, &row) && row == 1 && r.row == 3 && r.due == 26);
    // the shared row 4 is reported (the line marks it shared)
    CHECK(!ag7f2k_close(&r, 4, 2, 30, &row) && ag7f2k_close(&r, 0xff, 3, 31, &row) && row == 4);
    // a close of a record never seen live: no row, no follow-up
    struct ag7f2k_rec q; ag7f2k_init(&q);
    CHECK(ag7f2k_close(&q, 0xff, 1, 5, &row) && row == AG7F2K_UNSEEN && !q.due && !ag7f2k_due(&q, 100, &row));
    // a slot value past 4 is never taken as a row
    CHECK(!ag7f2k_close(&q, 7, 1, 6, &row) && q.row == AG7F2K_UNSEEN);
    printf("PASS check-gpu-g7f2k: the closed-client row tracker (row remembered while live, reported once at the close, follow-up 5 s later; reopen in "
           "the same second; shared row 4; never-live records)\n");
    return 0;
}
