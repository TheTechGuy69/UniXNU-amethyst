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
// The [g8p] row (totals since boot). -1 when it does not fit.
static inline int ngq_row(char *out, size_t size, unsigned seconds, const NgqState *q) {
    const int n = snprintf(out, size, "[g8p] t=%u s mode=%s pace=%llu us presented=%llu skipped-running=%llu skipped-mailbox=%llu held=%llu "
                           "dropped-expired=%llu late=%llu", seconds, q->mode == NGQ_MAILBOX ? "mailbox" : "fifo", (unsigned long long)q->min_interval_us,
                           (unsigned long long)q->presented, (unsigned long long)q->skipped_running, (unsigned long long)q->skipped_mailbox,
                           (unsigned long long)q->held_count, (unsigned long long)q->dropped_expired, (unsigned long long)q->late);
    return n < 0 || (size_t)n >= size ? -1 : n;
}
#endif
