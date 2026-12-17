// SPDX-License-Identifier: BSD-2-Clause-Patent
// W4b host check of AmethystTouchPos.h (the touch-position log, log only) on GoodixBerlinDiff.h with V20-shaped blobs:
// off = silent; a mid-screen tap's down/up rows; a bottom-left corner tap (edge, region); a lone corner dip refused once per episode;
// a two-frame candidate logged as missed; the 64-press window, after which no position is ever printed (privacy: keystrokes), only
// the 60 s region rows; the press logic itself unchanged by the diagnostic fields (same presses with the log on and off).
#include <stdio.h>
#include <string.h>
#include "AmethystTouchPos.h"
volatile uint32_t amethyst_kb_probe_request;   /* the display's variable (NativeLegacyDisplay.cpp) */

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

enum { R = 18, C = 40 };
static uint8_t grid[2 * R * C];
static struct GoodixDiffState s;
static struct TouchPos t;
static uint64_t ms;
static char out[1 << 16];
static unsigned lines;
static void emit(const char *line) { if (strlen(out) + strlen(line) < sizeof out) strcat(out, line); ++lines; }
static void set(unsigned i, int16_t v) { grid[2 * i] = (uint8_t)v; grid[2 * i + 1] = (uint8_t)((uint16_t)v >> 8); }
static void fill(void) { for (unsigned i = 0; i < R * C; ++i) set(i, (int16_t)(10600 + (int16_t)(i % 5))); }
static void dip(int r, int c, int16_t depth) { if (r >= 0 && r < R && c >= 0 && c < C) set((unsigned)(r * C + c), (int16_t)(10600 + (r * C + c) % 5 + depth)); }
static void blob(int r, int c, int16_t depth) {       // 3x3 (clipped at the edges), deepest at the centre
    for (int dr = -1; dr <= 1; ++dr) for (int dc = -1; dc <= 1; ++dc) dip(r + dr, c + dc, (int16_t)(dr || dc ? depth / 2 : depth));
}
static int frame(void) { const int started = goodix_diff_frame(&s, grid); ms += 20; touch_pos_frame(&t, &s, started, ms, emit); return started; }
static void tap(int r, int c) { fill(); blob(r, c, -1400); for (int f = 0; f < 6; ++f) frame(); fill(); for (int f = 0; f < 6; ++f) frame(); }
static void reset(int on) { goodix_diff_reset(&s, R, C); memset(&t, 0, sizeof t); t.on = (unsigned)on; out[0] = 0; lines = 0; ms = 0; fill(); for (int f = 0; f < GoodixDiffLearnFrames; ++f) frame(); }

int main(void) {
    // off: nothing
    reset(0); tap(9, 20); CHECK(lines == 0 && s.presses == 1);
    const unsigned pressesOff = s.presses;

    // a mid-screen tap: row 9 of 18 (x), column 20 of 40 (y)
    reset(1); tap(9, 20);
    CHECK(s.presses == pressesOff);
    CHECK(strstr(out, "AmethystTouch: pos down 1: node r9 c20 depth ") != NULL);
    CHECK(strstr(out, " -> ts 16086,10414 pt 720,524 (middle)\n") != NULL);
    CHECK(strstr(out, "AmethystTouch: pos up 1: ") != NULL && strstr(out, " moved 0\n") != NULL);

    // a bottom-left corner tap: row 0 (left), column 39 (bottom)
    out[0] = 0; tap(0, 39);
    CHECK(strstr(out, "AmethystTouch: pos down 2: node r0 c39 (edge) depth ") != NULL && strstr(out, "(bottom-left)\n") != NULL);
    CHECK(t.regionDown[6] == 1 && t.regionDown[4] == 1);

    // a lone corner dip (no neighbour backs it): refused, once for the whole episode
    out[0] = 0; fill(); dip(0, 39, -900); for (int f = 0; f < 8; ++f) frame(); fill(); for (int f = 0; f < 4; ++f) frame();
    CHECK(s.presses == 2 && t.refused == 1 && t.regionRefused[6] == 1);
    CHECK(strstr(out, "AmethystTouch: pos refused 1: node r0 c39 (edge) depth -8") != NULL && strstr(out, "(bottom-left)\n") != NULL);

    // a candidate for two frames only: missed
    out[0] = 0; fill(); blob(9, 5, -1400); frame(); frame(); fill(); for (int f = 0; f < 4; ++f) frame();
    CHECK(s.presses == 2 && t.missed == 1 && strstr(out, "AmethystTouch: pos missed 1: node r9 c5 depth -1") != NULL);

    // the window: positions for the first 64 presses only; never after (keystrokes)
    for (int i = 2; i < TouchPosFull; ++i) tap(3 + i % 12, 3 + i % 34);
    CHECK(t.downs == TouchPosFull && strstr(out, "AmethystTouch: pos window closed:") != NULL);
    out[0] = 0;
    for (int i = 0; i < 10; ++i) tap(1 + i, 30);                           // presses 65..74
    fill(); dip(0, 0, -900); for (int f = 0; f < 4; ++f) frame(); fill(); for (int f = 0; f < 4; ++f) frame();
    fill(); blob(9, 9, -1400); frame(); frame(); fill(); for (int f = 0; f < 4; ++f) frame();
    CHECK(t.downs == TouchPosFull + 10 && t.refused == 2 && t.missed == 2);
    CHECK(strstr(out, "pos down") == NULL && strstr(out, "pos up") == NULL && strstr(out, "pos refused") == NULL && strstr(out, "pos missed") == NULL);
    CHECK(strstr(out, " ts ") == NULL && strstr(out, " node ") == NULL);

    // the 60 s row: counts only
    out[0] = 0; fill(); for (int f = 0; f < 3000 && !strstr(out, "pos regions"); ++f) frame();
    CHECK(strstr(out, "AmethystTouch: pos regions t=") != NULL && strstr(out, "; positions closed\n") != NULL);
    CHECK(strstr(out, " ts ") == NULL);
    unsigned total = 0; for (int i = 0; i < 9; ++i) total += t.regionDown[i];
    CHECK(total == TouchPosFull + 10);

    // G8a boot 4: phase rows (amethyst-touch-pos=2). =1 prints none.
    reset(1); tap(9, 39); CHECK(strstr(out, "AmethystTouch: phase") == NULL);
    reset(1); t.phase = 1; tap(9, 20); CHECK(strstr(out, "AmethystTouch: phase") == NULL);            // mid-screen: not the bottom band
    out[0] = 0; tap(9, 39);                                                                            // bottom middle, still
    CHECK(strstr(out, "AmethystTouch: phase 1: bottom middle third, ") != NULL && strstr(out, " max-move 0 pt, moving 0, end up; down pt ") != NULL);
    CHECK(strstr(out, " reports, ") != NULL && strstr(out, " (+") == NULL);
    {const char *d = strstr(out, "; down pt "); int x = 0, y = 0; CHECK(d && sscanf(d, "; down pt %d,%d path", &x, &y) == 2 && y >= 1024 - TouchPhaseBandPt && x > 455 && x < 911);}
    out[0] = 0; tap(1, 39); CHECK(strstr(out, "AmethystTouch: phase 2: bottom left third, ") != NULL);
    out[0] = 0; tap(16, 39); CHECK(strstr(out, "AmethystTouch: phase 3: bottom right third, ") != NULL);
    out[0] = 0; tap(9, 34); CHECK(strstr(out, "AmethystTouch: phase") == NULL);                         // 883 pt: just above the band
    out[0] = 0; tap(9, 35); CHECK(strstr(out, "AmethystTouch: phase 4: bottom middle third, ") != NULL);  // 908 pt: inside it
    // G8b-1: t= the down time on the touch clock, then the duration; down + duration = the release frame's time
    {const uint64_t before = ms; out[0] = 0; tap(9, 39); const uint64_t after = ms;
     const char *m = strstr(out, "AmethystTouch: phase 5: bottom middle third, t="); unsigned long long d0 = 0, dur = 0;
     CHECK(m && sscanf(m, "AmethystTouch: phase 5: bottom middle third, t=%llu ms, %llu ms, ", &d0, &dur) == 2);
     CHECK(d0 > before && d0 <= before + 6 * 20 && dur > 0 && d0 + dur <= after && d0 + dur > before + 6 * 20);}
    // a press that slides up inside the band (y only)
    out[0] = 0; fill(); blob(9, 39, -1400); for (int f = 0; f < 6; ++f) frame();
    for (int c = 38; c >= 36; --c) {fill(); blob(9, c, -1400); for (int f = 0; f < 2; ++f) frame();}
    fill(); for (int f = 0; f < 6; ++f) frame();
    {const char *m = strstr(out, "AmethystTouch: phase 6: "); int mv = -1, mo = -1;
     CHECK(m && sscanf(strstr(m, " max-move "), " max-move %d pt, moving %d", &mv, &mo) == 2 && mv >= 50 && mo == 1);}
    // a press that slides along the bottom row: moving, a path of several points, max-move > 0
    out[0] = 0; fill(); blob(3, 39, -1400); for (int f = 0; f < 6; ++f) frame();
    for (int r = 4; r <= 12; ++r) {fill(); blob(r, 39, -1400); for (int f = 0; f < 2; ++f) frame();}
    fill(); for (int f = 0; f < 6; ++f) frame();
    {const char *m = strstr(out, "AmethystTouch: phase 7: "); int mv = -1, mo = -1;
     CHECK(m && sscanf(strstr(m, " max-move "), " max-move %d pt, moving %d", &mv, &mo) == 2 && mv > 100 && mo == 1);
     CHECK(m && strstr(m, " end up; down pt ") != NULL);
     int points = 0, plus = 0; const char *pth = m ? strstr(m, " path") : NULL;    // 10 distinct points, all listed (no "(+n)")
     for (const char *q = pth; q && *q && *q != '\n'; ++q) {points += *q == ','; plus += *q == '+';}
     CHECK(points >= 8 && plus == 0);}
    // held past 2 s: one "lost" row, then nothing at its release
    out[0] = 0; fill(); blob(9, 38, -1400); for (int f = 0; f < 110; ++f) frame();
    CHECK(strstr(out, "AmethystTouch: phase 8: bottom middle third, ") != NULL && strstr(out, " end lost (no release in 2 s); down pt ") != NULL);
    out[0] = 0; fill(); for (int f = 0; f < 6; ++f) frame(); CHECK(strstr(out, "AmethystTouch: phase") == NULL);
    // after the 64-press window: band third only, never a position
    for (int i = (int)t.downs; i < TouchPosFull; ++i) tap(3 + i % 12, 3 + i % 30);
    out[0] = 0; tap(1, 39);
    CHECK(strstr(out, "AmethystTouch: phase 9: bottom left third, ") != NULL && strstr(out, "end up\n") != NULL);
    CHECK(strstr(out, "down pt") == NULL && strstr(out, " path") == NULL && strstr(out, " ts ") == NULL);
    // the row cap
    for (unsigned i = t.phaseRows; i < TouchPhaseRows + 3; ++i) tap(9, 39);
    CHECK(t.phaseRows == TouchPhaseRows);
    // presses are the same with the phase log on
    {const unsigned withLog = s.presses; reset(0); tap(9, 20); tap(9, 39); tap(1, 39); CHECK(s.presses == 3 && withLog > 3);}

    if (failures) { printf("FAIL check-touch-pos: %d failures\n", failures); return 1; }
    // W5 boot 2: the "123" probe. With the phase log, the first 3 bottom-band presses inside the window ask the display (request = 1, 2, 3)
    // and print a "kb probe" row; a 4th does not; mid-screen presses and =1 never do; nothing after the 64-press window.
    reset(1); t.phase = 1; amethyst_kb_probe_request = 0; tap(9, 20);
    CHECK(strstr(out, "kb probe") == NULL && amethyst_kb_probe_request == 0);
    out[0] = 0; tap(1, 39);
    {const char *m = strstr(out, "AmethystTouch: kb probe 1: down ts "); int tx = -1, ty = -1, px = -1, py = -1, pl = -1, ps = -1;
     CHECK(m && sscanf(m, "AmethystTouch: kb probe 1: down ts %d,%d pt %d,%d panel long %d short %d", &tx, &ty, &px, &py, &pl, &ps) == 6);
     CHECK(amethyst_kb_probe_request == 1 && px == tx * TouchPosPointsW / GoodixTouchStateW && py == ty * TouchPosPointsH / GoodixTouchStateH);
     CHECK(pl == tx * TouchPanelLong / GoodixTouchStateW && ps == ty * TouchPanelShort / GoodixTouchStateH && py >= TouchPosPointsH - TouchPhaseBandPt);
     CHECK(strstr(m, "(grid 18x40: rows -> x, cols -> y; ts 30480x20320 -> pt 1366x1024)\n") != NULL);}
    tap(9, 39); tap(16, 39); CHECK(amethyst_kb_probe_request == 3 && strstr(out, "AmethystTouch: kb probe 3: ") != NULL);
    tap(9, 39); CHECK(amethyst_kb_probe_request == 3 && strstr(out, "AmethystTouch: kb probe 4") == NULL);
    reset(1); amethyst_kb_probe_request = 0; tap(9, 39); CHECK(strstr(out, "kb probe") == NULL && amethyst_kb_probe_request == 0);   // =1: none
    reset(1); t.phase = 1; t.downs = TouchPosFull; tap(9, 39); CHECK(strstr(out, "kb probe") == NULL && amethyst_kb_probe_request == 0);  // after the window
    printf("PASS check-touch-pos: off silent; down/up rows (node, depth, centroid, ts, pt, region); bottom-left edge tap; lone dip refused once "
           "per episode; two-frame candidate missed; positions for the first %d presses only, then 60 s region counts (no position after "
           "the window); presses unchanged by the log; kb probe (=2: first 3 bottom presses in the window); phase rows (=2): bottom band only, thirds, "
           "still/moving/lost, positions only in the window, row cap\n", TouchPosFull);
    return 0;
}
