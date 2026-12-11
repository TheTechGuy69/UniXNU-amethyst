// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8a (PLAN-gpu-G8.md 3.6): the 60 s [g8] row. Pure C (host-tested by Test/check-gop-swap.c): swap offer->done latency in fixed buckets
// (percentiles are reported as the bucket's upper bound, "<=N ms"; the true maximum is kept), and the row formatter. The row reports totals
// since boot. The vsync, brightness and DCS fields join at G8c/G8d.
#ifndef NATIVE_GOP_ROW_H
#define NATIVE_GOP_ROW_H
#include <stddef.h>
#include <stdint.h>
#ifdef KERNEL
#include <libkern/libkern.h>   // snprintf
#else
#include <stdio.h>
#endif

#define NGR_BUCKETS 8u
static const uint32_t ngr_bound[NGR_BUCKETS] = {4u, 8u, 17u, 33u, 50u, 100u, 250u, 0xffffffffu};   // last = above 250 ms (reported as max)

typedef struct {
    uint64_t offers, completions, failures, abandoned, expired, refused, refused_off, stale;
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
// Frames that took the CPU copy because the GPU path declined or failed them.
static inline uint64_t ngr_cpu(const NgrCounters *c) {return c->refused + c->refused_off + c->failures + c->abandoned + c->expired;}
// Returns the length written (snprintf), or -1 when it does not fit.
static inline int ngr_row(char *out, size_t size, unsigned seconds, const NgrCounters *c) {
    const int n = snprintf(out, size,
        "[g8] t=%u s presenter=%s offers=%llu done=%llu failed=%llu abandoned=%llu expired=%llu refused=%llu off-refused=%llu stale=%llu "
        "cpu=%llu waits=%llu timeouts=%llu lat p50<=%u p95<=%u max=%u ms (n=%u) refused-callers=%llu/%u",
        seconds, c->off ? "off" : "on", (unsigned long long)c->offers, (unsigned long long)c->completions, (unsigned long long)c->failures,
        (unsigned long long)c->abandoned, (unsigned long long)c->expired, (unsigned long long)c->refused, (unsigned long long)c->refused_off,
        (unsigned long long)c->stale, (unsigned long long)ngr_cpu(c), (unsigned long long)c->waits, (unsigned long long)c->wait_timeouts,
        ngr_pct(c, 50), ngr_pct(c, 95), c->lat_max, c->lat_count, (unsigned long long)c->handoff_refused, c->accel_refused);
    return n < 0 || (size_t)n >= size ? -1 : n;
}
#endif
