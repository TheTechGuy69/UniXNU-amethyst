// SPDX-License-Identifier: BSD-2-Clause-Patent
// g9a-nm-fix-1 (PLAN-gpu-G9.md 21, amethyst-webkit-lc bit 41): the board's half of NativeAdrenoLongWait.h. g7fIdle ends every wait after 50 ms (meant for the
// probe's own start-up waits, which keep it); a caller's fence wait now lasts as long as it asked. The first 50 ms pause as before (20 us, awake), after that
// 1 ms asleep. Without the bit the driver's hook stays empty and its old loop runs.
// Needs from the probe: gG7fClosed, g5dGate, amethyst_gpu_g7f. check-long-wait.py runs this file with real threads.
#ifndef AMETHYST_GPU_LONG_WAIT_H
#define AMETHYST_GPU_LONG_WAIT_H
#include "AmethystSwitches.h"
#include "NativeAdrenoLongWait.h"
#define ALW_AWAKE_US 50000u
#define ALW_VERDICT_S 300u
extern "C" {
extern const NativeAdrenoWaitBoard *volatile native_adreno_long_wait __attribute__((weak));
extern NativeAdrenoWaitStats native_adreno_wait_stats __attribute__((weak));
int current_thread_aborted(void);         // XNU bsd_kern.c: true once the thread is being ended for good (a plain signal is not enough)
int get_system_inshutdown(void);          // XNU kern_shutdown.c: 1 from the first step of a shutdown or restart
}
static bool gAlwOn;
static uint32_t alw_pause(uint64_t waited_us) {
    if (waited_us < ALW_AWAKE_US) IODelay(20);
    else IOSleep(1);
    if (gG7fClosed) return NAW_STOPPED;
    if (current_thread_aborted()) return NAW_KILLED;
    if (get_system_inshutdown()) return NAW_SHUTDOWN;
    return NAW_GO_ON;
}
static uint32_t alw_awake() {   // under the driver's lock: never while a reset runs
    if (gG7fClosed) return NAW_STOPPED;
    if (g5dGate(nullptr)) {if (!amethyst_gpu_g7f.stop) amethyst_gpu_g7f.stop = AG7F_GX; return NAW_STOPPED;}
    return NAW_GO_ON;
}
static const NativeAdrenoWaitBoard gAlwBoard = {alw_pause, alw_awake};
static inline void alw_setup() {
    uint64_t wide = 0;
    const bool want = PE_parse_boot_argn("amethyst-webkit-lc", &wide, sizeof wide) && (wide & AMS_LONGWAIT), have = &native_adreno_long_wait && &native_adreno_wait_stats;
    gAlwOn = want && have;
    if (have) native_adreno_long_wait = gAlwOn ? &gAlwBoard : nullptr;
    IOLog("AMETHYST GPU-GR: [nmw] switch: a GPU wait lasts as long as it was asked for %d%s\n", gAlwOn, want && !have ? " (WANTED, BUT NOT IN THIS DRIVER)" : "");
}
static inline int alw_verdict(const NativeAdrenoWaitStats &s) {return s.wrong ? -892 : s.waits ? 1 : 0;}
// Once a second: a row a minute when something was waited for, one at the verdict, and one at once when a wait ended wrongly (the first 8).
static inline void alw_second(unsigned t) {
    static uint64_t rows, last, wrong;
    if (!gAlwOn) return;
    const NativeAdrenoWaitStats s = native_adreno_wait_stats;
    const bool bad = s.wrong != wrong && rows < 8;
    if (!bad && t != ALW_VERDICT_S && (t % 60u || s.waits == last)) return;
    if (bad) ++rows;
    last = s.waits; wrong = s.wrong;
    const unsigned long long *e = reinterpret_cast<const unsigned long long *>(s.ended);
    static_assert(sizeof(unsigned long long) == sizeof(uint64_t), "the row's numbers");
    IOLog("AMETHYST GPU-GR: [nmw] t=%u s waits %llu, longest %llu.%03llu ms, over 50 ms %llu, over 100 ms %llu, over 500 ms %llu; done %llu, time up %llu, GPU reset %llu, closed %llu, "
          "GPU stopped %llu, process ended %llu, shutdown %llu, clock %llu, error %llu; lock busy %llu; wrong %llu, %s %d\n", t, (unsigned long long)s.waits,
          (unsigned long long)(s.longest_us / 1000u), (unsigned long long)(s.longest_us % 1000u), (unsigned long long)s.over50, (unsigned long long)s.over100, (unsigned long long)s.over500,
          e[NAW_DONE], e[NAW_TIME], e[NAW_RESET], e[NAW_CLOSED], e[NAW_STOPPED], e[NAW_KILLED], e[NAW_SHUTDOWN], e[NAW_CLOCK], e[NAW_ERROR], (unsigned long long)s.busy,
          (unsigned long long)s.wrong, t == ALW_VERDICT_S ? "verdict" : "code", alw_verdict(s));
}
#endif
