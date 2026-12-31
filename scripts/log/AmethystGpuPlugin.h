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
extern volatile uint64_t native_gop_gpu_last_done __attribute__((weak));   // the number of the newest frame whose GPU copy finished without an error, late ones too
extern volatile uint64_t native_gop_gpu_offers __attribute__((weak));       // frames handed to the plugin's display thread
extern volatile uint64_t native_gop_wait_stats[7] __attribute__((weak));    // [0] how often that thread asked for one
extern volatile uint32_t native_legacy_cpu_shown __attribute__((weak));     // frames the CPU copied to the screen
uint64_t amethyst_g8_offers(void) __attribute__((weak));                    // frames iOS brought to the display
bool native_adreno_fences(uint32_t *submitted, uint32_t *retired) __attribute__((weak));
void native_adreno_health(uint32_t out[8]);
void proc_signal(int pid, int signum);
void proc_name(int pid, char *buf, int size) __attribute__((weak));   // as the probe's exit watch declares it
}
static bool gAgnOn;
static NativeAdrenoPluginChoice gAgnSeen;   // the state of the last second
static inline const char *agn_why(int code) {
    return code == NPC_NO_FRAME ? "no frame in 90 s" : code == NPC_EXITS ? "two exits in 120 s" : code == NPC_GPU ? "a GPU fault or 3 hangs" : code == NPC_NO_OPEN ? "it never opened the GPU" : "none";
}
// How far the display server got since it opened the GPU (owner 2026-12-31: a -886 must say where it stopped). Counts since the second before that
// connection, and the second each of them last moved.
struct AgnCounts {uint32_t sent, finished, cpu; uint64_t asked, given, waits, shown;};
struct AgnSteps {AgnCounts last, base; unsigned open_t, sent_t, finished_t, asked_t; int pid; bool first;};
static AgnSteps gAgnSteps;
static inline AgnCounts agn_counts(const AgnCounts &before) {
    AgnCounts c = before;   // a busy driver lock: the numbers of the second before
    uint32_t sent = 0, finished = 0;
    if (native_adreno_fences && native_adreno_fences(&sent, &finished)) {c.sent = sent; c.finished = finished;}
    c.cpu = &native_legacy_cpu_shown ? native_legacy_cpu_shown : 0;
    c.asked = amethyst_g8_offers ? amethyst_g8_offers() : 0;
    c.given = &native_gop_gpu_offers ? native_gop_gpu_offers : 0;
    c.waits = &native_gop_wait_stats ? native_gop_wait_stats[0] : 0;
    c.shown = native_gop_gpu_last_done;
    return c;
}
static inline const char *agn_step(const AgnSteps &s) {
    const AgnCounts &n = s.last, &b = s.base;
    return n.shown > b.shown ? "NativeMetal showed frames" : n.sent == b.sent ? "GPU opened, no job sent" : n.finished == b.finished ? "jobs sent, none finished"
         : n.asked == b.asked ? "jobs finished, no present asked for" : n.waits == b.waits ? "presents asked for, NativeMetal's display thread never came for one"
         : n.given == b.given ? "presents asked for, all before its display thread was there" : "presents given to NativeMetal, none finished without an error";
}
static inline void agn_steps(unsigned t, const NativeAdrenoPluginProcess &d) {
    AgnSteps &s = gAgnSteps;
    const AgnCounts before = s.last;
    s.last = agn_counts(before);
    if (d.native && d.opened && d.pid != s.pid) {s.pid = d.pid; s.base = before; s.open_t = s.sent_t = s.finished_t = s.asked_t = t; s.first = false;}
    if (!s.pid) return;
    if (s.last.sent != before.sent) s.sent_t = t;
    if (s.last.finished != before.finished) s.finished_t = t;
    if (s.last.asked != before.asked) s.asked_t = t;
    if (d.native && d.pid == s.pid && !s.first && s.last.shown > s.base.shown) {
        s.first = true;
        IOLog("AMETHYST GPU-GR: [g9a] t=%u s NativeMetal's FIRST FRAME is finished, %u s after the GPU was opened\n", t, t - s.open_t);
    }
}
static inline void agn_steps_row(unsigned t, int why) {
    const AgnSteps &s = gAgnSteps;
    const AgnCounts &n = s.last, &b = s.base;
    if (!s.pid) {IOLog("AMETHYST GPU-GR: [g9a] t=%u s %d, last step: the GPU was never opened\n", t, why); return;}
    IOLog("AMETHYST GPU-GR: [g9a] t=%u s %d, last step: %s; %u s since the GPU was opened: jobs sent %u (last at +%u s), finished %u (+%u s); presents asked for %llu (+%u s), given to NativeMetal %llu; "
          "shown by the GPU: %s, by the CPU %u; its display thread asked %llu times\n", t, why, agn_step(s), t - s.open_t, n.sent - b.sent, s.sent_t - s.open_t, n.finished - b.finished, s.finished_t - s.open_t,
          static_cast<unsigned long long>(n.asked - b.asked), s.asked_t - s.open_t, static_cast<unsigned long long>(n.given - b.given), n.shown > b.shown ? "yes" : "none", n.cpu - b.cpu,
          static_cast<unsigned long long>(n.waits - b.waits));
}
static inline void agn_setup() {
    uint64_t wide = 0;
    const bool want = PE_parse_boot_argn("amethyst-webkit-lc", &wide, sizeof wide) && (wide & AMS_NATIVE);
    gAgnOn = want && &native_gop_gpu_last_done && native_adreno_plugin_setup && native_adreno_plugin_tick && native_adreno_plugin_setup(AGN_BUNDLE, AGN_CLASS, &native_gop_gpu_last_done);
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
    agn_steps(t, now.p[0]);
    bool changed = now.trip != last.trip;
    for (unsigned i = 0; i < NPC_LISTED; ++i) changed |= now.p[i].pid != last.p[i].pid || now.p[i].opened != last.p[i].opened;
    if (changed || !(t % 60u))
        IOLog("AMETHYST GPU-GR: [g9a] t=%u s %s: backboardd %d %s, starts %u, GPU %d; SpringBoard %d %s, starts %u, GPU %d; others refused %llu\n", t, why ? "TURNIP AGAIN" : "NativeMetal",
              now.p[0].pid, now.p[0].native ? "NativeMetal" : "Turnip", now.p[0].starts, now.p[0].opened, now.p[1].pid, now.p[1].native ? "NativeMetal" : "Turnip", now.p[1].starts, now.p[1].opened,
              static_cast<unsigned long long>(now.refused));
    if (why && !last.trip) agn_steps_row(t, why);
    if (why && !last.trip) IOLog("AMETHYST GPU-GR: [g9a] t=%u s back to Turnip for this boot: %s (code %d); newest frame %llu, faults %llu, hang reports %u of %u stuck jobs\n", t, agn_why(why), why,
                                 static_cast<unsigned long long>(native_gop_gpu_last_done), static_cast<unsigned long long>(faults), h[6], now.stuck);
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
    ags_driver(out, d.native, d.opened && !ended && native_gop_gpu_last_done > d.frames, gAgnSeen.trip);
    return true;
}
#endif
