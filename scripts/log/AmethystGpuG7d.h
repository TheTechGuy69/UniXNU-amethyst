// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G7d-1 (PLAN-gpu-G7d.md section 6): only with amethyst-gpu-guards=0 and sheng-gpu-power=22. After G6c's clean frame the GPU is held on
// for up to AG7D_HOLD_S seconds instead of being released, at 264 MHz, with reads only (no device store, no SMC) and a temperature stop.
// Temperature: TSENS block 1 (tsens1@c229000 in the phone's own device tree; mainline milos.dtsi), sensors 4 and 5 = gpuss-0/1 in mainline's
// numbering. TM_Sn_STATUS = TM + 0xa0 + 4n: bits 0..11 signed deci-degC, bit 21 VALID (Linux drivers/thermal/qcom/tsens-v2.c, tsens.c).
// The TM window is mapped read-only and uncached; nothing in it is ever written. Pure C; host-tested by check-gpu-chain.cpp. (Prefix ag7d.)
#ifndef AMETHYST_GPU_G7D_H
#define AMETHYST_GPU_G7D_H
#include <stdint.h>

#define AG7D_TSENS_PHYS 0x0c229000ull
#define AG7D_TSENS_BYTES 0x1000u
#define AG7D_SN_STATUS(n) (0xa0u + 4u * (n))
#define AG7D_SENSORS 2u
static const uint32_t ag7d_sensor[AG7D_SENSORS] = {4u, 5u};
#define AG7D_VALID (1u << 21)
#define AG7D_STOP_DECI 700            // 70.0 C (owner, 2026-11-28); Linux's first trip is 85 C
#define AG7D_MIN_DECI 0               // a plausible reading is 0.0 .. 125.0 C
#define AG7D_MAX_DECI 1250
#define AG7D_BAD_LIMIT 3u             // consecutive seconds without a plausible reading on either sensor
#define AG7D_HOLD_S 600u               // the default; amethyst-gpu-hold=<seconds> (AG7D_HOLD_MIN..AG7D_HOLD_MAX) changes it
#define AG7D_HOLD_MIN 30u
#define AG7D_HOLD_MAX 1800u
static inline unsigned ag7d_hold_seconds(int present, unsigned value) {return present && value >= AG7D_HOLD_MIN && value <= AG7D_HOLD_MAX ? value : AG7D_HOLD_S;}
#define AG7D_LOG_EVERY 30u
#define AG7D_SCREEN_EVERY 5u

// 1 and *deci = the reading when the VALID bit is set and the value is plausible; 0 otherwise.
static inline int ag7d_decode(uint32_t status, int *deci) {
    int32_t t = (int32_t)(status & 0xfffu);
    if (t & 0x800) t -= 0x1000;
    *deci = t;
    return (status & AG7D_VALID) && t >= AG7D_MIN_DECI && t <= AG7D_MAX_DECI;
}

enum {AG7D_RUNNING, AG7D_DONE, AG7D_HOT, AG7D_BAD_TEMP, AG7D_FAULT, AG7D_GX_LOST, AG7D_IO, AG7D_NO_TEMP};
static const char *const ag7d_stop_text[] = {"running", "time", "temperature", "no reading", "fault", "gx lost", "io", "no temperature at start"};
struct ag7d_state {
    unsigned ran, first_ok, seconds, bad_run, stop, rows, hold;   // hold: the seconds this boot holds (ag7d_hold_seconds)
    int first[AG7D_SENSORS], last[AG7D_SENSORS], max[AG7D_SENSORS];
    uint32_t raw[AG7D_SENSORS], fsr, gfsr, gfsr_before, rbbm, gx;
};
// One reading of both sensors: updates the state, returns the stop it causes (AG7D_RUNNING if none). The hottest valid sensor decides.
static inline unsigned ag7d_note_temps(struct ag7d_state *s, const uint32_t raw[AG7D_SENSORS]) {
    int any = 0;
    for (unsigned i = 0; i < AG7D_SENSORS; ++i) {
        int d = 0;
        s->raw[i] = raw[i];
        if (!ag7d_decode(raw[i], &d)) continue;
        any = 1;
        s->last[i] = d;
        if (d > s->max[i]) s->max[i] = d;
        if (d >= AG7D_STOP_DECI) return AG7D_HOT;
    }
    if (any) {s->bad_run = 0; return AG7D_RUNNING;}
    return ++s->bad_run >= AG7D_BAD_LIMIT ? AG7D_BAD_TEMP : AG7D_RUNNING;
}
// 1 the whole hold ran; -170 not run; -171 no temperature at the start (no hold); -172 too hot; -173 no reading; -174 fault; -175 GX lost or io.
static inline int ag7d_verdict(const struct ag7d_state *s) {
    if (!s->ran) return -170;
    switch (s->stop) {
    case AG7D_DONE: return s->hold && s->seconds >= s->hold ? 1 : -170;
    case AG7D_NO_TEMP: return -171;
    case AG7D_HOT: return -172;
    case AG7D_BAD_TEMP: return -173;
    case AG7D_FAULT: return -174;
    default: return -175;
    }
}

// ---- G7d-2 (PLAN-gpu-G7d.md section 8): upstream's in-kernel client test (two rounds + a burst of 32) on the kernel VM, without publish. ----
// The fence on NativeAdreno's writes (owner decision 1): register OFFSETS only, values not checked. GPU window: the CP write pointer.
// GPU SMMU (context bank 0 at +0x20000): TLBIASID (32-bit), TLBIVAL (64-bit), TLBSYNC (32-bit). The bus halt (GPU 0xf114), TLBIALL, TTBR0,
// S2CR/SMR and anything else are refused, logged, and stop the test. The timer reads CP_ALWAYS_ON_COUNTER (index 0x8e7, 0x8e8) and nothing else.
// Stalls (decision 2): the driver gets a clock whose now_us is always 0, so its stall handling (TLBIALL + write pointer at 50 ms, the bus
// halt at 200 ms) never runs (NativeAdrenoSubmit::noteStall needs now != 0); every wait is bounded by the idle callback's poll count instead.
#define AG7E_CB 0x20000u
#define AG7E_WPTR 0x0201cu
#define AG7E_POLLS 2500u                 // x 20 us = 50 ms, the stall stop
#define AG7E_TIMER_LO 0x8e7u
#define AG7E_TIMER_HI 0x8e8u
enum {AG7E_GPU, AG7E_SMMU};
struct ag7e_guard {
    unsigned enabled, refused, wptr, tlbiasid, tlbival, tlbsync, first_window, first_bytes;
    uint32_t first_offset;
    uint64_t first_value;
};
static inline int ag7e_offset_allowed(unsigned window, unsigned bytes, uint64_t offset) {
    if (window == AG7E_GPU) return bytes == 4 && offset == AG7E_WPTR;
    if (window == AG7E_SMMU) return (bytes == 8 && offset == AG7E_CB + 0x620u) || (bytes == 4 && (offset == AG7E_CB + 0x610u || offset == AG7E_CB + 0x7f0u));
    return 0;
}
// 1 = the store may reach the bus (and is counted); 0 = refused, the first refusal recorded.
static inline int ag7e_allow(struct ag7e_guard *g, unsigned window, unsigned bytes, uint64_t offset, uint64_t value) {
    if (!g->enabled || g->refused || !ag7e_offset_allowed(window, bytes, offset)) {
        if (!g->refused++) {g->first_window = window; g->first_bytes = bytes; g->first_offset = (uint32_t)offset; g->first_value = value;}
        return 0;
    }
    if (window == AG7E_GPU) ++g->wptr;
    else if (offset == AG7E_CB + 0x620u) ++g->tlbival;
    else if (offset == AG7E_CB + 0x610u) ++g->tlbiasid;
    else ++g->tlbsync;
    return 1;
}
static inline int ag7e_timer_allowed(uint32_t reg) {return reg == AG7E_TIMER_LO || reg == AG7E_TIMER_HI;}
enum {AG7E_RUNNING, AG7E_OK, AG7E_SETUP, AG7E_REFUSED, AG7E_TIMEOUT, AG7E_WORDS, AG7E_GX};
static const char *const ag7e_stop_text[] = {"running", "ok", "setup", "refused", "stall (50 ms)", "wrong words", "gx or fault"};
struct ag7e_result {
    unsigned ran, stop, steps, failed_step, submit_attach, timer_attach, info_ok;
    uint32_t failed_status;
    int matched[2], burst;
    uint64_t fence[3], ticks[2];
    uint32_t words[2][4], burst_words[2];
};
// 1 PASS; -180 not run; -181 setup (attach, open, alloc, map, CPU map); -182 a write refused; -183 a job stuck 50 ms (no stall handling ran);
// -184 wrong words; -185 GX or a fault during the test.
static inline int ag7e_verdict(const struct ag7e_guard *g, const struct ag7e_result *r) {
    if (!r->ran) return -180;
    if (g->refused || r->stop == AG7E_REFUSED) return -182;
    switch (r->stop) {
    case AG7E_OK: return r->matched[0] == 4 && r->matched[1] == 4 && r->burst == 32 && r->info_ok ? 1 : -184;
    case AG7E_SETUP: return -181;
    case AG7E_TIMEOUT: return -183;
    case AG7E_WORDS: return -184;
    case AG7E_GX: return -185;
    default: return -180;
    }
}

// ---- G7d-3 (PLAN-gpu-G7d.md section 16): NativeAdreno published, then the same rounds through the published service (upstream mode 17
// steps 3-5: newUserClient(kernel_task), externalMethod, clientMemoryForType). Only after G7d-2's direct test passed; the offset fence and the
// zero clock stay; after the hold the GPU is powered down and the service is left registered but unusable (every later store and ring read
// is refused). Publication finds no board GPU context object (our chain owns its context), so table switching stays off: no user process can
// get an address space, and no TTBR0 write can come from it.
enum {AG7F_RUNNING, AG7F_OK, AG7F_PUBLISH, AG7F_SETUP, AG7F_REFUSED, AG7F_TIMEOUT, AG7F_WORDS, AG7F_GX};
static const char *const ag7f_stop_text[] = {"running", "ok", "publish failed", "setup", "refused", "stall (50 ms)", "wrong words", "gx or fault"};
struct ag7f_result {
    unsigned ran, stop, publish_status, service, opened, closed, steps, failed_step, switching;
    uint32_t failed_status;
    int matched[2], burst;
    uint64_t fence[3];
};
// 1 PASS; -190 not run; -191 publish failed; -192 a service step failed; -193 a store refused; -194 a job stuck 50 ms; -195 wrong words;
// -196 GX or a fault during the rounds.
static inline int ag7f_verdict(const struct ag7f_result *r) {
    if (!r->ran) return -190;
    switch (r->stop) {
    case AG7F_OK: return r->matched[0] == 4 && r->matched[1] == 4 && r->burst == 32 && r->opened == 3 && r->closed == 3 ? 1 : -195;
    case AG7F_PUBLISH: return -191;
    case AG7F_SETUP: return -192;
    case AG7F_REFUSED: return -193;
    case AG7F_TIMEOUT: return -194;
    case AG7F_WORDS: return -195;
    case AG7F_GX: return -196;
    default: return -190;
    }
}
// The published service keeps the probe's clock (owner decision 2: now_us always 0) for every later wait, so G7d-2's poll counter (reset per
// call by g7eClock) cannot bound it. Its idle callback bounds each wait by itself: a poll more than AG7F_GAP_NS after the previous one starts
// a new wait; a wait stops after AG7E_POLLS polls or AG7F_WAIT_NS, whichever comes first.
#define AG7F_GAP_NS 5000000ull     // 5 ms without a poll: the next poll belongs to a new wait (polls inside a wait are ~20 us apart)
#define AG7F_WAIT_NS 50000000ull   // 50 ms, as G7d-2's stall stop
struct ag7f_idle {uint64_t last_ns, start_ns; unsigned polls, waits, stops;};
static inline int ag7f_idle_poll(struct ag7f_idle *s, uint64_t now_ns) {
    if (!s->waits || now_ns - s->last_ns > AG7F_GAP_NS) {s->polls = 0; s->start_ns = now_ns; ++s->waits;}
    s->last_ns = now_ns;
    if (++s->polls > AG7E_POLLS || now_ns - s->start_ns >= AG7F_WAIT_NS) {++s->stops; return 1;}
    return 0;
}
#endif
