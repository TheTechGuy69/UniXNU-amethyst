// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8b-2 (PLAN-gpu-G8.md §13.8, d): the plugin's per-frame timing, which each completion carries (NGPComplete.reserved, NativeGOPWire.h
// ngp_timing): the wait for the frame's own rendering (in flight), the import of its pages, encode + commit, the GPU's copy. Collected per
// 60 s window under the presenter's gate and logged with the [g8] row:
//   [g8t] t=120 s timed=3412 untimed=0 in-flight 12.4 30.8 87.8 | import 0.1 0.3 1.2 | encode 0.4 0.9 2.0 | gpu 3.1 4.0 9.0 ms
// (each phase: p50, p95, max; the code's lower bound, 100 us steps up to 12.8 ms, then 1 ms). untimed: completions without timing (a plugin
// before G8b-2). C-style, compiled as C++ (NativeGOPWire.h); host-tested by scripts/log/check-g8b2-timing.c.
#ifndef NATIVE_GOP_TIMING_H
#define NATIVE_GOP_TIMING_H
#include <stddef.h>
#include <stdint.h>
#include "NativeGOPWire.h"
#ifdef KERNEL
#include <libkern/libkern.h>   // snprintf
#else
#include <stdio.h>
#endif
#define NGT_PHASES 4u
typedef struct {
    uint32_t bins[NGT_PHASES][256];
    uint32_t timed, untimed;
} NgtTiming;
static inline void ngt_add(NgtTiming *t, uint32_t timing) {
    if (!timing) {++t->untimed; return;}
    ++t->timed;
    for (unsigned p = 0; p < NGT_PHASES; ++p) ++t->bins[p][(timing >> (8u * p)) & 255u];
}
// pct 100 = the largest code seen.
static inline uint64_t ngt_pct_us(const NgtTiming *t, unsigned phase, unsigned pct) {
    if (!t->timed) return 0;
    const uint32_t rank = (uint32_t)(((uint64_t)t->timed * pct + 99u) / 100u);
    uint32_t seen = 0;
    for (unsigned c = 0; c < 256; ++c) {seen += t->bins[phase][c]; if (seen >= rank && t->bins[phase][c]) return ngp_time_us(c);}
    return ngp_time_us(255);
}
// The window's row, then the window restarts. 0 (nothing written) when no completion came in the window; -1 when it does not fit.
static inline int ngt_row(char *out, size_t size, unsigned seconds, NgtTiming *t) {
    if (!t->timed && !t->untimed) return 0;
    static const char *const name[NGT_PHASES] = {"in-flight", "import", "encode", "gpu"};
    int n = snprintf(out, size, "[g8t] t=%u s timed=%u untimed=%u", seconds, t->timed, t->untimed);
    for (unsigned p = 0; p < NGT_PHASES && n >= 0 && (size_t)n < size; ++p) {
        const uint64_t v[3] = {ngt_pct_us(t, p, 50), ngt_pct_us(t, p, 95), ngt_pct_us(t, p, 100)};
        n += snprintf(out + n, size - (size_t)n, "%s%s %llu.%llu %llu.%llu %llu.%llu", p ? " | " : " ", name[p],
                      (unsigned long long)(v[0] / 1000), (unsigned long long)(v[0] % 1000 / 100), (unsigned long long)(v[1] / 1000),
                      (unsigned long long)(v[1] % 1000 / 100), (unsigned long long)(v[2] / 1000), (unsigned long long)(v[2] % 1000 / 100));
    }
    if (n >= 0 && (size_t)n < size) n += snprintf(out + n, size - (size_t)n, " ms");
    __builtin_memset(t, 0, sizeof *t);
    return n < 0 || (size_t)n >= size ? -1 : n;
}
#endif
