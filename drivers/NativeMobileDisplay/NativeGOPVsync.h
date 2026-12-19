// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8c (PLAN-gpu-G8.md §13.19, owner 2026-12-19): the vsync judge and the slow-swipe frame window. Pure C (host-tested by
// Test/check-gop-vsync.c); the display driver feeds the vsync part from its refresh tick, the presenter feeds the window from its offers.
//
// Vsync (NativeLegacyDisplay's tick, sheng-vsync=60, the original sender bound): a send is one call of the original sender with a client
// registered (its list head at +5592 non-null). "Idle" = no client registered (owner decision 3): the original sends nothing then.
//   -821 a 60 s window with >= NGV_JUDGE_NS of client time whose rate is outside 59..61 /s;
//   -822 a send with no client (the head re-read right before the call was null);
//   -823 no client ever registered by NGV_REGISTER_S (the binding unused: a fail, owner decision 2).
// Window (owner decision 1): the 60 s after the owner's volume-up press (AmethystButtons sets the mark); every offered frame in it.
//   -824 p50 outside 16.7 +- 1 ms (the 0.25 ms bin's upper bound in 15.75..17.75) or skipped >= 5 % of the 60 Hz periods;
//   -825 no window by the verdict (no press), or fewer than NGW_MIN_INTERVALS intervals in it (nothing judged).
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "NativeGOPRow.h"   // NgrInterval, ngi_offer/ngi_pct; snprintf (libkern in the kernel, stdio on the host)

#define NGV_RATE_MIN 59u
#define NGV_RATE_MAX 61u
#define NGV_JUDGE_NS 50000000000ull     // a window is judged with at least 50 s of client time in it
#define NGV_REGISTER_S 300u
#define NGW_SPAN_US 60000000ull
#define NGW_MIN_INTERVALS 30u
#define NGW_P50_LO_US 15750u
#define NGW_P50_HI_US 17750u
#define NGW_SKIP_PERMILLE 50u

typedef struct {
    // since boot
    uint64_t sends, no_client, late, registrations, removals;
    uint64_t first_args[3][3];
    uint32_t first_n, ever, registered_at_s, client;   // client: a client registered at the last tick; registered_at_s = uptime
    int verdict;                                        // the first failure (latched), 0 none
    // the 60 s window (reset at each row)
    uint64_t w_sends, w_client_ns, w_last_send_ns;
    uint32_t w_rate_min_x10, w_rate_max_x10, w_judged;
} NgvState;

// A tick found a client and called the sender with (count, time, interval); head_after = the list head re-read right before the call.
static inline void ngv_send(NgvState *v, uint64_t now_ns, uint64_t interval_ns, uint64_t count, uint64_t time, uint64_t interval,
                            int head_before_call, unsigned seconds) {
    if (!v->client) {v->client = 1; ++v->registrations; if (!v->ever) {v->ever = 1; v->registered_at_s = seconds;}}
    if (!head_before_call) {++v->no_client; if (!v->verdict) v->verdict = -822;}
    if (v->first_n < 3u) {v->first_args[v->first_n][0] = count; v->first_args[v->first_n][1] = time; v->first_args[v->first_n][2] = interval; ++v->first_n;}
    ++v->sends; ++v->w_sends;
    // client time: the gap since the last send while a client stayed registered, up to two intervals (a longer gap is not client time)
    if (v->w_last_send_ns && now_ns > v->w_last_send_ns && now_ns - v->w_last_send_ns <= 2u * interval_ns) v->w_client_ns += now_ns - v->w_last_send_ns;
    v->w_last_send_ns = now_ns;
}
// A tick found no client: the episode ends (the tick stops by itself until the next registration arms it).
static inline void ngv_idle(NgvState *v) {
    if (v->client) {v->client = 0; ++v->removals;}
    v->w_last_send_ns = 0;
}
static inline void ngv_late(NgvState *v) {++v->late;}
// The window's rate in tenths per second, rounded (0 when no client time): the intervals between sends over the client time.
static inline uint32_t ngv_rate_x10(const NgvState *v) {
    return v->w_client_ns ? (uint32_t)(((v->w_sends > 0 ? v->w_sends - 1u : 0u) * 10000000000ull + v->w_client_ns / 2u) / v->w_client_ns) : 0u;   // rounded
}
// Close the 60 s window: judge it when it held enough client time, then the window starts over. seconds = uptime of the row.
static inline void ngv_close(NgvState *v, unsigned seconds) {
    const uint32_t r = ngv_rate_x10(v);
    v->w_judged = 0;
    if (v->w_client_ns >= NGV_JUDGE_NS) {
        v->w_judged = 1;
        if (!v->w_rate_min_x10 || r < v->w_rate_min_x10) v->w_rate_min_x10 = r;
        if (r > v->w_rate_max_x10) v->w_rate_max_x10 = r;
        if ((r < NGV_RATE_MIN * 10u || r > NGV_RATE_MAX * 10u) && !v->verdict) v->verdict = -821;
    }
    if (seconds >= NGV_REGISTER_S && !v->ever && !v->verdict) v->verdict = -823;
}
// The [g8v] row for the window just closed (call ngv_close first), then the window counters reset.
static inline int ngv_row(char *out, size_t size, unsigned seconds, NgvState *v, unsigned hz) {
    const uint32_t r = ngv_rate_x10(v);
    const int n = snprintf(out, size, "[g8v] t=%u s hz=%u client=%u registered=%llu removed=%llu sends=%llu window sends=%llu client-time=%llu ms rate=%u.%u/s%s "
        "no-client=%llu late=%llu first-registered=%suptime %u s verdict=%d",
        seconds, hz, v->client, (unsigned long long)v->registrations, (unsigned long long)v->removals, (unsigned long long)v->sends,
        (unsigned long long)v->w_sends, (unsigned long long)(v->w_client_ns / 1000000ull), r / 10u, r % 10u, v->w_judged ? " (judged)" : "",
        (unsigned long long)v->no_client, (unsigned long long)v->late, v->ever ? "" : "never/", v->registered_at_s, v->verdict);
    v->w_sends = 0; v->w_client_ns = 0; v->w_judged = 0;
    return n < 0 || (size_t)n >= size ? -1 : n;
}

typedef struct {
    NgrInterval iv;
    uint64_t start_us;
    uint32_t state;      // 0 waiting for the press, 1 running, 2 closed
    int verdict;         // set when closed: 1 pass, -824, -825
} NgwWindow;
// Every offered frame (under the presenter's gate). mark = the owner pressed volume up (any time before).
static inline void ngw_offer(NgwWindow *w, uint64_t now_us, uint32_t mark) {
    if (w->state == 0 && mark) {w->state = 1; w->start_us = now_us; w->iv.last_us = 0;}
    if (w->state == 1 && now_us - w->start_us <= NGW_SPAN_US) ngi_offer(&w->iv, now_us);
}
// Close the window once 60 s have passed since it started (the next row after). 1 when it closed now.
static inline int ngw_close(NgwWindow *w, uint64_t now_us) {
    if (w->state != 1 || now_us - w->start_us < NGW_SPAN_US) return 0;
    w->state = 2;
    const NgrInterval *v = &w->iv;
    const uint64_t frames = (uint64_t)v->n + v->skipped;
    const unsigned permille = frames ? (unsigned)(v->skipped * 1000u / frames) : 0;
    const uint32_t p50 = ngi_pct(v, 50);
    if (v->n < NGW_MIN_INTERVALS) w->verdict = -825;
    else if (p50 < NGW_P50_LO_US || p50 > NGW_P50_HI_US || permille >= NGW_SKIP_PERMILLE) w->verdict = -824;
    else w->verdict = 1;
    return 1;
}
static inline int ngw_row(char *out, size_t size, const NgwWindow *w) {
    const NgrInterval *v = &w->iv;
    const uint64_t frames = (uint64_t)v->n + v->skipped;
    const unsigned permille = frames ? (unsigned)(v->skipped * 1000u / frames) : 0;
    const uint32_t p50 = ngi_pct(v, 50), p95 = ngi_pct(v, 95);
    const int n = snprintf(out, size, "[g8m] swipe window 60 s: intervals=%u p50<=%u.%02u p95<=%u.%02u max=%u.%02u ms skipped=%llu (%u.%u%%) idle-gaps=%u verdict=%d",
        v->n, p50 / 1000u, p50 % 1000u / 10u, p95 / 1000u, p95 % 1000u / 10u, v->max_us / 1000u, v->max_us % 1000u / 10u,
        (unsigned long long)v->skipped, permille / 10u, permille % 10u, v->idle, w->verdict);
    return n < 0 || (size_t)n >= size ? -1 : n;
}
// The G8c verdict: vsync first (-821/-822/-823), then the window (-824/-825; no window by the verdict = -825). 1 = pass.
static inline int ngc_verdict(const NgvState *v, const NgwWindow *w) {
    if (v->verdict) return v->verdict;
    if (!v->ever) return -823;
    if (w->state != 2) return -825;
    return w->verdict;
}
