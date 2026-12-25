// SPDX-License-Identifier: BSD-2-Clause-Patent
// gr2b (PLAN-min-boots.md 13): where the time goes, from about 90 short looks a second at the driver's own notes (no register, nothing decided here).
// 1. WebKit's time in four parts: the GPU runs its job; its work waits (its jobs behind others, or its turn on the GPU's table); nothing of it is
//    waiting or running (its own CPU side, or it is idle); not known (the driver's lock was held). The screen copies by the CPU stand beside it.
// 2. Who had the GPU in the last seconds, as runs, printed when a screen frame is late.
// Pure C; host test: check-gpu-split.c.
#ifndef AMETHYST_GPU_SPLIT_H
#define AMETHYST_GPU_SPLIT_H
#include <stdint.h>
#include <string.h>
#define AGW_ROW_S 10u
#define AGW_RUNS 64u
#define AGW_BACK_MS 2000u        // a late frame's row goes back this far
#define AGW_IDLE 0ull            // tags are up to 8 characters of a process name: neither of these can be one
#define AGW_LOCKED ~0ull
#define AGW_OTHER (~0ull - 1u)   // a job older than the driver's list of 16
enum {AGW_GPU = 0, AGW_WAIT = 1, AGW_CPU = 2, AGW_UNKNOWN = 3, AGW_PARTS = 4};
// One look. known 0: the lock was held. tag/fence: the driver's last 16 submissions; waiter: who waits for a turn.
struct agw_look {uint32_t known, submitted, retired, n, waiters; struct {uint32_t fence; uint64_t tag;} job[16]; uint64_t waiter[8];};
struct agw_run {uint64_t tag, from_ms; uint32_t jobs;};
struct agw_split {
    uint32_t part[AGW_PARTS], samples, idle, others;   // samples in this window; idle: nothing on the GPU; others: another app's job
    uint32_t runs;                                     // runs ever begun; run[(runs - 1) % AGW_RUNS] is the current one
    uint32_t last_retired, seen;
    uint64_t last_ms;
    struct agw_run run[AGW_RUNS];
};
static inline uint64_t agw_running(const struct agw_look *k) {
    if (!k->known) return AGW_LOCKED;
    if (k->submitted == k->retired) return AGW_IDLE;
    for (uint32_t i = 0; i < k->n; ++i) if (k->job[i].fence == k->retired + 1u) return k->job[i].tag;
    return AGW_OTHER;
}
static inline unsigned agw_part(const struct agw_look *k, uint64_t web) {
    if (!k->known) return AGW_UNKNOWN;
    if (agw_running(k) == web) return AGW_GPU;
    for (uint32_t i = 0; i < k->n; ++i) if (k->job[i].tag == web && (int32_t)(k->job[i].fence - k->retired) > 0) return AGW_WAIT;
    for (uint32_t i = 0; i < k->waiters; ++i) if (k->waiter[i] == web) return AGW_WAIT;
    return AGW_CPU;
}
static inline void agw_add(struct agw_split *s, const struct agw_look *k, uint64_t web, uint64_t now_ms) {
    const uint64_t tag = agw_running(k);
    ++s->part[agw_part(k, web)]; ++s->samples;
    if (tag == AGW_IDLE) ++s->idle;
    else if (tag != AGW_LOCKED && tag != web) ++s->others;
    const uint32_t ended = k->known && s->seen ? k->retired - s->last_retired : 0u;
    if (k->known) {s->last_retired = k->retired; s->seen = 1;}
    if (s->runs) s->run[(s->runs - 1u) % AGW_RUNS].jobs += ended;   // what ended since the last look ended in the run before this one
    if (!s->runs || s->run[(s->runs - 1u) % AGW_RUNS].tag != tag) {
        const struct agw_run r = {tag, now_ms, 0};
        s->run[s->runs++ % AGW_RUNS] = r;
    }
    s->last_ms = now_ms;
}
static inline void agw_window(struct agw_split *s) {memset(s->part, 0, sizeof s->part); s->samples = s->idle = s->others = 0;}
static inline unsigned agw_pct(uint32_t n, uint32_t of) {return of ? (unsigned)((n * 100ull + of / 2u) / of) : 0u;}
static inline void agw_name(uint64_t tag, char out[12]) {
    if (tag == AGW_IDLE || tag == AGW_LOCKED || tag == AGW_OTHER) {strlcpy(out, tag == AGW_IDLE ? "nobody" : tag == AGW_LOCKED ? "(locked)" : "(old job)", 12); return;}
    for (unsigned i = 0; i < 8; ++i) {const char c = (char)(tag >> (8 * i)); out[i] = c == 0 || (c >= 32 && c < 127) ? c : '?';}
    out[8] = 0;
}
// The runs of the last AGW_BACK_MS before now, oldest first: " name ms(jobs)". Returns how many; *cut: the list did not reach back so far, or the row was full.
static inline unsigned agw_history(const struct agw_split *s, uint64_t now_ms, char *out, unsigned size, unsigned *cut) {
    const uint64_t back = now_ms > AGW_BACK_MS ? now_ms - AGW_BACK_MS : 0;
    uint32_t k = s->runs > AGW_RUNS ? s->runs - AGW_RUNS : 0;
    unsigned at = 0, shown = 0;
    *cut = s->runs > AGW_RUNS && s->run[k % AGW_RUNS].from_ms > back;
    if (size) out[0] = 0;
    for (; k < s->runs; ++k) {
        const struct agw_run *r = &s->run[k % AGW_RUNS];
        const uint64_t end = k + 1u < s->runs ? s->run[(k + 1u) % AGW_RUNS].from_ms : now_ms, from = r->from_ms > back ? r->from_ms : back;
        if (end <= from) continue;
        char name[12];
        agw_name(r->tag, name);
        const int w = snprintf(out + at, size - at, " %s %u(%u)", name, (unsigned)(end - from), r->jobs);
        if (w < 0 || (unsigned)w >= size - at) {out[at] = 0; *cut = 1; break;}
        at += (unsigned)w; ++shown;
    }
    return shown;
}
#endif
