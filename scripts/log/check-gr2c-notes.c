// SPDX-License-Identifier: BSD-2-Clause-Patent
// gr2c host test (check-boot1.py screen): what the owner sees of a lost frame (-803) on the screen, and the 65.0 C rows.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "NativeGOPRow.h"
#include "AmethystStageScreen.h"
#include "AmethystGpuThermal.h"
#define CHECK(x) do {if (!(x)) {printf("FAIL line %d: %s\n", __LINE__, #x); return 1;}} while (0)
int main(void) {
    // -803: shown for 60 s after each counted lost frame, then the verdict without the lost frames
    NgrLate l = {0, 0};
    ngr_late_note(&l, 0, 0); CHECK(ngr_screen_verdict(&l, 5000, 0, 0, 0) == 1);
    ngr_late_note(&l, 1, 100000); CHECK(l.counted == 1 && l.at_ms == 100000);
    CHECK(ngr_screen_verdict(&l, 100000, 0, 0, 0) == -803);            // before the minute row has judged it
    CHECK(ngr_screen_verdict(&l, 159999, -803, 0, 0) == -803 && ngr_screen_verdict(&l, 160000, -803, 0, 0) == 1);
    ngr_late_note(&l, 1, 100000); CHECK(ngr_screen_verdict(&l, 200000, -803, 0, 0) == 1);   // nothing new: stays away
    ngr_late_note(&l, 2, 300000); CHECK(l.counted == 2 && ngr_screen_verdict(&l, 300001, -803, 0, 0) == -803);   // a new one: back
    ngr_late_note(&l, 1, 400000); CHECK(l.counted == 1 && l.at_ms == 300000);   // one taken back (another app's hang): not a new one
    ngr_late_note(&l, 0, 400000); CHECK(ngr_screen_verdict(&l, 300002, 0, 0, 0) == 1);
    ngr_late_note(&l, 1, 500000);
    CHECK(ngr_screen_verdict(&l, 900000, -803, -807, 0) == -807);      // a later failure is no longer hidden behind the old -803
    CHECK(ngr_screen_verdict(&l, 900000, -804, 0, 0) == -804 && ngr_screen_verdict(&l, 500001, -816, 0, 0) == -816);   // other verdicts: as before, for good
    CHECK(ngr_screen_verdict(&l, 500001, -803, 0, 1) == -802 && ngr_screen_verdict(&l, 500001, 0, 0, 1) == -802);      // the presenter is off: that first
    // the judge without the lost frames: neither -803 nor -808 for them, everything else as it is
    NgrCounters c; memset(&c, 0, sizeof c); c.overdue = 2; c.presenter_failures = 3; c.offers = 7;
    NgrCounters q = ngr_without_late(c); CHECK(!q.overdue && q.presenter_failures == 1 && q.offers == 7);
    c.presenter_failures = 1; q = ngr_without_late(c); CHECK(!q.presenter_failures);
    {
        NgrJudge full, rest; memset(&full, 0, sizeof full); memset(&rest, 0, sizeof rest); memset(&c, 0, sizeof c);
        const NgjGpu ok = {0, 0, 0}, fault = {1, 0, 0};
        c.completions = c.offers = 100; c.overdue = 1; c.presenter_failures = 1; q = ngr_without_late(c);
        CHECK(ngj_step(&full, 60, &c, &ok) == -803 && !ngj_step(&rest, 60, &q, &ok) && !rest.verdict);
        (void)ngj_step(&full, 120, &c, &fault); CHECK(full.verdict == -803 && ngj_step(&rest, 120, &q, &fault) == -804);
    }
    // the second line
    char s[26]; ags_late_line(s, sizeof s, 2, 253); CHECK(!strcmp(s, "803 X2 LAST T=253"));
    // 65.0 C: once per crossing, over only below 63.0 C, with how long and how hot
    struct agt_warn w = {0, 0, 0, 0, 0};
    CHECK(!agt_warn_step(&w, 649, 10) && agt_warn_step(&w, 650, 11) == 1 && w.count == 1);
    CHECK(!agt_warn_step(&w, 672, 12) && !agt_warn_step(&w, 640, 13) && !agt_warn_step(&w, 655, 14) && !agt_warn_step(&w, 630, 15));
    CHECK(agt_warn_step(&w, 629, 16) == 2 && w.lasted == 5 && w.highest == 672 && !agt_warn_step(&w, 649, 17));
    CHECK(agt_warn_step(&w, 651, 20) == 1 && w.count == 2 && w.highest == 651);
    CHECK(AGT_WARN_DECI < AGT_HOT_DECI);
    printf("PASS check-gr2c-notes: -803 shown 60 s after each counted lost frame, then the verdict without them; other verdicts unchanged; 65.0 C once per crossing, over below 63.0 C\n");
    return 0;
}
