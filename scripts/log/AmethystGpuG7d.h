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
#define AG7D_HOLD_S 600u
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
    unsigned ran, first_ok, seconds, bad_run, stop, rows;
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
    case AG7D_DONE: return s->seconds >= AG7D_HOLD_S ? 1 : -170;
    case AG7D_NO_TEMP: return -171;
    case AG7D_HOT: return -172;
    case AG7D_BAD_TEMP: return -173;
    case AG7D_FAULT: return -174;
    default: return -175;
    }
}
#endif
