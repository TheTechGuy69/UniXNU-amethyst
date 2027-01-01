// SPDX-License-Identifier: BSD-2-Clause-Patent
// g9a (PLAN-gpu-G9.md 15, amethyst-webkit-lc bit 40): the shaders NativeMetal had to compile on the phone, as log rows; the ring is the driver's
// (NativeAdrenoShaderLog.h). Without the bit the driver refuses the call and the plugin stops telling. At most ASL_MOST shaders a second are printed;
// what waits longer than the ring holds is counted as lost. Nothing here can stop the drawing: it only reads.
// g9a-color: a pipeline or a texture that NativeMetal refused has a row of its own: what, the number and why (code -890 for a pipeline: its process
// mostly ends right after it).
#ifndef AMETHYST_GPU_SHADER_LOG_H
#define AMETHYST_GPU_SHADER_LOG_H
#include "AmethystSwitches.h"
#include "NativeAdrenoShaderLog.h"
#include "AmethystGpuPicture.h"   // g9a-nm-fix-2: rows about videos come through the same ring
#include "AmethystSurfaceMaker.h"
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
    agp_setup();
    nms_setup();
}
// The words for NMV2RefusalNote.h's Why (patches/nativemetal 0007); check-nativemetal-notes.cpp holds the two together.
static inline void asl_refused(unsigned t, const NativeAdrenoShaderRow &r) {
    char why[96];
    switch (r.us) {
        case 1: snprintf(why, sizeof why, "colour %u has pixel format %u, not known", r.bytes, r.hash); break;
        case 2: snprintf(why, sizeof why, "vertex attribute %u has vertex format %u, not known", r.bytes, r.hash); break;
        case 3: snprintf(why, sizeof why, "%u samples per pixel", r.hash); break;
        case 4: snprintf(why, sizeof why, "its %s shader was not compiled, error %d", r.bytes == 0 ? "vertex" : r.bytes == 1 ? "fragment" : "compute", static_cast<int>(r.hash)); break;
        case 5: snprintf(why, sizeof why, "another reason, error %d", static_cast<int>(r.hash)); break;
        case 6: snprintf(why, sizeof why, "pixel format %u, not known", r.hash); break;
        case 7: snprintf(why, sizeof why, "pixel format %u on a buffer", r.hash); break;
        case 8: snprintf(why, sizeof why, "pixel format %u on a surface", r.hash); break;
        default: snprintf(why, sizeof why, "reason %u, number %u, place %u", r.us, r.hash, r.bytes); break;
    }
    if (r.status == (NSL_REFUSED | NSL_PIPELINE)) IOLog("AMETHYST GPU-GR: [g9s] t=%u s %.15s: NativeMetal REFUSED a pipeline, code -890: %s\n", t, r.name, why);
    else IOLog("AMETHYST GPU-GR: [g9s] t=%u s %.15s: NativeMetal refused a texture: %s\n", t, r.name, why);
}
// Once a second, one thread. A row: up to six shaders of one process, each number, time, size, and !status when it did not compile.
static inline void asl_second(unsigned t) {
    static NativeAdrenoShaderRow r[ASL_MOST];
    static NativeAdrenoShaderTotals last;
    nms_second(t);
    if (!gAslOn && !gAgpOn) {agp_second(t); return;}
    NativeAdrenoShaderTotals now = {};
    const unsigned n = native_adreno_shader_log_read(r, ASL_MOST, &now);
    for (unsigned i = 0; i < n;) {
        if (nsl_picture(r[i])) {agp_row(t, r[i++]); continue;}
        if (r[i].status & NSL_REFUSED) {asl_refused(t, r[i++]); continue;}
        char line[256];
        size_t at = 0;
        const unsigned first = i;
        do {
            const int w = r[i].status ? snprintf(line + at, sizeof line - at, " %08x %uus %uB !%u", r[i].hash, r[i].us, r[i].bytes, r[i].status)
                                      : snprintf(line + at, sizeof line - at, " %08x %uus %uB", r[i].hash, r[i].us, r[i].bytes);
            if (w > 0) at += static_cast<size_t>(w);
            ++i;
        } while (i < n && i < first + 6 && !(r[i].status & NSL_REFUSED) && !nsl_picture(r[i]) && at < sizeof line - 48 && !strncmp(r[i].name, r[first].name, sizeof r[i].name));
        IOLog("AMETHYST GPU-GR: [g9s] t=%u s %.15s:%s\n", t, r[first].name, line);
    }
    agp_second(t);
    if (gAslOn && !(t % 60u) && (now.misses != last.misses || now.hits != last.hits || now.lost != last.lost || now.refused != last.refused || t == 600)) {
        IOLog("AMETHYST GPU-GR: [g9s] t=%u s last minute: compiled %llu in %llu ms, from a cache %llu, rows lost %llu; since the start: %llu in %llu ms, %llu, %llu, refused %llu\n", t,
              static_cast<unsigned long long>(now.misses - last.misses), static_cast<unsigned long long>((now.us - last.us) / 1000u),
              static_cast<unsigned long long>(now.hits - last.hits), static_cast<unsigned long long>(now.lost - last.lost), static_cast<unsigned long long>(now.misses),
              static_cast<unsigned long long>(now.us / 1000u), static_cast<unsigned long long>(now.hits), static_cast<unsigned long long>(now.lost), static_cast<unsigned long long>(now.refused));
        last = now;
    }
}
#endif
