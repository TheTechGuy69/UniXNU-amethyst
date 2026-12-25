// SPDX-License-Identifier: BSD-2-Clause-Patent
// W3 thermal guard (owner 2026-12-10, PLAN-wifi.md 39): in the live hold of a boot at 763 MHz, the hottest GPU/SoC sensor at 70.0 C or more
// logs a WARNING (temperatures, clock, uptime) and votes 510 MHz; below 65.0 C (5 C of hysteresis) it votes 763 MHz again, logged. Each vote
// is one armed GMU doorbell for exactly that table level (AmethystGpuG5.h revote_level). Pure logic: check-gpu-thermal.c runs it on the host.
// Kept from G7f-2e as the backstop: at 75.0 C while at 510 MHz the guard hands over to G7f-2e's rule (264 MHz once, the service closes if hot
// again). A failed 510 vote closes the service (the clock could not come down); a failed 763 vote stays at 510 for the boot (no retry).
// Boots at another level (510 or 264 MHz) keep G7f-2e's rule unchanged: the guard does nothing there.
#ifndef AMETHYST_GPU_THERMAL_H
#define AMETHYST_GPU_THERMAL_H
#include <stdint.h>
#define AGT_HOT_DECI 700        // 70.0 C: WARNING, 763 -> 510 MHz
#define AGT_COOL_DECI 650       // below 65.0 C: 510 -> 763 MHz
#define AGT_LIMIT_DECI 750      // 75.0 C at 510 MHz: G7f-2e's rule takes over
#define AGT_TOP_KHZ 763000u
#define AGT_LOW_KHZ 510000u
#define AGT_TOP_LEVEL 2u        // ag4f_levels index of 763 MHz
#define AGT_LOW_LEVEL 1u        // ag4f_levels index of 510 MHz
enum {AGT_NONE, AGT_DROP, AGT_RETURN, AGT_LIMIT};
struct agt_state {
    unsigned on;          // the boot runs at 763 MHz: the guard owns the 70 C rule
    unsigned throttled;   // at 510 MHz by the guard
    unsigned limited;     // handed over to G7f-2e's rule (75 C at 510, or a failed drop): the guard is done
    unsigned stuck;       // the 763 vote failed: stays at 510 for the boot
    unsigned drops, returns, failed_drops, failed_returns;
};
static inline void agt_init(struct agt_state *t, unsigned boot_khz) {
    *t = (struct agt_state){0};
    t->on = boot_khz == AGT_TOP_KHZ;
}
// One reading (the hottest valid sensor, 0.1 C): the vote to make now, if any.
static inline unsigned agt_step(const struct agt_state *t, int hottest_deci) {
    if (!t->on || t->limited) return AGT_NONE;
    if (!t->throttled) return hottest_deci >= AGT_HOT_DECI ? AGT_DROP : AGT_NONE;
    if (hottest_deci >= AGT_LIMIT_DECI) return AGT_LIMIT;
    if (!t->stuck && hottest_deci < AGT_COOL_DECI) return AGT_RETURN;
    return AGT_NONE;
}
// What the vote did. Returns 1 when the service must close (the clock did not come down).
static inline int agt_done(struct agt_state *t, unsigned action, int ok) {
    switch (action) {
    case AGT_DROP:
        if (ok) {t->throttled = 1; ++t->drops; return 0;}
        ++t->failed_drops; t->limited = 1; return 1;
    case AGT_RETURN:
        if (ok) {t->throttled = 0; ++t->returns; return 0;}
        ++t->failed_returns; t->stuck = 1; return 0;
    case AGT_LIMIT:
        t->limited = 1; return 0;
    default: return 0;
    }
}
// The level the next vote names (ag4f_levels index), for the guard's revote_level.
static inline unsigned agt_level(unsigned action) {return action == AGT_DROP ? AGT_LOW_LEVEL : AGT_TOP_LEVEL;}
// The hottest valid sensor (raw TSENS status words, AmethystGpuG7d.h ag7d_decode): 1 and *deci, or 0 when none is valid.
typedef int (*agt_decode_fn)(uint32_t status, int *deci);
static inline int agt_hottest(const uint32_t *raw, unsigned n, agt_decode_fn decode, int *deci) {
    int any = 0, best = 0;
    for (unsigned i = 0; i < n; ++i) {
        int d = 0;
        if (!decode(raw[i], &d)) continue;
        if (!any || d > best) best = d;
        any = 1;
    }
    *deci = best;
    return any;
}
// One second of the hold: the reading, the vote (vote(ctx, ag4f index) returns 1 when the GMU acknowledged in time) and the new state.
// Returns what happened: 0 nothing, AGT_DROP / AGT_RETURN / AGT_LIMIT, or -AGT_DROP (the drop failed: close) / -AGT_RETURN (stays at 510).
typedef int (*agt_vote_fn)(void *ctx, unsigned level);
static inline int agt_tick(struct agt_state *t, const uint32_t *raw, unsigned n, agt_decode_fn decode, agt_vote_fn vote, void *ctx, int *hottest) {
    int d = 0;
    if (!agt_hottest(raw, n, decode, &d)) {*hottest = 0; return 0;}   // no valid reading: G7f-2e's bad-reading rule decides
    *hottest = d;
    const unsigned action = agt_step(t, d);
    if (action == AGT_NONE) return 0;
    if (action == AGT_LIMIT) {agt_done(t, action, 1); return AGT_LIMIT;}
    const int ok = vote(ctx, agt_level(action));
    agt_done(t, action, ok);
    return ok ? (int)action : -(int)action;
}
// The G7f-2e 70 C rule (264 MHz once, then close) applies only when the guard does not own the reading.
static inline int agt_old_rule(const struct agt_state *t) {return !t->on || t->limited;}
// gr2c (owner 2026-12-25): a warning row at 65.0 C, before the clock drops at 70.0 C: once per crossing (again only after 63.0 C), and one when it
// is over. It only says; it votes nothing. now: seconds. 1 = print "reached", 2 = print "over" (lasted, highest), 0 nothing.
#define AGT_WARN_DECI 650
#define AGT_WARN_OVER_DECI 630
struct agt_warn {unsigned on, count, since, lasted; int highest;};
static inline int agt_warn_step(struct agt_warn *w, int hottest_deci, unsigned now) {
    if (!w->on) {
        if (hottest_deci < AGT_WARN_DECI) return 0;
        w->on = 1; ++w->count; w->since = now; w->highest = hottest_deci;
        return 1;
    }
    if (hottest_deci > w->highest) w->highest = hottest_deci;
    if (hottest_deci >= AGT_WARN_OVER_DECI) return 0;
    w->on = 0; w->lasted = now - w->since;
    return 2;
}
#endif
