// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8b-3 (PLAN-gpu-G8.md §13.11, kernel only): the display queue's present policy, pure C (host-tested by scripts/log/check-g8b3-present.c).
// The display driver (NativeLegacyDisplay.cpp kickOnce) takes its swaps in order. For the swap at the head it knows whether its render work
// has retired (the fence step: still running, retired, or the bound passed) and whether a newer swap is already queued behind it.
//  - skip instead of wait (both modes): a swap whose render work is still running is retired at once, without presenting it, when a newer
//    swap is already queued (G7f-2c waited up to the bound for it first);
//  - mailbox (amethyst-present=mailbox): a swap that is ready is retired without presenting it when a newer one is queued (the newest wins);
//    fifo (the default, amethyst-present=fifo or absent): every ready swap is presented in order. No "immediate" mode: nothing is presented
//    before its render work retired;
//  - pacing: with a refresh rate (sheng-vsync=<Hz>), a ready swap is held until NGQ_PACE_PERCENT % of a refresh period has passed since the
//    previous present (the display timer re-checks it; under mailbox a newer swap arriving meanwhile replaces it);
//  - the expiry drop: when the GPU copy of a presented swap missed the presenter's deadline (100 ms), the frame is dropped instead of being
//    CPU-copied when a newer swap is already queued (ngq_expired).
// The caller holds the display's work loop around every call.
#ifndef NATIVE_GOP_PRESENT_H
#define NATIVE_GOP_PRESENT_H
#include <stddef.h>
#include <stdint.h>
#ifdef KERNEL
#include <libkern/libkern.h>   // snprintf
#else
#include <stdio.h>
#endif
enum {NGQ_FIFO = 0, NGQ_MAILBOX = 1};
// The fence step's answer for the head swap: still running, ready (retired, or no reading: the CPU-only behaviour), or the bound passed.
enum {NGQ_RUNNING = 0, NGQ_READY = 1, NGQ_GAVE_UP = 2};
// What to do with the head swap now.
enum {NGQ_PRESENT = 0, NGQ_SKIP = 1, NGQ_HOLD = 2, NGQ_WAIT = 3, NGQ_LATE = 4};
#define NGQ_PACE_PERCENT 88u
typedef struct {
    int mode;
    uint64_t min_interval_us;          // 0: no pacing
    uint64_t last_present_us;          // the previous present (0 none)
    const void *ready;                 // the head swap already found ready (held for pacing): not asked again
    const void *held;                  // the swap counted in `held` (once per swap)
    uint64_t presented, skipped_running, skipped_mailbox, held_count, dropped_expired, late;
} NgqState;
// amethyst-present's value: "mailbox" or "mbox" (G8c) -> NGQ_MAILBOX, "fifo" or absent -> NGQ_FIFO; *valid = 0 for anything else (fifo then).
static inline int ngq_mode(const char *value, int *valid) {
    *valid = 1;
    if (!value || !value[0]) return NGQ_FIFO;
    const char *m = "mailbox", *f = "fifo";
    unsigned i = 0;
    while (m[i] && value[i] == m[i]) ++i;
    if (!m[i] && !value[i]) return NGQ_MAILBOX;
    i = 0;
    while (f[i] && value[i] == f[i]) ++i;
    if (!f[i] && !value[i]) return NGQ_FIFO;
    // G8c: "mbox" = mailbox, the length of "fifo", so boot-stamped.py --present mbox swaps it in the image without moving a byte.
    if (value[0] == 'm' && value[1] == 'b' && value[2] == 'o' && value[3] == 'x' && !value[4]) return NGQ_MAILBOX;
    *valid = 0;
    return NGQ_FIFO;
}
static inline void ngq_init(NgqState *q, int mode, unsigned hz) {
    __builtin_memset(q, 0, sizeof *q);
    q->mode = mode;
    q->min_interval_us = hz ? (uint64_t)1000000u * NGQ_PACE_PERCENT / 100u / hz : 0;
}
// request: the head swap; fence: NGQ_RUNNING/READY/GAVE_UP (ignored when request was already found ready); newer: a newer swap is queued
// behind it. NGQ_HOLD sets *hold_us (the display timer re-checks then). NGQ_LATE: the bound passed with nothing newer (G7f-2c's late path).
static inline int ngq_decide(NgqState *q, const void *request, int fence, int newer, uint64_t now_us, uint64_t *hold_us) {
    if (q->ready != request) q->ready = 0;
    if (q->ready) fence = NGQ_READY;
    if (fence == NGQ_GAVE_UP) {
        if (newer) {++q->skipped_running; return NGQ_SKIP;}
        ++q->late;
        return NGQ_LATE;
    }
    if (fence == NGQ_RUNNING) {
        if (newer) {++q->skipped_running; return NGQ_SKIP;}
        return NGQ_WAIT;
    }
    if (q->mode == NGQ_MAILBOX && newer) {q->ready = 0; ++q->skipped_mailbox; return NGQ_SKIP;}
    if (q->min_interval_us && q->last_present_us && now_us - q->last_present_us < q->min_interval_us) {
        q->ready = request;
        if (q->held != request) {q->held = request; ++q->held_count;}
        *hold_us = q->min_interval_us - (now_us - q->last_present_us);
        return NGQ_HOLD;
    }
    q->ready = 0;
    q->last_present_us = now_us;
    ++q->presented;
    return NGQ_PRESENT;
}
// The GPU copy of a presented swap ended with status (0 done; else it failed or missed the deadline). 1: drop the frame (no CPU copy) because a
// newer swap is queued and the copy only missed the deadline; 0: the CPU copy as before.
#define NGQ_STATUS_TIMEOUT ((int)0xe00002d6)   /* kIOReturnTimeout: the presenter's deadline */
static inline int ngq_expired(NgqState *q, int status, int newer) {
    if (status != NGQ_STATUS_TIMEOUT || !newer) return 0;
    ++q->dropped_expired;
    return 1;
}
// sp1 (PLAN-min-boots.md 20): the display waited for a frame's drawing to end before it offered the frame to the GPU copy. The copy goes into the
// same ring, behind the drawing, and every job there starts after the one before it has ended: that wait only cost time. A frame may go early when
// all unfinished GPU jobs are the render server's own (tag), at most NGE_JOBS. job: the driver's list of newest jobs {fence, tag}.
#define NGE_JOBS 8u
static inline int nge_own(const uint64_t (*job)[2], unsigned n, uint32_t submitted, uint32_t retired, uint64_t tag) {
    const uint32_t open = submitted - retired;
    if (!open || open > NGE_JOBS) return 0;
    for (uint32_t k = 1; k <= open; ++k) {
        unsigned i = 0;
        while (i < n && !((uint32_t)job[i][0] == retired + k && job[i][1] == tag)) ++i;
        if (i == n) return 0;
    }
    return 1;
}
// The pacing would not hold a ready frame now.
static inline int nge_paced(const NgqState *q, uint64_t now_us) {
    return !q->min_interval_us || !q->last_present_us || now_us - q->last_present_us >= q->min_interval_us;
}
// Totals since boot. broken: a copy ended before the drawing it shows (the order this rests on is not true): -881, and no frame goes early any more.
typedef struct {uint64_t frames, wait_us, copy_us, early, refused, unfinished, broken, looks, busy, empty, unknown;} NgeCount;
static inline int nge_verdict(int on, const NgeCount *c) {return !on ? 0 : c->broken ? -881 : c->early ? 1 : 0;}
// The [sp1] row: what happened in the last ms; cpu_pct: all cores together in % of one core, core_pct: the busiest. -1 when it does not fit.
static inline int nge_row(char *out, size_t size, uint64_t uptime_ms, uint32_t ms, int on, const NgeCount *a, const NgeCount *b, uint64_t cpu_frames, unsigned cpu_pct, unsigned core_pct) {
    const uint64_t g = b->frames - a->frames, all = g + cpu_frames, looks = b->looks - a->looks, d = g ? g : 1, l = looks ? looks : 1, m = ms ? ms : 1;
    const int n = snprintf(out, size, "[sp1] uptime %llu ms, %u ms: shown %llu frames (GPU %llu CPU %llu), %llu.%llu/s; a frame: every %llu us, waited for drawing %llu us, present %llu us; "
                           "GPU busy %llu%% (emptying for a switch %llu%%), not known %llu%%; CPU %u%% of a core, busiest %u%%; early %s +%llu refused +%llu late +%llu; verdict %d",
                           (unsigned long long)uptime_ms, ms, (unsigned long long)all, (unsigned long long)g, (unsigned long long)cpu_frames,
                           (unsigned long long)(all * 1000u / m), (unsigned long long)(all * 10000u / m % 10u), (unsigned long long)(all ? ms * 1000ull / all : 0),
                           (unsigned long long)((b->wait_us - a->wait_us) / d), (unsigned long long)((b->copy_us - a->copy_us) / d),
                           (unsigned long long)((b->busy - a->busy) * 100u / l), (unsigned long long)((b->empty - a->empty) * 100u / l), (unsigned long long)((b->unknown - a->unknown) * 100u / l),
                           cpu_pct, core_pct, on ? "on" : "off", (unsigned long long)(b->early - a->early), (unsigned long long)(b->refused - a->refused),
                           (unsigned long long)(b->unfinished - a->unfinished), nge_verdict(on, b));
    return n < 0 || (size_t)n >= size ? -1 : n;
}
// gr2f (PLAN-min-boots.md 23): what the GPU driver's frees cost. Totals since boot; longest: since the last row. bad: the driver's tree of mappings did
// not hold one it was asked to free (-884: refused before a page-table entry changed, that address space is closed). spaces: address spaces on the tree.
typedef struct {uint64_t frees, us, mib; uint32_t calls, call_us, spaces, bad;} NveCount;
static inline int nve_verdict(int on, const NveCount *c) {return c->bad ? -884 : on && c->spaces ? 1 : 0;}
static inline int nve_row(char *out, size_t size, uint64_t uptime_ms, uint32_t ms, int on, const NveCount *a, const NveCount *b, uint64_t longest_us) {
    const int n = snprintf(out, size, "[vmf] uptime %llu ms, %u ms: %llu GPU buffers freed (%llu MiB), total %llu us, longest %llu us; free calls %u held the driver lock %u us; tree %s, address spaces %u; verdict %d",
                           (unsigned long long)uptime_ms, ms, (unsigned long long)(b->frees - a->frees), (unsigned long long)(b->mib - a->mib), (unsigned long long)(b->us - a->us),
                           (unsigned long long)longest_us, b->calls - a->calls, b->call_us - a->call_us, on ? "on" : "off", b->spaces, nve_verdict(on, b));
    return n < 0 || (size_t)n >= size ? -1 : n;
}
// The [g8p] row (totals since boot). -1 when it does not fit.
static inline int ngq_row(char *out, size_t size, unsigned seconds, const NgqState *q) {
    const int n = snprintf(out, size, "[g8p] t=%u s mode=%s pace=%llu us presented=%llu skipped-running=%llu skipped-mailbox=%llu held=%llu "
                           "dropped-expired=%llu late=%llu", seconds, q->mode == NGQ_MAILBOX ? "mailbox" : "fifo", (unsigned long long)q->min_interval_us,
                           (unsigned long long)q->presented, (unsigned long long)q->skipped_running, (unsigned long long)q->skipped_mailbox,
                           (unsigned long long)q->held_count, (unsigned long long)q->dropped_expired, (unsigned long long)q->late);
    return n < 0 || (size_t)n >= size ? -1 : n;
}
#endif
