// SPDX-License-Identifier: BSD-2-Clause-Patent
// W4b host check of AmethystTouchPos.h (the touch-position log, log only) on GoodixBerlinDiff.h with V20-shaped blobs:
// off = silent; a mid-screen tap's down/up rows; a bottom-left corner tap (edge, region); a lone corner dip refused once per episode;
// a two-frame candidate logged as missed; the 64-press window, after which no position is ever printed (privacy: keystrokes), only
// the 60 s region rows; the press logic itself unchanged by the diagnostic fields (same presses with the log on and off).
#include <stdio.h>
#include <string.h>
#include "AmethystTouchPos.h"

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

    if (failures) { printf("FAIL check-touch-pos: %d failures\n", failures); return 1; }
    printf("PASS check-touch-pos: off silent; down/up rows (node, depth, centroid, ts, pt, region); bottom-left edge tap; lone dip refused once "
           "per episode; two-frame candidate missed; positions for the first %d presses only, then 60 s region counts (no position after "
           "the window); presses unchanged by the log\n", TouchPosFull);
    return 0;
}
