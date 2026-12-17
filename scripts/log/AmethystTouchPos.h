// SPDX-License-Identifier: BSD-2-Clause-Patent
// W4b touch-position log (amethyst-touch-pos=1, frames mode with sheng-touch-hid=1). LOG ONLY: nothing here changes what iOS gets.
// The owner reported (W4 boot, 2026-12-11) that bottom-left taps (the keyboard's "123" key) never register and other keyboard taps land on
// the wrong keys. This log shows, per press, the grid node, its depth, the centroid and the point handed to iOS, so a dead zone (presses
// refused or never started near an edge) or a scale/offset error (points away from where the owner tapped) can be read from the log.
//
// Privacy: tap positions on a keyboard are keystrokes. Positions are therefore logged only for the first TouchPosFull presses of a boot
// (the owner's calibration taps, made BEFORE typing anything); after that only coarse 3x3 region counts are logged, every 60 s. No text,
// no key names, nothing from the keyboard itself.
//
// Rows: "pos down", "pos up", "pos refused" (a finger-deep dip with no finger-sized neighbour: goodix_diff_supported said no), "pos missed"
// (a candidate that never held GoodixDiffHold frames), and the 60 s "pos regions" row.
//
// G8a boot 4 (amethyst-touch-pos=2 = everything of =1 plus the phase rows; owner 2026-12-12): "123" taps reach iOS (boot 2: 5 downs at
// y~995 pt, none refused or missed) yet the layout does not switch. For a press that STARTS in the bottom TouchPhaseBandPt points (the
// keyboard's bottom row) one "phase" row at its end: duration, the number of reports iOS got while down, the largest displacement from the
// down point (pt, max of |dx| and |dy|), whether the press left its slop (moving), and how it ended: "up" (a release was sent), or "lost"
// (still down after TouchPhaseLostMs: logged then, tracking stops; the touch path itself is unchanged). The HID path sends a touch count of 1
// while down and 0 at the release (no separate in-range bit), so these fields are all iOS can see; a clean, still, short press that iOS
// ignores points at iOS (gesture zone or key hit-testing, G8d's layout survey). Privacy as above: inside the 64-press window the row has the
// down point and the path (up to TouchPhasePoints distinct points, then a count); after it only the band third (left/middle/right), never
// a position; at most TouchPhaseRows rows per boot.
#pragma once
#include <stdint.h>
#if defined(KERNEL)
#include <libkern/libkern.h>
#else
#include <stdio.h>
#endif
#include "GoodixBerlinDiff.h"

// W5 boot 2 (PLAN-wifi.md 48, owner decision W5b-3): the "123" geometry probe, with the phase log (amethyst-touch-pos=2). At the first
// TouchKbProbes presses that start in the bottom band, inside the 64-press window: one "kb probe" row with the down point as touch state,
// points and panel pixels (the grid's rows run along the panel's long side), and a request to the display (amethyst_kb_probe_request =
// the probe number) to log, at its next frame, the geometry and a coarse brightness map of the frame iOS drew (NativeLegacyDisplay).
#ifdef __cplusplus
extern "C" {
#endif
extern volatile uint32_t amethyst_kb_probe_request __attribute__((weak));
#ifdef __cplusplus
}
#endif

enum {
    TouchPosFull = 64,          // presses with positions; after this, region counts only
    TouchPosRefusedFull = 32,   // refused episodes with positions (within the first TouchPosFull presses only)
    TouchPosRowMs = 60000,
    TouchPosPointsW = 1366,     // iPad7,1 landscape points (NativeHidInput's TouchState range 0..30480 x 0..20320 covers them)
    TouchPosPointsH = 1024,
    TouchPhaseBandPt = 120,     // presses starting at y >= 1024 - 120 pt (the bottom row)
    TouchPhasePoints = 16,
    TouchPhaseLostMs = 2000,
    TouchPhaseRows = 128,
    TouchKbProbes = 3,
    TouchPanelLong = 2712,      // the panel, 1220 x 2712 portrait (G8 plan 13.5)
    TouchPanelShort = 1220,
};
struct TouchPhase {
    int active, full;           // tracking a bottom-band press; full = inside the position window
    unsigned reports, npts, more, third;
    int x0, y0, lastX, lastY, maxMove, moving;
    int pts[TouchPhasePoints][2];
    uint64_t downMs;
};
struct TouchPos {
    unsigned on, downs, ups, refused, missed, logged;
    unsigned regionDown[9], regionRefused[9], regionMissed[9];
    unsigned lastMisses;
    int wasPressed, prevLone;
    uint64_t downMs, lastRowMs;
    unsigned phase, phaseRows;  // G8a boot 4: amethyst-touch-pos=2
    unsigned kbProbes;          // W5 boot 2: "123" probes asked for
    struct TouchPhase ph;
};
typedef void (*touch_pos_emit)(const char *line);

// 3x3 region of a TouchState point: index = row * 3 + column, row 0 = top, column 0 = left.
static inline unsigned touch_pos_region(int x, int y) {
    int c = x * 3 / GoodixTouchStateW, r = y * 3 / GoodixTouchStateH;
    c = c < 0 ? 0 : c > 2 ? 2 : c; r = r < 0 ? 0 : r > 2 ? 2 : r;
    return (unsigned)(r * 3 + c);
}
static const char *const touch_pos_region_name[9] = {"top-left", "top", "top-right", "left", "middle", "right", "bottom-left", "bottom", "bottom-right"};
static inline int touch_pos_points(int v, int range, int points) { return (int)((int64_t)v * points / range); }
static inline int touch_pos_edge(const struct GoodixDiffState *s, unsigned index) {
    const unsigned r = index / s->cols, c = index % s->cols;
    return r == 0 || r + 1 == s->rows || c == 0 || c + 1 == s->cols;
}
// A node's own centre as a TouchState point (for refused and missed dips, which have no centroid).
static inline void touch_pos_node_point(const struct GoodixDiffState *s, unsigned index, int *x, int *y) {
    struct GoodixDiffPress p; p.index = (uint16_t)index; p.value = 0;
    p.row16 = (uint16_t)((index / s->cols) * 16); p.col16 = (uint16_t)((index % s->cols) * 16);
    goodix_diff_screen(s, &p, x, y);
}
static inline void touch_pos_dip(struct TouchPos *t, const struct GoodixDiffState *s, const char *what, unsigned index, int depth,
                                 unsigned count, touch_pos_emit emit) {
    int x, y; touch_pos_node_point(s, index, &x, &y);
    if (t->downs >= TouchPosFull || count > TouchPosRefusedFull) return;   // positions only in the calibration window
    char line[200];
    snprintf(line, sizeof line, "AmethystTouch: pos %s %u: node r%u c%u%s depth %d -> ts %d,%d pt %d,%d (%s)\n", what, count,
             index / s->cols, index % s->cols, touch_pos_edge(s, index) ? " (edge)" : "", depth, x, y,
             touch_pos_points(x, GoodixTouchStateW, TouchPosPointsW), touch_pos_points(y, GoodixTouchStateH, TouchPosPointsH),
             touch_pos_region_name[touch_pos_region(x, y)]);
    emit(line);
}
static const char *const touch_phase_third[3] = {"left", "middle", "right"};
static inline void touch_phase_row(struct TouchPos *t, const char *end, uint64_t ms, touch_pos_emit emit) {
    struct TouchPhase *p = &t->ph;
    p->active = 0;
    if (t->phaseRows >= TouchPhaseRows) return;
    ++t->phaseRows;
    char line[420];
    // G8b-1: t= the press's down time (the touch clock = uptime ms), to line a press up with the [g8]/GPU rows of the same moment.
    int n = snprintf(line, sizeof line, "AmethystTouch: phase %u: bottom %s third, t=%llu ms, %llu ms, %u reports, max-move %d pt, moving %d, end %s",
                     t->phaseRows, touch_phase_third[p->third], (unsigned long long)p->downMs, (unsigned long long)(ms - p->downMs), p->reports,
                     p->maxMove, p->moving, end);
    if (p->full && n > 0 && (size_t)n < sizeof line) {
        n += snprintf(line + n, sizeof line - (size_t)n, "; down pt %d,%d path", p->x0, p->y0);
        for (unsigned i = 0; i < p->npts && n > 0 && (size_t)n < sizeof line; ++i)
            n += snprintf(line + n, sizeof line - (size_t)n, " %d,%d", p->pts[i][0], p->pts[i][1]);
        if (p->more && n > 0 && (size_t)n < sizeof line) n += snprintf(line + n, sizeof line - (size_t)n, " (+%u)", p->more);
    }
    if (n > 0 && (size_t)n + 2 <= sizeof line) {line[n] = '\n'; line[n + 1] = 0;} else {line[sizeof line - 2] = '\n'; line[sizeof line - 1] = 0;}
    emit(line);
}
// G8a boot 4: the phase rows (log only). Called first in touch_pos_frame, before it updates downs and wasPressed.
static inline void touch_phase_frame(struct TouchPos *t, const struct GoodixDiffState *s, int started, uint64_t ms, touch_pos_emit emit) {
    struct TouchPhase *p = &t->ph;
    if (!t->phase) return;
    int x, y; goodix_diff_screen(s, &s->report, &x, &y);
    const int px = touch_pos_points(x, GoodixTouchStateW, TouchPosPointsW), py = touch_pos_points(y, GoodixTouchStateH, TouchPosPointsH);
    if (started && py >= TouchPosPointsH - TouchPhaseBandPt) {
        int c = px * 3 / TouchPosPointsW; c = c < 0 ? 0 : c > 2 ? 2 : c;
        __builtin_memset(p, 0, sizeof *p);
        p->active = 1; p->full = t->downs < TouchPosFull; p->third = (unsigned)c; p->downMs = ms;
        p->x0 = p->lastX = px; p->y0 = p->lastY = py;
        p->pts[0][0] = px; p->pts[0][1] = py; p->npts = 1;
        if (p->full && t->kbProbes < TouchKbProbes) {
            const unsigned n = ++t->kbProbes;
            char line[240];
            snprintf(line, sizeof line, "AmethystTouch: kb probe %u: down ts %d,%d pt %d,%d panel long %d short %d (grid %ux%u: rows -> x, cols -> y; "
                     "ts %dx%d -> pt %dx%d)\n", n, x, y, px, py, (int)((int64_t)x * TouchPanelLong / GoodixTouchStateW),
                     (int)((int64_t)y * TouchPanelShort / GoodixTouchStateH), s->rows, s->cols, (int)GoodixTouchStateW, (int)GoodixTouchStateH,
                     (int)TouchPosPointsW, (int)TouchPosPointsH);
            emit(line);
            if (&amethyst_kb_probe_request) amethyst_kb_probe_request = n;
        }
    } else if (started) p->active = 0;
    if (!p->active) return;
    if (s->pressed) {
        ++p->reports;
        if (s->moving) p->moving = 1;
        const int dx = px > p->x0 ? px - p->x0 : p->x0 - px, dy = py > p->y0 ? py - p->y0 : p->y0 - py;
        if (dx > p->maxMove) p->maxMove = dx;
        if (dy > p->maxMove) p->maxMove = dy;
        if (px != p->lastX || py != p->lastY) {
            p->lastX = px; p->lastY = py;
            if (p->npts < TouchPhasePoints) {p->pts[p->npts][0] = px; p->pts[p->npts][1] = py; ++p->npts;} else ++p->more;
        }
        if (ms - p->downMs >= TouchPhaseLostMs) touch_phase_row(t, "lost (no release in 2 s)", ms, emit);
    } else if (t->wasPressed) touch_phase_row(t, "up", ms, emit);
}
// Called once per analysed frame, after goodix_diff_frame (started = its return value).
static inline void touch_pos_frame(struct TouchPos *t, const struct GoodixDiffState *s, int started, uint64_t ms, touch_pos_emit emit) {
    if (!t->on || !s->cols || !s->rows) return;
    touch_phase_frame(t, s, started, ms, emit);
    char line[240];
    if (started) {
        int x, y; goodix_diff_screen(s, &s->report, &x, &y);
        const unsigned region = touch_pos_region(x, y);
        ++t->regionDown[region]; t->downMs = ms;
        if (t->downs < TouchPosFull) {
            snprintf(line, sizeof line, "AmethystTouch: pos down %u: node r%u c%u%s depth %d centroid %u/%u -> ts %d,%d pt %d,%d (%s)\n", t->downs + 1,
                     s->current.index / s->cols, s->current.index % s->cols, touch_pos_edge(s, s->current.index) ? " (edge)" : "",
                     s->current.value, s->report.row16, s->report.col16, x, y, touch_pos_points(x, GoodixTouchStateW, TouchPosPointsW),
                     touch_pos_points(y, GoodixTouchStateH, TouchPosPointsH), touch_pos_region_name[region]);
            emit(line);
            ++t->logged;
            if (t->downs + 1 == TouchPosFull) emit("AmethystTouch: pos window closed: positions end here, region counts only from now on\n");
        }
        ++t->downs;
    }
    if (t->wasPressed && !s->pressed) {
        ++t->ups;
        if (t->ups <= TouchPosFull) {
            int x, y; goodix_diff_screen(s, &s->report, &x, &y);
            snprintf(line, sizeof line, "AmethystTouch: pos up %u: %llu ms, last ts %d,%d pt %d,%d moved %d\n", t->ups,
                     (unsigned long long)(ms - t->downMs), x, y, touch_pos_points(x, GoodixTouchStateW, TouchPosPointsW),
                     touch_pos_points(y, GoodixTouchStateH, TouchPosPointsH), s->moving);
            emit(line);
        }
    }
    t->wasPressed = s->pressed;
    // refused: a finger-deep lone dip, counted once per episode (a held finger refuses every frame)
    const int lone = s->lone_low <= -GoodixDiffPress;
    if (lone && !t->prevLone) {
        int x, y; touch_pos_node_point(s, s->lone_at, &x, &y);
        ++t->regionRefused[touch_pos_region(x, y)]; ++t->refused;
        touch_pos_dip(t, s, "refused", s->lone_at, s->lone_low, t->refused, emit);
    }
    t->prevLone = lone;
    if (s->misses != t->lastMisses) {
        t->lastMisses = s->misses;
        int x, y; touch_pos_node_point(s, s->miss_at, &x, &y);
        ++t->regionMissed[touch_pos_region(x, y)]; ++t->missed;
        touch_pos_dip(t, s, "missed", s->miss_at, s->miss_low, t->missed, emit);
    }
    if (!t->lastRowMs) t->lastRowMs = ms;
    if (ms - t->lastRowMs >= TouchPosRowMs) {
        t->lastRowMs = ms;
        const unsigned *d = t->regionDown, *r = t->regionRefused, *m = t->regionMissed;
        snprintf(line, sizeof line, "AmethystTouch: pos regions t=%llu s (TL T TR / L M R / BL B BR): downs %u %u %u/%u %u %u/%u %u %u "
                 "refused %u %u %u/%u %u %u/%u %u %u missed %u %u %u/%u %u %u/%u %u %u; positions %s\n", (unsigned long long)(ms / 1000),
                 d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7], d[8], r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8],
                 m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], t->downs < TouchPosFull ? "open" : "closed");
        emit(line);
    }
}
