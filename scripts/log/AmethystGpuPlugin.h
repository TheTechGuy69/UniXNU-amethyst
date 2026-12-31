// SPDX-License-Identifier: BSD-2-Clause-Patent
// g9a (PLAN-gpu-G9.md 12.6, amethyst-webkit-lc bit 38): the board's side of the plugin choice (NativeAdrenoPluginChoice.h): switch, rows, and the
// end of the processes that still run NativeMetal after the way back. Without the bit agn_setup only prints a row: today's answers stay.
#ifndef AMETHYST_GPU_PLUGIN_H
#define AMETHYST_GPU_PLUGIN_H
#include "AmethystStageScreen.h"
#include "AmethystSwitches.h"
#include "NativeAdrenoPluginChoice.h"
#define AGN_BUNDLE "NativeMetal"          // its own bundle beside Turnip's NativeAdrenoMetal.bundle (PLAN-gpu-G9.md section 13)
#define AGN_CLASS "NativeMetalDevice"
extern "C" {
bool native_adreno_plugin_setup(const char *bundle, const char *device_class, const volatile uint64_t *frames) __attribute__((weak));
int native_adreno_plugin_tick(uint64_t faults, uint64_t hangs, NativeAdrenoPluginChoice *seen, int pid[2], const char *name[2], unsigned *victims) __attribute__((weak));
extern volatile uint64_t native_gop_gpu_completions __attribute__((weak_import));
void native_adreno_health(uint32_t out[8]);
void proc_signal(int pid, int signum);
void proc_name(int pid, char *buf, int size) __attribute__((weak));   // as the probe's exit watch declares it
}
static bool gAgnOn;
static NativeAdrenoPluginChoice gAgnSeen;   // the state of the last second
static inline const char *agn_why(int code) {
    return code == NPC_NO_FRAME ? "no frame in 30 s" : code == NPC_EXITS ? "two exits in 120 s" : code == NPC_GPU ? "a GPU fault or 3 hangs" : code == NPC_NO_OPEN ? "it never opened the GPU" : "none";
}
static inline void agn_setup() {
    uint64_t wide = 0;
    const bool want = PE_parse_boot_argn("amethyst-webkit-lc", &wide, sizeof wide) && (wide & AMS_NATIVE);
    gAgnOn = want && &native_gop_gpu_completions && native_adreno_plugin_setup && native_adreno_plugin_tick && native_adreno_plugin_setup(AGN_BUNDLE, AGN_CLASS, &native_gop_gpu_completions);
    IOLog("AMETHYST GPU-GR: [g9a] switch: NativeMetal for backboardd and SpringBoard %d%s\n", gAgnOn, want && !gAgnOn ? " (WANTED, BUT NOT IN THIS IMAGE: Turnip)" : "");
}
// Once a second. A row at every change, one a minute, the verdict at 600 s. faults: memory faults the board saw. The hang count is the driver's own.
static inline void agn_second(unsigned t, uint64_t faults) {
    NativeAdrenoPluginChoice &last = gAgnSeen;
    static bool said;
    if (!gAgnOn) return;
    uint32_t h[8] = {};
    native_adreno_health(h);
    NativeAdrenoPluginChoice now;
    int pid[NPC_LISTED] = {};
    const char *name[NPC_LISTED] = {};
    unsigned victims = 0;
    const int why = native_adreno_plugin_tick(faults, h[6], &now, pid, name, &victims);
    bool changed = now.trip != last.trip;
    for (unsigned i = 0; i < NPC_LISTED; ++i) changed |= now.p[i].pid != last.p[i].pid || now.p[i].opened != last.p[i].opened;
    if (changed || !(t % 60u))
        IOLog("AMETHYST GPU-GR: [g9a] t=%u s %s: backboardd %d %s, starts %u, GPU %d; SpringBoard %d %s, starts %u, GPU %d; others refused %llu\n", t, why ? "TURNIP AGAIN" : "NativeMetal",
              now.p[0].pid, now.p[0].native ? "NativeMetal" : "Turnip", now.p[0].starts, now.p[0].opened, now.p[1].pid, now.p[1].native ? "NativeMetal" : "Turnip", now.p[1].starts, now.p[1].opened,
              static_cast<unsigned long long>(now.refused));
    if (why && !last.trip) IOLog("AMETHYST GPU-GR: [g9a] t=%u s back to Turnip for this boot: %s (code %d); frames %llu, faults %llu, hangs %u\n", t, agn_why(why), why,
                                 static_cast<unsigned long long>(native_gop_gpu_completions), static_cast<unsigned long long>(faults), h[6]);
    for (unsigned i = 0; i < victims; ++i) {   // the id could belong to another process by now
        char is[20] = {};
        if (proc_name) proc_name(pid[i], is, sizeof is);   // without a name nobody is ended
        const bool same = !strcmp(is, name[i]);
        IOLog("AMETHYST GPU-GR: [g9a] t=%u s %s (%d) %s\n", t, name[i], pid[i], same ? "is ended so that it starts again with Turnip" : "is gone already");
        if (same) proc_signal(pid[i], 9);
    }
    if (t >= 600 && !said) {said = true; IOLog("AMETHYST GPU-GR: [g9a] t=%u s verdict %d: %s\n", t, why ? why : 1, why ? agn_why(why) : "NativeMetal the whole time");}
    last = now;
}
// The driver on the screen's line 2 (ags_driver), false = the choice is off. A process the board has just ended still stands in the list, not native any
// more: it was started before the way back, so it is not Turnip's.
static inline bool agn_screen(char out[8]) {
    if (!gAgnOn) return false;
    const NativeAdrenoPluginProcess &d = gAgnSeen.p[0];
    const bool ended = !d.native && d.asked_ms < gAgnSeen.trip_ms;
    ags_driver(out, d.native, d.opened && !ended && native_gop_gpu_completions > d.frames, gAgnSeen.trip);
    return true;
}
#endif
