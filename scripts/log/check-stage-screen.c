// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test of AmethystStageScreen.h (G8a boot 2: the stage's own on-screen status). Build: cc -Wall -Wextra -Werror -fsanitize=address,undefined
#include <stdio.h>
#include <string.h>
#include "AmethystStageScreen.h"
static int fails;
#define CHECK(c) do { if (!(c)) {printf("FAIL line %d: %s\n", __LINE__, #c); ++fails;} } while (0)
int main(void) {
    char n[AGS_NAME_MAX + 1], l1[26], l2[26];
    CHECK(ags_name("g8a", n) && !strcmp(n, "G8A"));
    CHECK(ags_name("G8B-2", n) && !strcmp(n, "G8B-2"));
    CHECK(ags_name("ABCDEFGH", n) && !strcmp(n, "ABCDEFGH"));          // 8: the longest
    CHECK(!ags_name("ABCDEFGHI", n) && !n[0]);                          // 9: refused
    // G8d boot 2: the stage checks go through ags_name's output (boot 1 compared "G8D" with "g8d")
    CHECK(ags_name("g8d", n) && ags_stage_is(n, "g8d") && ags_stage_is(n, "G8D"));
    CHECK(ags_name("g8d2", n) && ags_stage_is(n, "g8d") && ags_stage_is(n, "g8d2") && !ags_stage_is(n, "g8d3"));
    CHECK(ags_name("g8c2", n) && !ags_stage_is(n, "g8d") && !ags_stage_is(n, "") && !ags_stage_is(NULL, "g8d"));
    CHECK(ags_name("g8", n) && !ags_stage_is(n, "g8d"));               // shorter than the prefix
    CHECK(!ags_name("", n) && !ags_name(NULL, n) && !ags_name("G8 A", n) && !ags_name("G8.A", n) && !ags_name("g8a%s", n));
    ags_lines(l1, sizeof l1, l2, sizeof l2, "G8A", 1, 1, 1, 0, 120, "48.1", "48.3", 0);
    CHECK(!strcmp(l1, "G8A P=ON V=1 T=120") && !strcmp(l2, "CPU=0 48.1 48.3"));
    ags_lines(l1, sizeof l1, l2, sizeof l2, "G8A", 1, 0, -802, 1911, 600, "63.5", "64.3", 1);
    CHECK(!strcmp(l1, "G8A P=OFF V=-802 T=600") && !strcmp(l2, "CPU=1911 63.5 64.3 HOT"));
    ags_lines(l1, sizeof l1, l2, sizeof l2, "ABCDEFGH", 1, 0, -807, 99999, 99999, "100.0", "100.0", 1);   // the widest: both fit 25
    CHECK(!strcmp(l1, "ABCDEFGH P=OFF V=-807 T=9") && strlen(l1) == 25 && !strcmp(l2, "CPU=99999 100.0 100.0 HOT") && strlen(l2) == 25);   // cut, never overrun
    ags_lines(l1, sizeof l1, l2, sizeof l2, "G8A", 1, 0, -807, 0, 86400, "63.5", "64.3", 0);   // a real name: a day's seconds still fit
    CHECK(!strcmp(l1, "G8A P=OFF V=-807 T=86400"));
    ags_lines(l1, sizeof l1, l2, sizeof l2, "W5", 0, 0, 0, 0, 30, "50.0", "51.0", 0);
    CHECK(!strcmp(l1, "W5 LIVE T=30") && !strcmp(l2, "GPU 50.0 C 51.0 C"));
    ags_lines(l1, sizeof l1, l2, sizeof l2, "W5", 0, 0, 0, 0, 30, "50.0", "51.0", 1);
    CHECK(!strcmp(l2, "GPU 50.0 C 51.0 C HOT"));
    ags_late_line(l2, sizeof l2, 2, 253); CHECK(!strcmp(l2, "803 X2 LAST T=253"));   // gr2c: how many lost frames, and when the last one
    ags_late_line(l2, sizeof l2, 99999, 86400); CHECK(strlen(l2) <= 25 && !strcmp(l2, "803 X99999 LAST T=86400"));
    ags_late_line(l2, sizeof l2, 4294967295u, 4294967295u); CHECK(strlen(l2) <= 25);   // cut, never overrun
    // g9a: the driver in front of line 2
    char d[8];
    ags_driver(d, 1, 1, 0); CHECK(!strcmp(d, "NM")); ags_driver(d, 0, 1, 0); CHECK(!strcmp(d, "TP")); ags_driver(d, 1, 0, 0); CHECK(!strcmp(d, "NO"));
    ags_driver(d, 0, 1, -886); CHECK(!strcmp(d, "TP-886")); ags_driver(d, 0, 0, -888); CHECK(!strcmp(d, "NO-888")); ags_driver(d, 1, 1, -2147483647 - 1); CHECK(strlen(d) <= 7);
    ags_driver_line(l2, sizeof l2, "NM", 1, 1911, "63.5", "64.3", 1, 0, 0); CHECK(!strcmp(l2, "NM CPU=1911 63.5 64.3 HOT") && strlen(l2) == 25);
    ags_driver_line(l2, sizeof l2, "TP-886", 1, 1911, "63.5", "64.3", 1, 0, 0); CHECK(!strcmp(l2, "TP-886 CPU=1911 64.3 HOT"));
    ags_driver_line(l2, sizeof l2, "TP-887", 1, 0, "64.4", "64.3", 0, 0, 0); CHECK(!strcmp(l2, "TP-887 CPU=0 64.4"));
    ags_driver_line(l2, sizeof l2, "TP-887", 1, 0, "9.5", "64.3", 0, 0, 0); CHECK(!strcmp(l2, "TP-887 CPU=0 64.3"));
    ags_driver_line(l2, sizeof l2, "TP-889", 0, 0, "100.0", "64.3", 1, 0, 0); CHECK(!strcmp(l2, "TP-889 GPU 100.0 C HOT"));
    ags_driver_line(l2, sizeof l2, "TP-889", 1, 7, "50.0", "51.0", 0, 12, 1253); CHECK(!strcmp(l2, "TP-889 803 X12 T=1253"));
    ags_driver_line(l2, sizeof l2, "TP-889", 1, ~0ull, "100.0", "100.0", 1, 4294967295u, 4294967295u); CHECK(strlen(l2) == 25);   // cut, never overrun
    // g9a-nm-fix-6: another name on the screen, the stage and what hangs on it stay
    CHECK(ags_name("g8d2", n) && !strcmp(ags_shown(n, 1), "G9A") && !strcmp(ags_shown(n, 0), "G8D2") && ags_shown(n, 0) == n && !strcmp(n, "G8D2") && ags_stage_is(n, "g8d") && ags_stage_is(n, "g8d2"));
    ags_lines(l1, sizeof l1, l2, sizeof l2, ags_shown(n, 1), 1, 1, 1, 0, 120, "48.1", "48.3", 0); CHECK(!strcmp(l1, "G9A P=ON V=1 T=120"));
    if (fails) {printf("check-stage-screen: %d failures\n", fails); return 1;}
    printf("PASS check-stage-screen: stage name (case, length 1-8, characters), status lines (on/off, live verdict, CPU fallbacks, HOT), "
           "no-status lines, 25-column fit\n");
    return 0;
}
