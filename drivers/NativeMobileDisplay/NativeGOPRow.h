// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8a (PLAN-gpu-G8.md 3.6): the 60 s [g8] row. Pure C (host-tested by Test/check-gop-swap.c): swap offer->done latency in fixed buckets
// (percentiles are reported as the bucket's upper bound, "<=N ms"; the true maximum is kept), and the row formatter. The row reports totals
// since boot. The vsync, brightness and DCS fields join at G8c/G8d.
#ifndef NATIVE_GOP_ROW_H
#define NATIVE_GOP_ROW_H
#include <stddef.h>
#include <stdint.h>
#include "NativeGOPSwap.h"   // NgsWarmFrame ([g8w] rows)
#ifdef KERNEL
#include <libkern/libkern.h>   // snprintf
#else
#include <stdio.h>
#endif

#define NGR_BUCKETS 8u
static const uint32_t ngr_bound[NGR_BUCKETS] = {4u, 8u, 17u, 33u, 50u, 100u, 250u, 0xffffffffu};   // last = above 250 ms (reported as max)

typedef struct {
    uint64_t offers, completions, failures, abandoned, expired, refused, refused_off, stale;
    uint64_t warm;                       // expiries during the warm-up swaps (NativeGOPSwap.h), not failures
    uint64_t late, late_bad, overdue, dead;   // G8a boot 4: what became of the expiries (NativeGOPSwap.h)
    uint64_t presenter_failures;         // the presenter's failure count (3 = off): GPU errors, client deaths, overdue swaps
    uint64_t handoff_refused;            // hand-off calls from a process other than backboardd (presenter)
    uint32_t accel_refused;              // 0x4148 opens refused by the accelerator for other forwarded clients
    uint32_t off;                        // 1 = switched off after the failure limit
    uint64_t waits, wait_timeouts;
    uint32_t lat[NGR_BUCKETS], lat_max, lat_count;
} NgrCounters;

static inline void ngr_lat_add(NgrCounters *c, uint64_t ms) {
    const uint32_t v = ms > 0xffffffffull ? 0xffffffffu : (uint32_t)ms;
    unsigned b = 0;
    while (b + 1 < NGR_BUCKETS && v > ngr_bound[b]) ++b;
    ++c->lat[b]; ++c->lat_count;
    if (v > c->lat_max) c->lat_max = v;
}
// The upper bound of the bucket holding the pct-th percentile (0 when empty; the max when it falls in the last bucket).
static inline uint32_t ngr_pct(const NgrCounters *c, unsigned pct) {
    if (!c->lat_count) return 0;
    const uint64_t rank = ((uint64_t)c->lat_count * pct + 99u) / 100u;   // nearest-rank, at least 1
    uint64_t seen = 0;
    for (unsigned b = 0; b < NGR_BUCKETS; ++b) {
        seen += c->lat[b];
        if (seen >= (rank ? rank : 1)) return b + 1 < NGR_BUCKETS ? ngr_bound[b] : c->lat_max;
    }
    return c->lat_max;
}
// cpu= in the [g8] row and CPU= on the screen: frames the GPU declined, lost or gave up at 100 ms. NOT pictures drawn by the CPU: with the flicker
// lock most are kept back or dropped. Drawn ones: native_legacy_cpu_shown (row "frames shown") and the repaints ("newest frame shown again").
static inline uint64_t ngr_cpu(const NgrCounters *c) {return c->refused + c->refused_off + c->failures + c->abandoned + c->expired;}
// Returns the length written (snprintf), or -1 when it does not fit.
static inline int ngr_row(char *out, size_t size, unsigned seconds, const NgrCounters *c) {
    const int n = snprintf(out, size,
        "[g8] t=%u s presenter=%s offers=%llu done=%llu failed=%llu abandoned=%llu expired=%llu warm=%llu late=%llu late-bad=%llu overdue=%llu dead=%llu "
        "failures=%llu refused=%llu off-refused=%llu stale=%llu "
        "cpu=%llu waits=%llu timeouts=%llu lat p50<=%u p95<=%u max=%u ms (n=%u) refused-callers=%llu/%u",
        seconds, c->off ? "off" : "on", (unsigned long long)c->offers, (unsigned long long)c->completions, (unsigned long long)c->failures,
        (unsigned long long)c->abandoned, (unsigned long long)c->expired, (unsigned long long)c->warm, (unsigned long long)c->late,
        (unsigned long long)c->late_bad, (unsigned long long)c->overdue, (unsigned long long)c->dead, (unsigned long long)c->presenter_failures,
        (unsigned long long)c->refused, (unsigned long long)c->refused_off,
        (unsigned long long)c->stale, (unsigned long long)ngr_cpu(c), (unsigned long long)c->waits, (unsigned long long)c->wait_timeouts,
        ngr_pct(c, 50), ngr_pct(c, 95), c->lat_max, c->lat_count, (unsigned long long)c->handoff_refused, c->accel_refused);
    return n < 0 || (size_t)n >= size ? -1 : n;
}

// G8b-1 (PLAN-gpu-G8.md §13.7): the frame interval per 60 s window, the baseline for G8b-2's pass rules (p50 16.7 +- 1 ms, skipped < 5%).
// An interval = offer to offer (every frame the display offers the presenter, taken or not), in 0.25 ms bins below NGI_IDLE_US; a longer gap
// is an idle gap (nothing composited), counted apart and kept out of the percentiles and the skips. Skipped = the 60 Hz periods an interval
// spans beyond its first (an interval of 2 periods = 1 skipped). Dropped = the frames CPU-copied in the window (ngr_cpu's growth). Measured
// only: nothing judges it in G8b-1. The window resets after each row.
#define NGI_BIN_US 250u
#define NGI_IDLE_US 100000u
#define NGI_BINS (NGI_IDLE_US / NGI_BIN_US)
#define NGI_PERIOD_US 16667u
typedef struct {
    uint32_t hist[NGI_BINS];
    uint32_t n, idle, max_us;
    uint64_t skipped, last_us, cpu_base;
    uint64_t total_n, total_skipped;    // G8b-3: since boot (the window fields reset at each row; these do not)
} NgrInterval;
static inline void ngi_offer(NgrInterval *v, uint64_t now_us) {
    const uint64_t last = v->last_us;
    v->last_us = now_us;
    if (!last || now_us <= last) return;
    const uint64_t d = now_us - last;
    if (d >= NGI_IDLE_US) {++v->idle; return;}
    ++v->hist[d / NGI_BIN_US]; ++v->n;
    if (d > v->max_us) v->max_us = (uint32_t)d;
    const uint64_t periods = (d + NGI_PERIOD_US / 2u) / NGI_PERIOD_US;
    ++v->total_n;
    if (periods > 1u) {v->skipped += periods - 1u; v->total_skipped += periods - 1u;}
}
// The pct-th percentile's bin upper bound in us (0 when empty; nearest rank).
static inline uint32_t ngi_pct(const NgrInterval *v, unsigned pct) {
    if (!v->n) return 0;
    uint64_t rank = ((uint64_t)v->n * pct + 99u) / 100u; if (!rank) rank = 1;
    uint64_t seen = 0;
    for (uint32_t b = 0; b < NGI_BINS; ++b) {seen += v->hist[b]; if (seen >= rank) return (b + 1u) * NGI_BIN_US;}
    return v->max_us;
}
// The [g8i] row for the window, then the window starts over (last_us kept: the next interval spans the row). cpu = ngr_cpu now.
static inline int ngi_row(char *out, size_t size, unsigned seconds, NgrInterval *v, uint64_t cpu) {
    const uint32_t p50 = ngi_pct(v, 50), p95 = ngi_pct(v, 95);
    const uint64_t frames = (uint64_t)v->n + v->skipped;
    const unsigned permille = frames ? (unsigned)(v->skipped * 1000u / frames) : 0;
    const uint64_t dropped = cpu >= v->cpu_base ? cpu - v->cpu_base : 0;
    const int n = snprintf(out, size, "[g8i] t=%u s intervals=%u p50<=%u.%02u p95<=%u.%02u max=%u.%02u ms skipped=%llu (%u.%u%%) idle-gaps=%u dropped=%llu",
        seconds, v->n, p50 / 1000u, p50 % 1000u / 10u, p95 / 1000u, p95 % 1000u / 10u, v->max_us / 1000u, v->max_us % 1000u / 10u,
        (unsigned long long)v->skipped, permille / 10u, permille % 10u, v->idle, (unsigned long long)dropped);
    const uint64_t keep = v->last_us;
    for (uint32_t b = 0; b < NGI_BINS; ++b) v->hist[b] = 0;
    v->n = 0; v->idle = 0; v->max_us = 0; v->skipped = 0; v->last_us = keep; v->cpu_base = cpu;
    return n < 0 || (size_t)n >= size ? -1 : n;
}

// G8a boot 1 judge (PLAN-gpu-G8.md §13, owner 2026-12-11): judge only, it changes nothing the presenter does. Run at each [g8] row (every 60 s);
// the first failure is the verdict and is logged once ("g8a fail"); at NGJ_VERDICT_S the verdict line. Codes:
//  -801 no completed GPU swap by 180 s (presenter never attached); -802 presenter off (after 3 failures; not a GPU fault);
//  -803 an offered swap neither completed nor expired after 1000 ms (the 100 ms deadline did not fire: the display got no fallback);
//  -804 a GPU SMMU fault (the GPU watcher's fault close; any GPU fault, not only on a scanout page);
//  -805 a stuck GPU job (the watcher's: work outstanding, no completion for 10 s); -806 swap offer->done p95 > 100 ms over a 60 s window
//  (windows with >= 10 swaps); -807 at 600 s: fewer than NGJ_OFFERS_MIN offers (a sample floor), or more than NGJ_CPU_PCT % of the frames
//  CPU-copied after the warm-up (coverage). verdict=1 at 600 s when none of them happened.
//  G8a boot 3 (owner 2026-12-12): boot 2's -807 was the judge, not the presenter: an idle UI composites few frames (offers 863 at 180 s,
//  870 at 600 s) and no frame went around the presenter (cpu 14 = refused 8 + expired 6, constant from 180 s). The fixed 1000-offer floor
//  is replaced by the sample floor 300 + the coverage rule; the owner swipes for 2 min to give the latency windows data.
//  G8a boot 4 (owner 2026-12-12): an expiry is no longer a failure (NativeGOPSwap.h): late frames are CPU copies inside the 2% rule. -803
//  now also covers an expired swap with no completion by 1000 ms (overdue, after the warm-up); -808 at 600 s: any presenter failure in the
//  boot (GPU error, client death, overdue) even when fewer than 3 left the presenter on. Pass = failures 0, CPU copies (late included) <= 2%.
#define NGJ_ATTACH_S 180u
#define NGJ_VERDICT_S 600u
#define NGJ_PENDING_MS 1000u
#define NGJ_SLOW_MS 100u
#define NGJ_WINDOW_MIN 10u
#define NGJ_OFFERS_MIN 300u
#define NGJ_CPU_PCT 2u
// Frames the display driver brought to the presenter (offered or refused), and those CPU-copied after the warm-up (warm expiries are excused).
static inline uint64_t ngj_frames(const NgrCounters *c) {return c->offers + c->refused + c->refused_off;}
static inline uint64_t ngj_cpu_after_warmup(const NgrCounters *c) {const uint64_t cpu = ngr_cpu(c); return cpu > c->warm ? cpu - c->warm : 0;}
static inline int ngj_coverage_ok(const NgrCounters *c) {return ngj_cpu_after_warmup(c) * 100u <= ngj_frames(c) * NGJ_CPU_PCT;}
typedef struct {uint32_t gpu_faults, gpu_stuck; uint64_t pending_ms;} NgjGpu;   // pending_ms: age of a live swap, expired or not (0 = none)
typedef struct {int verdict, final; unsigned at; uint32_t prev[NGR_BUCKETS], prev_count; uint32_t window_p95; int stopped;} NgrJudge;   // stopped: verdict is a GPU stop code (ngj_gr)
static const char *const ngj_text[] = {"no completed GPU swap by 180 s", "presenter off", "an offered swap neither done nor expired after 1000 ms",
                                       "GPU SMMU fault", "stuck GPU job (no completion for 10 s)", "swap p95 > 100 ms over 60 s", "fewer than 300 offers or more than 2% CPU copies by 600 s",
                                       "a presenter failure (GPU error, client death or no completion in 1000 ms) by 600 s"};
static inline const char *ngj_reason(int code) {return code <= -801 && code >= -808 ? ngj_text[-801 - code] : "";}
// G8b-2 (PLAN-gpu-G8.md §13.8, f): -816 UI frozen, from the GPU watcher's rule (AmethystG8bWatch.h: no display offer and no GPU submission
// for 20 s while the screen was pressed); frozen_at = the watcher's second it fired (0 none). A verdict like the others: the first failure wins.
#define NGJ_FROZEN_TEXT "UI frozen (no display offer and no GPU submission for 20 s while the screen was pressed)"
static inline int ngj_frozen(NgrJudge *j, unsigned seconds, unsigned frozen_at) {
    if (!frozen_at || j->verdict) return 0;
    j->verdict = -816; j->at = seconds;
    return -816;
}
// G8b-3 (PLAN-gpu-G8.md §13.11): -810 a lost device reported by any process (the GPU watcher's text lines, AmethystG8bWatch.h
// g8b_text_lost; lost_at = its second, 0 none). Judged like -816.
#define NGJ_LOST_TEXT "a process reported a lost GPU device (DeviceLost)"
static inline int ngj_devlost(NgrJudge *j, unsigned seconds, unsigned lost_at) {
    if (!lost_at || j->verdict) return 0;
    j->verdict = -810; j->at = seconds;
    return -810;
}
// GR-1a2 (PLAN-gpu-GR.md, owner 2026-12-23): a failed planned GPU reset is the verdict with its own stop code (-850..-867, GR-1b -842 and -849: the probe's
// amethyst_gr_stop_code), never the -804 its closing once caused, and it replaces an earlier code (the stop is the cause). GPU work the
// driver answered without the GPU (its sink's fake completions) without such a stop is -809. Either way never a pass.
#define NGJ_FAKE_TEXT "GPU work answered without the GPU (fake completions)"
#define NGJ_GR_TEXT "the GPU reset failed (its stop code)"
static inline int ngj_gr(NgrJudge *j, unsigned seconds, int gr_stop, uint64_t fakes) {
    const int code = gr_stop ? gr_stop : fakes ? -809 : 0;
    if (!code || j->verdict == code) return 0;
    if (j->verdict && j->stopped) return 0;   // a stop code stays
    if (gr_stop) j->stopped = 1;
    j->verdict = code; j->at = seconds;
    return code;
}
// gr2f-log (bit 37): a GPU fault is the cause of what follows it, so -804 replaces a code of the presenter (gr2f showed -802), of the watcher or a lost
// device; only a stop code of the GPU reset stays. ngr_fault_screen: the same for the screen, at once and not at the next 60 s row.
static inline int ngj_fault(NgrJudge *j, unsigned seconds, int on, uint32_t faults) {
    if (!on || !faults || j->stopped || j->verdict == -804) return 0;
    j->verdict = -804; j->at = seconds;
    return -804;
}
static inline int ngr_fault_screen(int verdict, int on, uint32_t fault, int stopped) {return on && fault && !stopped ? -804 : verdict;}
// GR-1b: a code that only fails the reset test (the GPU runs on): the verdict unless something else failed first.
#define NGJ_GR_SOFT_TEXT "the GPU reset test did not pass (its code; the GPU runs on)"
static inline int ngj_gr_soft(NgrJudge *j, unsigned seconds, int code) {
    if (!code || j->verdict) return 0;
    j->verdict = code; j->at = seconds;
    return code;
}
static inline int ngj_gr_is_soft(int code) {return (code <= -840 && code >= -848 && code != -842) || code == -850 || code == -862 || code == -863;}
static inline const char *ngj_reason_all(int code) {
    return code == -816 ? NGJ_FROZEN_TEXT : code == -810 ? NGJ_LOST_TEXT : code == -809 ? NGJ_FAKE_TEXT : ngj_gr_is_soft(code) ? NGJ_GR_SOFT_TEXT :
           (code <= -850 && code >= -867) || code == -842 || code == -849 ? NGJ_GR_TEXT : ngj_reason(code);
}
// G8b-3: smoothness, its own line and verdict (outside the G8a verdict: the owner's pass for G8b-3 is G8a's rules + -816 + no DeviceLost +
// 0 resprings). At NGJ_VERDICT_S: -812 when the skipped 60 Hz periods are >= NGJ_SKIP_PCT % of all periods since boot (intervals +
// skipped; idle gaps excluded), else 1; 0 (not judged) below NGJ_SMOOTH_MIN periods. Once.
#define NGJ_SKIP_PCT 5u
#define NGJ_SMOOTH_MIN 300u
static inline int ngj_smooth(int *done, unsigned seconds, const NgrInterval *v, uint64_t *periods) {
    *periods = v->total_n + v->total_skipped;
    if (*done || seconds < NGJ_VERDICT_S) return 0;
    *done = 1;
    if (*periods < NGJ_SMOOTH_MIN) return 0;
    return v->total_skipped * 100u >= *periods * NGJ_SKIP_PCT ? -812 : 1;
}
// p95 of this window's swaps (bucket upper bound; the last bucket reports 251 = "above 250 ms"); 0 when fewer than NGJ_WINDOW_MIN.
static inline uint32_t ngj_window_p95(NgrJudge *j, const NgrCounters *c) {
    uint32_t w[NGR_BUCKETS], n = 0;
    for (unsigned b = 0; b < NGR_BUCKETS; ++b) {w[b] = c->lat[b] - j->prev[b]; n += w[b]; j->prev[b] = c->lat[b];}
    j->prev_count = c->lat_count;
    if (n < NGJ_WINDOW_MIN) return 0;
    const uint32_t rank = (uint32_t)(((uint64_t)n * 95u + 99u) / 100u);
    uint32_t seen = 0;
    for (unsigned b = 0; b < NGR_BUCKETS; ++b) {seen += w[b]; if (seen >= rank) return b + 1 < NGR_BUCKETS ? ngr_bound[b] : 251u;}
    return 251u;
}
// Returns the code that failed at this row for the first time (0 otherwise); j->verdict keeps the first.
static inline int ngj_step(NgrJudge *j, unsigned seconds, const NgrCounters *c, const NgjGpu *g) {
    int code = 0;
    j->window_p95 = ngj_window_p95(j, c);
    if (seconds >= NGJ_ATTACH_S && !c->completions) code = -801;
    else if (c->off) code = -802;
    else if (g->pending_ms > NGJ_PENDING_MS || c->overdue) code = -803;
    else if (g->gpu_faults) code = -804;
    else if (g->gpu_stuck) code = -805;
    else if (j->window_p95 > NGJ_SLOW_MS) code = -806;
    else if (seconds >= NGJ_VERDICT_S && (c->offers < NGJ_OFFERS_MIN || !ngj_coverage_ok(c))) code = -807;
    else if (seconds >= NGJ_VERDICT_S && c->presenter_failures) code = -808;
    if (code && !j->verdict) {j->verdict = code; j->at = seconds; return code;}
    return 0;
}
// gr2c (owner 2026-12-25): -803 stayed on the screen for the rest of the boot, so an old one looked like a new one. The log's verdict is unchanged (the
// first failure, for good); the screen shows -803 only for NGR_LATE_SHOWN_MS after a counted late frame, then what the judge says without the late
// frames: `rest` runs beside it on the same rows. counted: overdue frames that count (a frame behind another app's hang does not).
#define NGR_LATE_SHOWN_MS 60000u
typedef struct {uint32_t counted; uint64_t at_ms;} NgrLate;
static inline void ngr_late_note(NgrLate *l, uint64_t counted, uint64_t newest_ms) {
    if (counted > l->counted) l->at_ms = newest_ms;
    l->counted = (uint32_t)counted;
}
static inline int ngr_late_fresh(const NgrLate *l, uint64_t now_ms) {return l->counted && now_ms - l->at_ms < NGR_LATE_SHOWN_MS;}
static inline int ngr_screen_verdict(const NgrLate *l, uint64_t now_ms, int verdict, int rest, int off) {
    if (verdict != -803) return verdict ? verdict : off ? -802 : ngr_late_fresh(l, now_ms) ? -803 : 1;
    if (off) return -802;
    return ngr_late_fresh(l, now_ms) ? -803 : rest ? rest : 1;
}
// The judge's input without the late frames: they are failures of the presenter too (-808).
static inline NgrCounters ngr_without_late(NgrCounters c) {
    c.presenter_failures -= c.presenter_failures < c.overdue ? c.presenter_failures : c.overdue;
    c.overdue = 0;
    return c;
}
// G8a boot 2: one warm-up swap's row ("[g8w] swap=2 offer-deliver=1 deliver-complete=97 ms expired=0 status=0"). deliver-complete is the
// plugin's GPU copy + scanout readback. -1 when it does not fit. A field the swap never reached prints -1 (never delivered).
static inline int ngr_warm_row(char *out, size_t size, unsigned sequence, const NgsWarmFrame *w) {
    const long long od = w->delivered ? (long long)(w->delivered_ms - w->offered_ms) : -1;
    const long long dc = w->delivered && w->completed ? (long long)(w->completed_ms - w->delivered_ms) : -1;
    const int n = snprintf(out, size, "[g8w] swap=%u offer-deliver=%lld deliver-complete=%lld ms expired=%d status=%x",
                           sequence, od, dc, w->expired, (unsigned)w->status);
    return n < 0 || (size_t)n >= size ? -1 : n;
}
// G8a boot 4: one resolved post-warm-up expiry ("[g8x] swap=812 t=163402 ms offer-deliver=0 deliver-done=131 ms offer-done=131 ms depth=3
// late status=0"). t = the offer time (ms since boot); deliver-done = the plugin's work on it until the completion (-1: never delivered, or
// overdue: nothing by 1000 ms); depth = the render backlog at the frame's first fence poll (-1 unknown). -1 when it does not fit.
static inline int ngr_x_row(char *out, size_t size, const NgsXFrame *x) {
    static const char *const what[] = {"?", "late", "late-bad", "overdue", "dead"};
    const long long od = x->delivered ? (long long)(x->delivered_ms - x->offered_ms) : -1;
    const long long dd = x->delivered && x->outcome != NGS_X_OVERDUE ? (long long)(x->done_ms - x->delivered_ms) : -1;
    const int n = snprintf(out, size, "[g8x] swap=%llu t=%llu ms offer-deliver=%lld deliver-done=%lld ms offer-done=%llu ms depth=%d %s status=%x",
                           (unsigned long long)x->sequence, (unsigned long long)x->offered_ms, od, dd,
                           (unsigned long long)(x->done_ms - x->offered_ms), (int)x->depth,
                           what[x->outcome >= 1 && x->outcome <= 4 ? x->outcome : 0], (unsigned)x->status);
    return n < 0 || (size_t)n >= size ? -1 : n;
}
#endif
