// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8b-2 (PLAN-gpu-G8.md §13.8-13.9): two rules of the GPU watcher, pure C (host-tested by check-g8b2-watch.c).
//  - The UI-frozen rule (-816): the G8b-1 freeze left the presenter idle with nothing pending, so G8a's judge passed it. Frozen = at least
//    G8BF_FROZEN_S seconds with neither a new display offer nor a new GPU submission, while the owner pressed the screen at least
//    G8BF_PRESSES times in that stretch (an idle UI nobody touches is not frozen). Armed only after the first offer. Fires once.
//  - Plugin text lines (the render server's stream, the scanout line, each process's first problem): the plugin writes a line one character
//    per call, so a read can catch it half-written. A line is printed when it reads the same on two consecutive watcher seconds and differs
//    from the line printed last.
#ifndef AMETHYST_G8B_WATCH_H
#define AMETHYST_G8B_WATCH_H
#include <stdint.h>
#include <string.h>
#define G8BF_FROZEN_S 20u
#define G8BF_PRESSES 2u
#define G8BF_RING 16u
struct G8bFreeze {
    uint64_t offers;
    uint32_t submitted, presses;
    unsigned progress_t;             // the last second offers or submissions moved
    unsigned press_t[G8BF_RING];     // the seconds of the newest presses
    unsigned press_n;
    int armed, fired;
};
// One watcher second. Returns 1 the one time the rule fires; *idle_s and *pressed then say how long and how many presses. arm: the rule may arm.
static inline int g8bf_step_arm(struct G8bFreeze *f, int arm, unsigned t, uint64_t offers, uint32_t submitted, uint32_t presses, unsigned *idle_s, unsigned *pressed) {
    if (!f->armed) {
        f->offers = offers; f->submitted = submitted; f->presses = presses; f->progress_t = t;
        f->armed = arm;
        return 0;
    }
    uint32_t added = presses - f->presses;                       // each new press at this second (a jump or reset: at most a ring's worth)
    if (added > G8BF_RING) added = G8BF_RING;
    for (uint32_t i = 0; i < added; ++i) f->press_t[f->press_n++ % G8BF_RING] = t;
    f->presses = presses;
    if (offers != f->offers || submitted != f->submitted) {f->offers = offers; f->submitted = submitted; f->progress_t = t; return 0;}
    if (f->fired || t - f->progress_t < G8BF_FROZEN_S) return 0;
    unsigned n = 0;
    const unsigned kept = f->press_n < G8BF_RING ? f->press_n : G8BF_RING;
    for (unsigned i = 0; i < kept; ++i) if (f->press_t[i] > f->progress_t) ++n;
    if (n < G8BF_PRESSES) return 0;
    f->fired = 1;
    *idle_s = t - f->progress_t; *pressed = n;
    return 1;
}
static inline int g8bf_step(struct G8bFreeze *f, unsigned t, uint64_t offers, uint32_t submitted, uint32_t presses, unsigned *idle_s, unsigned *pressed) {
    return g8bf_step_arm(f, offers > 0, t, offers, submitted, presses, idle_s, pressed);
}
// f0-816 (PLAN-min-boots.md): offers counts refused frames too, so the rule above armed before iOS had ever put a frame on the screen and fired
// in the start-up (g8d2 51 s, gr1b 52 s: 5-6 frames, none finished). Both rules run on the same readings; only the arming differs: the new one
// waits for the first finished frame. The switch says which one counts.
struct G8bFreezePair {struct G8bFreeze old_rule, new_rule; unsigned old_at, new_at;};   // *_at: the second each one fired, 0 never
// Returns 1 when the counting rule fires now, 2 when only the other one does (a log row, no verdict).
static inline int g8bf_pair(struct G8bFreezePair *p, int use_new, unsigned t, uint64_t finished, uint64_t offers, uint32_t submitted, uint32_t presses,
                            unsigned *idle_s, unsigned *pressed) {
    unsigned i[2] = {0, 0}, n[2] = {0, 0};
    const int o = g8bf_step(&p->old_rule, t, offers, submitted, presses, &i[0], &n[0]);
    const int w = g8bf_step_arm(&p->new_rule, finished > 0, t, offers, submitted, presses, &i[1], &n[1]);
    if (o) p->old_at = t;
    if (w) p->new_at = t;
    if (!o && !w) return 0;
    const int counts = use_new ? w : o, k = use_new ? (w ? 1 : 0) : (o ? 0 : 1);
    *idle_s = i[k]; *pressed = n[k];
    return counts ? 1 : 2;
}
static inline void g8bf_pair_rest(struct G8bFreezePair *p) {   // the display is off: both start over (what fired stays known)
    memset(&p->old_rule, 0, sizeof p->old_rule); memset(&p->new_rule, 0, sizeof p->new_rule);
}
struct G8bText {char seen[64], shown[64];};
// current: the line as read this second (any length, cut at 63). Returns 1 when it should be printed now (then it is the shown line).
static inline int g8bt_step(struct G8bText *x, const volatile char *current) {
    char now[64];
    unsigned i = 0;
    for (; i < 63 && current[i]; ++i) now[i] = current[i];
    now[i] = 0;
    const int stable = !strcmp(now, x->seen);
    memcpy(x->seen, now, sizeof now);
    if (!stable || !now[0] || !strcmp(now, x->shown)) return 0;
    memcpy(x->shown, now, sizeof now);
    return 1;
}
// G8b-3 (PLAN-gpu-G8.md §13.11): an SMMU context fault status worth a "g8b far" row has a fault bit: TF, AFF, PF, EF, TLBMCF, TLBLKF, ASF,
// UUT (bits 1-8), SS (30) or MULTI (31). The G8b-2 boot printed 33 rows of FSR 0x400 (bit 10, none of them; the same FAR all boot, no fault
// counted by the driver): that latched value is no fault and is counted with the fault-free snapshots.
#define G8B_FSR_FAULT_BITS 0xc00001feu
static inline int g8b_far_fault(uint32_t fsr) {return (fsr & G8B_FSR_FAULT_BITS) != 0u;}
// G8b-3 (-810): a printed text line that reports a lost device (the bridge's "DeviceLost", Turnip's "DEVICE_LOST").
static inline int g8b_has(const char *s, const char *needle) {
    for (; *s; ++s) {
        unsigned i = 0;
        while (needle[i] && s[i] == needle[i]) ++i;
        if (!needle[i]) return 1;
    }
    return 0;
}
static inline int g8b_text_lost(const char *line) {return g8b_has(line, "DeviceLost") || g8b_has(line, "DEVICE_LOST");}
// G8b-5 (PLAN-gpu-G8.md §13.17): a process that called the GPU driver and then went G8BS_SILENT_MS without a call while the screen was
// pressed gets one thread dump (per silence; G8BS_DUMPS per boot). calls/last_ms: the process's total driver calls and its latest call's
// time (all its connections); presses: the touch driver's count. G8b-4: backboardd made no submit for 21 s while pressed, the GPU idle.
#define G8BS_SILENT_MS 5000u
#define G8BS_DUMPS 3u
struct G8bSilent {
    uint32_t calls, last_ms, presses_at;  // as last seen moving
    uint8_t seen, dumped;                // calls moved at least once; this silence was dumped
    uint32_t dumps;
};
static inline int g8bs_step(struct G8bSilent *s, uint32_t calls, uint32_t last_ms, uint32_t now_ms, uint32_t presses) {
    if (calls != s->calls) {s->calls = calls; s->last_ms = last_ms; s->presses_at = presses; s->seen = 1; s->dumped = 0; return 0;}
    if (!s->seen || s->dumped || s->dumps >= G8BS_DUMPS) return 0;
    if (now_ms - s->last_ms < G8BS_SILENT_MS || presses == s->presses_at) return 0;
    s->dumped = 1; ++s->dumps;
    return 1;
}
#endif
