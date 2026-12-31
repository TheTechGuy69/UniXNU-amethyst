// SPDX-License-Identifier: BSD-2-Clause-Patent
// g9a (PLAN-gpu-G9.md 15, amethyst-webkit-lc bit 40): the shaders NativeMetal had to compile on the phone, as log rows; the ring is the driver's
// (NativeAdrenoShaderLog.h). Without the bit the driver refuses the call and the plugin stops telling. At most ASL_MOST shaders a second are printed;
// what waits longer than the ring holds is counted as lost. Nothing here can stop the drawing: it only reads.
#ifndef AMETHYST_GPU_SHADER_LOG_H
#define AMETHYST_GPU_SHADER_LOG_H
#include "AmethystSwitches.h"
#include "NativeAdrenoShaderLog.h"
#define ASL_MOST 24u
extern "C" {
void native_adreno_shader_log_setup(void) __attribute__((weak));
unsigned native_adreno_shader_log_read(NativeAdrenoShaderRow *out, unsigned most, NativeAdrenoShaderTotals *totals) __attribute__((weak));
}
static bool gAslOn;
static inline void asl_setup() {
    uint64_t wide = 0;
    const bool want = PE_parse_boot_argn("amethyst-webkit-lc", &wide, sizeof wide) && (wide & AMS_SHADERS);
    gAslOn = want && native_adreno_shader_log_setup && native_adreno_shader_log_read;
    if (gAslOn) native_adreno_shader_log_setup();
    IOLog("AMETHYST GPU-GR: [g9s] switch: shaders compiled on the phone are logged %d%s\n", gAslOn, want && !gAslOn ? " (WANTED, BUT NOT IN THIS DRIVER)" : "");
}
// Once a second, one thread. A row: up to six shaders of one process, each number, time, size, and !status when it did not compile.
static inline void asl_second(unsigned t) {
    static NativeAdrenoShaderRow r[ASL_MOST];
    static NativeAdrenoShaderTotals last;
    if (!gAslOn) return;
    NativeAdrenoShaderTotals now = {};
    const unsigned n = native_adreno_shader_log_read(r, ASL_MOST, &now);
    for (unsigned i = 0; i < n;) {
        char line[256];
        size_t at = 0;
        const unsigned first = i;
        do {
            const int w = r[i].status ? snprintf(line + at, sizeof line - at, " %08x %uus %uB !%u", r[i].hash, r[i].us, r[i].bytes, r[i].status)
                                      : snprintf(line + at, sizeof line - at, " %08x %uus %uB", r[i].hash, r[i].us, r[i].bytes);
            if (w > 0) at += static_cast<size_t>(w);
            ++i;
        } while (i < n && i < first + 6 && at < sizeof line - 48 && !strncmp(r[i].name, r[first].name, sizeof r[i].name));
        IOLog("AMETHYST GPU-GR: [g9s] t=%u s %.15s:%s\n", t, r[first].name, line);
    }
    if (!(t % 60u) && (now.misses != last.misses || now.hits != last.hits || now.lost != last.lost || t == 600)) {
        IOLog("AMETHYST GPU-GR: [g9s] t=%u s last minute: compiled %llu in %llu ms, from a cache %llu, rows lost %llu; since the start: %llu in %llu ms, %llu, %llu\n", t,
              static_cast<unsigned long long>(now.misses - last.misses), static_cast<unsigned long long>((now.us - last.us) / 1000u),
              static_cast<unsigned long long>(now.hits - last.hits), static_cast<unsigned long long>(now.lost - last.lost), static_cast<unsigned long long>(now.misses),
              static_cast<unsigned long long>(now.us / 1000u), static_cast<unsigned long long>(now.hits), static_cast<unsigned long long>(now.lost));
        last = now;
    }
}
#endif
